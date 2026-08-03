/* SPDX-License-Identifier: MIT */
/*
 * mali_kbase_iface.h
 *
 * Userspace interface to ARM's mali_kbase kernel driver (/dev/mali0).
 * This is the same interface the proprietary Mali Vulkan driver uses,
 * derived from ARM's open-source mali_kbase headers and community docs.
 *
 * Target: Mali G615 MC6 (Valhall Gen2 CSF) on MediaTek Dimensity 8300
 * Kernel driver: mali_kbase (in Android vendor kernel, NOT Panthor)
 *
 * Key difference from Panthor/Panfrost:
 *   - We talk to /dev/mali0 (mali_kbase) not /dev/dri/renderD128 (Panthor)
 *   - ioctls use ARM's proprietary numbers, not DRM standard
 *   - This is how the stock Mali driver works — we reuse that kernel path
 */

#ifndef _MALI_KBASE_IFACE_H_
#define _MALI_KBASE_IFACE_H_

#include <stdint.h>
#include <stdbool.h>
#include <sys/ioctl.h>

/* ------------------------------------------------------------------ */
/* Device path                                                          */
/* ------------------------------------------------------------------ */

#define MALI_DEVICE_PATH        "/dev/mali0"

/* ------------------------------------------------------------------ */
/* ioctl magic                                                          */
/* ------------------------------------------------------------------ */

#define KBASE_IOCTL_TYPE        0x80

/* Version check — always first call after open() */
#define KBASE_IOCTL_VERSION_CHECK \
    _IOWR(KBASE_IOCTL_TYPE, 0, struct kbase_ioctl_version_check)

/* Set context creation flags */
#define KBASE_IOCTL_SET_FLAGS \
    _IOW(KBASE_IOCTL_TYPE, 1, struct kbase_ioctl_set_flags)

/* Get GPU properties */
#define KBASE_IOCTL_GET_GPUPROPS \
    _IOW(KBASE_IOCTL_TYPE, 3, struct kbase_ioctl_get_gpuprops)

/* Memory allocation */
#define KBASE_IOCTL_MEM_ALLOC \
    _IOWR(KBASE_IOCTL_TYPE, 5, struct kbase_ioctl_mem_alloc)

/* Memory free */
#define KBASE_IOCTL_MEM_FREE \
    _IOW(KBASE_IOCTL_TYPE, 7, struct kbase_ioctl_mem_free)

/* Memory query */
#define KBASE_IOCTL_MEM_QUERY \
    _IOWR(KBASE_IOCTL_TYPE, 8, struct kbase_ioctl_mem_query)

/* Sync cache (CPU-GPU coherency) */
#define KBASE_IOCTL_SYNC \
    _IOW(KBASE_IOCTL_TYPE, 9, struct kbase_ioctl_sync)

/* Import external memory (dmabuf, UMP) */
#define KBASE_IOCTL_MEM_IMPORT \
    _IOWR(KBASE_IOCTL_TYPE, 11, struct kbase_ioctl_mem_import)

/* Alias memory regions */
#define KBASE_IOCTL_MEM_ALIAS \
    _IOWR(KBASE_IOCTL_TYPE, 12, struct kbase_ioctl_mem_alias)

/* Change memory flags */
#define KBASE_IOCTL_MEM_FLAGS_CHANGE \
    _IOW(KBASE_IOCTL_TYPE, 13, struct kbase_ioctl_mem_flags_change)

/* CSF (Command Stream Frontend) ioctls — G615 uses these, not JM */
#define KBASE_IOCTL_CS_QUEUE_ALLOC \
    _IOWR(KBASE_IOCTL_TYPE, 42, struct kbase_ioctl_cs_queue_alloc)

#define KBASE_IOCTL_CS_QUEUE_FREE \
    _IOW(KBASE_IOCTL_TYPE, 43, struct kbase_ioctl_cs_queue_free)

#define KBASE_IOCTL_CS_QUEUE_KICK \
    _IOW(KBASE_IOCTL_TYPE, 44, struct kbase_ioctl_cs_queue_kick)

#define KBASE_IOCTL_CS_QUEUE_BIND \
    _IOWR(KBASE_IOCTL_TYPE, 45, struct kbase_ioctl_cs_queue_bind)

#define KBASE_IOCTL_CS_QUEUE_GROUP_CREATE_1_6 \
    _IOWR(KBASE_IOCTL_TYPE, 46, struct kbase_ioctl_cs_queue_group_create)

#define KBASE_IOCTL_CS_QUEUE_GROUP_TERMINATE \
    _IOW(KBASE_IOCTL_TYPE, 47, struct kbase_ioctl_cs_queue_group_term)

