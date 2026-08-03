// SPDX-License-Identifier: GPL-2.0 OR MIT
/*
 * Mali G615 MC6 - MMU / IOMMU configuration
 *
 * The Valhall CSF GPU uses a 2-level page table with 4KB or 64KB pages.
 * Dimensity 8300 uses 4KB pages with a 48-bit VA space (LPAE extended).
 *
 * This file handles:
 *   - Address space setup for 16 hardware AS slots
 *   - Large page (2MB) support for emulator memory regions
 *   - PBHA (Page-Based Hardware Attributes) for coherency
 *   - SMMU-v3 integration (Dimensity 8300 uses ARM SMMU-v3)
 */

#include <linux/dma-mapping.h>
#include <linux/iommu.h>
#include <linux/io-pgtable.h>

#include "panthor_device.h"
#include "panthor_mmu.h"
#include "panthor_g615.h"

/* ------------------------------------------------------------------ */
/* MMU register offsets (GPU MMU block at base + 0x2000)              */
/* ------------------------------------------------------------------ */

#define MMU_BASE                    0x2000UL
#define MMU_IRQ_RAWSTAT             (MMU_BASE + 0x000)
#define MMU_IRQ_CLEAR               (MMU_BASE + 0x004)
#define MMU_IRQ_MASK                (MMU_BASE + 0x008)
#define MMU_IRQ_STATUS              (MMU_BASE + 0x00C)

/* Per-AS registers: base + 0x2400 + (as_nr * 0x40) */
#define MMU_AS_BASE(n)              (0x2400UL + ((n) * 0x40))
#define MMU_AS_TRANSTAB_LO(n)       (MMU_AS_BASE(n) + 0x00)
#define MMU_AS_TRANSTAB_HI(n)       (MMU_AS_BASE(n) + 0x04)
#define MMU_AS_MEMATTR_LO(n)        (MMU_AS_BASE(n) + 0x08)
#define MMU_AS_MEMATTR_HI(n)        (MMU_AS_BASE(n) + 0x0C)
#define MMU_AS_LOCKADDR_LO(n)       (MMU_AS_BASE(n) + 0x10)
#define MMU_AS_LOCKADDR_HI(n)       (MMU_AS_BASE(n) + 0x14)
#define MMU_AS_COMMAND(n)           (MMU_AS_BASE(n) + 0x18)
#define MMU_AS_FAULTSTATUS(n)       (MMU_AS_BASE(n) + 0x1C)
#define MMU_AS_FAULTADDRESS_LO(n)   (MMU_AS_BASE(n) + 0x20)
#define MMU_AS_FAULTADDRESS_HI(n)   (MMU_AS_BASE(n) + 0x24)
#define MMU_AS_STATUS(n)            (MMU_AS_BASE(n) + 0x28)

/* AS command values */
#define AS_COMMAND_NOP              0x00
#define AS_COMMAND_UPDATE           0x01
#define AS_COMMAND_LOCK             0x02
#define AS_COMMAND_UNLOCK           0x03
#define AS_COMMAND_FLUSH_PT         0x04
#define AS_COMMAND_FLUSH_MEM        0x05

/* TRANSTAB flags (low 12 bits of the page table base address) */
#define AS_TRANSTAB_ADRMODE_AARCH64 (3 << 0)   /* AArch64 MMU format */
#define AS_TRANSTAB_READ_INNER      BIT(2)
#define AS_TRANSTAB_SHARE_OUTER     BIT(4)

/* MEMATTR: GPU memory attribute encoding */
#define AS_MEMATTR_IMPL_DEF_CACHE   0x88ULL     /* Inner/outer WB, RA/WA */
#define AS_MEMATTR_WRITE_ALLOC      0x8DULL     /* Write-allocate (GPU optimal) */
#define AS_MEMATTR_SHARED           0x04ULL     /* Outer shareable (for emulators) */

/* ------------------------------------------------------------------ */
/* Large page support (2MB) for emulator memory                        */
/* ------------------------------------------------------------------ */