#define KBASE_IOCTL_CS_EVENT_SIGNAL \
    _IOW(KBASE_IOCTL_TYPE, 48, struct kbase_ioctl_cs_event_signal)

#define KBASE_IOCTL_CS_TILER_HEAP_INIT \
    _IOWR(KBASE_IOCTL_TYPE, 52, struct kbase_ioctl_cs_tiler_heap_init)

#define KBASE_IOCTL_CS_TILER_HEAP_TERM \
    _IOW(KBASE_IOCTL_TYPE, 53, struct kbase_ioctl_cs_tiler_heap_term)

#define KBASE_IOCTL_CS_QUEUE_GROUP_CREATE \
    _IOWR(KBASE_IOCTL_TYPE, 58, struct kbase_ioctl_cs_queue_group_create)

/* Timeline / tracing */
#define KBASE_IOCTL_TLSTREAM_ACQUIRE \
    _IOW(KBASE_IOCTL_TYPE, 38, struct kbase_ioctl_tlstream_acquire)

/* ------------------------------------------------------------------ */
/* Memory flags                                                         */
/* ------------------------------------------------------------------ */

#define BASE_MEM_PROT_CPU_RD    (1U << 0)
#define BASE_MEM_PROT_CPU_WR    (1U << 1)
#define BASE_MEM_PROT_GPU_RD    (1U << 2)
#define BASE_MEM_PROT_GPU_WR    (1U << 3)
#define BASE_MEM_PROT_GPU_EX    (1U << 4)   /* GPU executable (shaders) */
#define BASE_MEM_GROW_ON_GPF    (1U << 9)   /* Grow on GPU page fault */
#define BASE_MEM_COHERENT_SYSTEM (1U << 11) /* System coherent (PBHA) */
#define BASE_MEM_CACHED_CPU     (1U << 12)  /* CPU cache enabled */
#define BASE_MEM_TILER_ALIGN_TOP (1U << 13)
#define BASE_MEM_SAME_VA        (1U << 17)  /* CPU VA == GPU VA */
#define BASE_MEM_CSF_EVENT      (1U << 19)  /* CSF event memory */

/* Common flag combinations */
#define MALI_MEM_GPU_RW         (BASE_MEM_PROT_GPU_RD | BASE_MEM_PROT_GPU_WR)
#define MALI_MEM_CPU_RW         (BASE_MEM_PROT_CPU_RD | BASE_MEM_PROT_CPU_WR)
#define MALI_MEM_SHADER         (BASE_MEM_PROT_GPU_RD | BASE_MEM_PROT_GPU_EX | \
                                  BASE_MEM_PROT_CPU_RD | BASE_MEM_PROT_CPU_WR | \
                                  BASE_MEM_CACHED_CPU)
#define MALI_MEM_BUFFER         (MALI_MEM_GPU_RW | MALI_MEM_CPU_RW | \
                                  BASE_MEM_CACHED_CPU)
#define MALI_MEM_COHERENT       (MALI_MEM_BUFFER | BASE_MEM_COHERENT_SYSTEM)
#define MALI_MEM_CS_RING        (MALI_MEM_GPU_RW | MALI_MEM_CPU_RW | \
                                  BASE_MEM_CSF_EVENT)

/* ------------------------------------------------------------------ */
/* ioctl structs                                                        */
/* ------------------------------------------------------------------ */

struct kbase_ioctl_version_check {
    uint16_t major;     /* in: requested, out: negotiated */
    uint16_t minor;
} __attribute__((packed));

struct kbase_ioctl_set_flags {
    uint32_t create_flags;
} __attribute__((packed));

struct kbase_ioctl_get_gpuprops {
    uint64_t buffer;    /* pointer to output buffer */
    uint32_t size;      /* buffer size */
    uint32_t flags;     /* reserved, must be 0 */
} __attribute__((packed));

struct kbase_ioctl_mem_alloc {
    /* in */
    uint64_t va_pages;      /* number of 4KB pages */
    uint64_t commit_pages;  /* pages to commit immediately */
    uint64_t extent;        /* pages to grow by on fault */
    uint64_t flags;         /* BASE_MEM_* */
    /* out */
    uint64_t gpu_va;        /* GPU virtual address assigned */
    uint16_t va_alignment;  /* alignment of GPU VA (log2) */
    uint8_t  _pad[6];
} __attribute__((packed));

struct kbase_ioctl_mem_free {
    uint64_t gpu_addr;
} __attribute__((packed));

struct kbase_ioctl_mem_query {
    uint64_t gpu_addr;
    uint64_t query;     /* KBASE_MEM_QUERY_* */
    uint64_t value;     /* out */
} __attribute__((packed));

struct kbase_ioctl_sync {
    uint64_t handle;
    uint64_t user_addr;
    uint64_t size;
    uint8_t  type;      /* 0=CPU->GPU, 1=GPU->CPU */
    uint8_t  _pad[7];
} __attribute__((packed));

struct kbase_ioctl_mem_import {
    uint64_t flags;
    uint64_t phandle;       /* dmabuf fd or similar */
    uint32_t type;          /* 1=UMP, 2=dmabuf, 3=user_buffer */
    uint32_t _pad;
    /* out */
    uint64_t gpu_va;
    uint64_t va_pages;
} __attribute__((packed));

/* CSF queue allocation */
struct kbase_ioctl_cs_queue_alloc {
    uint32_t buffer_size;   /* ring buffer size in bytes, power of 2 */
    uint8_t  priority;      /* 0=low, 1=medium, 2=high, 3=realtime */
    uint8_t  _pad[3];
    /* out */
    uint64_t buffer_gpu_addr;
    uint32_t doorbell_nr;   /* doorbell page index */
    uint32_t _pad2;
} __attribute__((packed));

struct kbase_ioctl_cs_queue_free {
    uint64_t buffer_gpu_addr;
} __attribute__((packed));

struct kbase_ioctl_cs_queue_kick {
    uint64_t buffer_gpu_addr;
} __attribute__((packed));

struct kbase_ioctl_cs_queue_bind {
    uint64_t buffer_gpu_addr;
    uint8_t  group_handle;
    uint8_t  csi_index;     /* Command Stream Interface index */
    uint8_t  _pad[6];
    /* out */
    uint64_t mmap_handle;   /* handle for mmap() of userspace doorbell */
} __attribute__((packed));

struct kbase_ioctl_cs_queue_group_create {
    uint64_t tiler_mask;
    uint64_t fragment_mask;
    uint64_t compute_mask;
    uint8_t  cs_min;        /* minimum CSIs required */
    uint8_t  priority;
    uint16_t _pad;
    uint32_t tiler_max;
    uint32_t fragment_max;
    uint32_t compute_max;
    uint8_t  csi_handlers;
    uint8_t  _pad2[3];
    uint64_t reserved;
    /* out */
    uint8_t  group_handle;
    uint8_t  _pad3[7];
} __attribute__((packed));

struct kbase_ioctl_cs_queue_group_term {
    uint8_t group_handle;
    uint8_t _pad[7];
} __attribute__((packed));

struct kbase_ioctl_cs_event_signal {
    uint8_t  error_fatal;
    uint8_t  _pad[7];
} __attribute__((packed));

struct kbase_ioctl_cs_tiler_heap_init {
    uint32_t chunk_size;        /* must be power of 2, >= 512KB */
    uint32_t initial_chunks;
    uint32_t max_chunks;
    uint16_t target_in_flight;
    uint8_t  _pad[2];
    /* out */
    uint64_t gpu_heap_va;
    uint64_t first_hdr_va;
} __attribute__((packed));

struct kbase_ioctl_cs_tiler_heap_term {
    uint64_t gpu_heap_va;
} __attribute__((packed));

struct kbase_ioctl_tlstream_acquire {
    uint32_t flags;
} __attribute__((packed));

/* ------------------------------------------------------------------ */
/* GPU property keys (for KBASE_IOCTL_GET_GPUPROPS)                   */
/* ------------------------------------------------------------------ */

#define KBASE_GPUPROP_PRODUCT_ID            1
#define KBASE_GPUPROP_VERSION_STATUS        2
#define KBASE_GPUPROP_MINOR_REVISION        3
#define KBASE_GPUPROP_MAJOR_REVISION        4
#define KBASE_GPUPROP_GPU_FREQ_KHZ_MAX      6
#define KBASE_GPUPROP_LOG2_PROGRAM_COUNTER_SIZE 8
#define KBASE_GPUPROP_TEXTURE_FEATURES_0    16
#define KBASE_GPUPROP_SHADER_PRESENT        32
#define KBASE_GPUPROP_TILER_PRESENT         33
#define KBASE_GPUPROP_L2_PRESENT            34
#define KBASE_GPUPROP_STACK_PRESENT         35
#define KBASE_GPUPROP_L2_FEATURES           40
#define KBASE_GPUPROP_TILER_FEATURES        42
#define KBASE_GPUPROP_MEM_FEATURES          44
#define KBASE_GPUPROP_MMU_FEATURES          48
#define KBASE_GPUPROP_AS_PRESENT            49
#define KBASE_GPUPROP_THREAD_MAX_THREADS    64
#define KBASE_GPUPROP_THREAD_MAX_WORKGROUP_SIZE 65
#define KBASE_GPUPROP_THREAD_FEATURES       67
#define KBASE_GPUPROP_COHERENCY_MODE        75
#define KBASE_GPUPROP_TEXTURE_FEATURES_3    78