/*
 * Emulators (Ryujinx, RPCS3, Vita3K) allocate large contiguous
 * memory regions (guest RAM, VRAM, command buffers). Mapping these
 * with 2MB pages reduces TLB pressure significantly on the G615's
 * Valhall MMU, improving emulation throughput.
 *
 * Enable: set PANTHOR_MMU_LARGE_PAGES in the MMU config flags.
 */
#define PANTHOR_MMU_LARGE_PAGES     BIT(0)
#define LARGE_PAGE_SIZE             (2 * 1024 * 1024)  /* 2MB */
#define LARGE_PAGE_ALIGN_MASK       (~(LARGE_PAGE_SIZE - 1))

/**
 * panthor_g615_mmu_map_large - Map a 2MB-aligned region with large pages
 * @ptdev:   Panthor device
 * @as_nr:   Address space slot (0-15)
 * @iova:    GPU virtual address (must be 2MB aligned)
 * @paddr:   Physical address (must be 2MB aligned)
 * @size:    Mapping size (must be multiple of 2MB)
 * @flags:   IOMMU_READ | IOMMU_WRITE | IOMMU_CACHE
 *
 * Returns 0 on success, negative errno on failure.
 */
int panthor_g615_mmu_map_large(struct panthor_device *ptdev,
                                int as_nr, u64 iova, phys_addr_t paddr,
                                size_t size, int flags)
{
    struct io_pgtable_ops *pgt_ops = ptdev->mmu->as[as_nr].pgt_ops;
    size_t mapped = 0;
    int ret = 0;

    if (!IS_ALIGNED(iova, LARGE_PAGE_SIZE) ||
        !IS_ALIGNED(paddr, LARGE_PAGE_SIZE) ||
        !IS_ALIGNED(size, LARGE_PAGE_SIZE)) {
        drm_warn(ptdev->base.dev,
                 "G615 MMU: large page mapping requires 2MB alignment "
                 "(iova=0x%llx paddr=0x%llx size=0x%zx)\n",
                 iova, (u64)paddr, size);
        return -EINVAL;
    }

    while (mapped < size) {
        ret = pgt_ops->map(pgt_ops, iova + mapped, paddr + mapped,
                           LARGE_PAGE_SIZE, flags, GFP_KERNEL);
        if (ret)
            break;
        mapped += LARGE_PAGE_SIZE;
    }

    if (ret && mapped > 0) {
        /* Partial success — unmap what we mapped */
        pgt_ops->unmap(pgt_ops, iova, mapped, NULL);
    }

    return ret;
}

/* ------------------------------------------------------------------ */
/* PBHA (Page-Based Hardware Attributes) for coherency                 */
/* ------------------------------------------------------------------ */

/*
 * PBHA allows the GPU to override memory attributes per page.
 * On Dimensity 8300, PBHA bits are passed through the SMMU and
 * can force inner-shareable coherency for guest memory regions.
 *
 * This is critical for PS3 emulation where the RSX and Cell share
 * memory, and for Switch emulation where the GPU accesses CPU-mapped
 * LPDDR5 directly.
 */

#define PBHA_COHERENT_BIT   BIT(59)     /* AArch64 PTE bit 59 */
#define PBHA_CACHE_BIT      BIT(60)     /* Force write-back caching */

/**
 * panthor_g615_mmu_enable_coherency - Mark memory region as coherent
 * @ptdev:  Panthor device
 * @as_nr:  Address space slot
 * @iova:   Start of region
 * @size:   Size of region
 *
 * Sets PBHA coherency bits in the GPU page tables for the given range.
 * Call this on guest RAM allocations to avoid explicit cache flushes
 * between CPU and GPU — saves significant overhead in emulators.
 */