/* ------------------------------------------------------------------ */
/* CSF firmware interface (Valhall MCU shared memory layout)           */
/* ------------------------------------------------------------------ */

/*
 * The CSF firmware runs on the Mali MCU. It shares a memory region
 * with the host that contains:
 *   - GLB (Global) interface: GPU-wide state, error reporting
 *   - Group interfaces: one per queue group
 *   - CSI (Command Stream Interface): per-queue ring buffer control
 *
 * The userspace driver writes commands into the ring buffer and
 * rings the doorbell. The MCU picks them up and submits to hardware.
 */

/* GLB interface offsets (firmware shared memory, page 0) */
#define CSF_GLB_REQ_OFFSET          0x00
#define CSF_GLB_ACK_OFFSET          0x04
#define CSF_GLB_CFG_OFFSET          0x08
#define CSF_GLB_PROTM_OFFSET        0x10

/* Per-group interface (follows GLB in firmware shared mem) */
#define CSF_GROUP_REQ_OFFSET        0x00
#define CSF_GROUP_ACK_OFFSET        0x04
#define CSF_GROUP_PROTM_OFFSET      0x08
#define CSF_GROUP_SUSPEND_BUF       0x10

/* Per-CSI (queue) interface */
#define CSF_CSI_REQ_OFFSET          0x00
#define CSF_CSI_ACK_OFFSET          0x04
#define CSF_CSI_STATUS_OFFSET       0x08
#define CSF_CSI_INSERT_OFFSET       0x20   /* write pointer (CPU writes) */
#define CSF_CSI_EXTRACT_OFFSET      0x28   /* read pointer (GPU advances) */
#define CSF_CSI_HEAP_INFO_OFFSET    0x30

/* Doorbell — mmap'd page that the CPU writes to kick the GPU */
#define CSF_DOORBELL_SIZE           PAGE_SIZE

/* ------------------------------------------------------------------ */
/* Ring buffer commands (written into CS queue ring buffer)            */
/* ------------------------------------------------------------------ */

/* Command packet header: 4 bits opcode, 12 bits size (in words) */
#define CSF_CMD_OPCODE(op)      ((uint32_t)(op) << 28)
#define CSF_CMD_SIZE(sz)        ((uint32_t)(sz) & 0xFFF)
#define CSF_CMD(op, sz)         (CSF_CMD_OPCODE(op) | CSF_CMD_SIZE(sz))

/* Opcodes */
#define CSF_OP_NOP              0x00
#define CSF_OP_SET_RESOURCE     0x01
#define CSF_OP_MOVE             0x02
#define CSF_OP_CALL             0x03
#define CSF_OP_RETURN           0x04
#define CSF_OP_FLUSH_CACHE      0x05
#define CSF_OP_SYNC_ADD         0x08
#define CSF_OP_SYNC_SET32       0x09
#define CSF_OP_SYNC_WAIT        0x0A
#define CSF_OP_STORE_STATE      0x0B
#define CSF_OP_PROT_REGION      0x0C
#define CSF_OP_PROGRESS_WAIT    0x0D
#define CSF_OP_TRACE_POINT      0x0F
#define CSF_OP_HEAP_SET         0x10
#define CSF_OP_DRAW_INDIRECT    0x20
#define CSF_OP_COMPUTE          0x21

/* Cache flush flags (CSF_OP_FLUSH_CACHE) */
#define CSF_FLUSH_L2            (1U << 0)
#define CSF_FLUSH_LSC           (1U << 1)   /* Load/Store Cache */
#define CSF_FLUSH_ICACHE        (1U << 2)
#define CSF_FLUSH_FULL          (CSF_FLUSH_L2 | CSF_FLUSH_LSC)

/* ------------------------------------------------------------------ */
/* Inline helpers                                                       */
/* ------------------------------------------------------------------ */

#ifndef PAGE_SIZE
#define PAGE_SIZE 4096
#endif

static inline uint64_t mali_page_count(uint64_t size)
{
    return (size + PAGE_SIZE - 1) / PAGE_SIZE;
}

/* Write a 64-bit value into a ring buffer at byte offset, wrapping */
static inline void csf_ring_write64(volatile uint8_t *ring,
                                     uint32_t offset,
                                     uint32_t ring_size,
                                     uint64_t value)
{
    uint32_t pos = offset & (ring_size - 1);
    __builtin_memcpy((void *)(ring + pos), &value, sizeof(value));
}

#endif /* _MALI_KBASE_IFACE_H_ */