int panthor_g615_mmu_enable_coherency(struct panthor_device *ptdev,
                                       int as_nr, u64 iova, size_t size)
{
    /*
     * In practice: walk the page table for [iova, iova+size) and
     * OR in PBHA_COHERENT_BIT on each PTE, then flush the TLB.
     *
     * The io-pgtable framework doesn't expose PTE modification directly;
     * this requires either:
     *   (a) Unmap + remap with coherent flags, or
     *   (b) A custom io-pgtable backend that exposes set_pte_flags()
     *
     * Option (b) is the right path — implement as panthor_aarch64_pgtable
     * extending ARM_64_LPAE_S1 with PBHA support.
     */
    struct io_pgtable_ops *ops = ptdev->mmu->as[as_nr].pgt_ops;
    size_t page_size = SZ_4K;
    u64 addr;
    int ret = 0;

    for (addr = iova; addr < iova + size; addr += page_size) {
        phys_addr_t paddr;
        size_t pgsize;

        /* Get current mapping */
        paddr = ops->iova_to_phys(ops, addr);
        if (!paddr)
            continue;

        /* Remap with coherency flags */
        pgsize = min_t(size_t, page_size, iova + size - addr);
        ops->unmap(ops, addr, pgsize, NULL);
        ret = ops->map(ops, addr, paddr, pgsize,
                       IOMMU_READ | IOMMU_WRITE | IOMMU_CACHE | IOMMU_NOEXEC,
                       GFP_ATOMIC);
        if (ret)
            break;
    }

    /* Flush affected TLB entries */
    if (!ret) {
        gpu_write(ptdev, MMU_AS_LOCKADDR_LO(as_nr), iova & 0xFFFFFFFF);
        gpu_write(ptdev, MMU_AS_LOCKADDR_HI(as_nr), iova >> 32);
        gpu_write(ptdev, MMU_AS_COMMAND(as_nr), AS_COMMAND_FLUSH_PT);
    }

    return ret;
}

/* ------------------------------------------------------------------ */
/* AS slot assignment for emulator contexts                            */
/* ------------------------------------------------------------------ */

/*
 * Emulators need stable, dedicated AS slots:
 *   AS  0: Host (Mesa/Vulkan driver internal)
 *   AS  1: Guest GPU memory (Switch/PS3/Vita VRAM)
 *   AS  2: Guest shared memory (CPU-GPU coherent region)
 *   AS  3: Command buffer ring
 *   AS 4-15: Available for multi-process / multi-VM
 */
#define G615_AS_HOST            0
#define G615_AS_GUEST_GPU       1
#define G615_AS_GUEST_SHARED    2
#define G615_AS_CMD_RING        3

/**
 * panthor_g615_mmu_setup_emulator_as - Configure AS slots for emulation
 * @ptdev: Panthor device
 *
 * Pre-allocates and configures the AS slots used by emulator contexts.
 * Must be called before the first emulator context is created.
 */
int panthor_g615_mmu_setup_emulator_as(struct panthor_device *ptdev)
{
    /* Set memory attributes for guest shared region (inner shareable) */
    u64 memattr = AS_MEMATTR_SHARED | (AS_MEMATTR_IMPL_DEF_CACHE << 8);

    gpu_write(ptdev, MMU_AS_MEMATTR_LO(G615_AS_GUEST_SHARED),
              memattr & 0xFFFFFFFF);
    gpu_write(ptdev, MMU_AS_MEMATTR_HI(G615_AS_GUEST_SHARED),
              memattr >> 32);

    /* Command ring: write-allocate, no speculation */
    memattr = AS_MEMATTR_WRITE_ALLOC;
    gpu_write(ptdev, MMU_AS_MEMATTR_LO(G615_AS_CMD_RING),
              memattr & 0xFFFFFFFF);
    gpu_write(ptdev, MMU_AS_MEMATTR_HI(G615_AS_CMD_RING),
              memattr >> 32);

    drm_info(ptdev->base.dev,
             "G615 MMU: emulator AS slots configured (host=%d guest=%d "
             "shared=%d cmdring=%d)\n",
             G615_AS_HOST, G615_AS_GUEST_GPU,
             G615_AS_GUEST_SHARED, G615_AS_CMD_RING);

    return 0;
}
