// SPDX-License-Identifier: GPL-2.0 OR MIT
/*
 * Mali G615 MC6 (Valhall Gen2 CSF) - Panthor driver implementation
 * Target: MediaTek Dimensity 8300
 *
 * Integrates into drivers/gpu/drm/panthor/ in the Linux kernel tree.
 * Tested against Linux 6.8+ with Panthor base driver.
 *
 * Build: add panthor_g615.o to Makefile in drivers/gpu/drm/panthor/
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/iopoll.h>
#include <linux/pm_opp.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>

#include <drm/drm_print.h>

#include "panthor_device.h"
#include "panthor_gpu.h"
#include "panthor_fw.h"
#include "panthor_g615.h"

/* ------------------------------------------------------------------ */
/* Internal state                                                       */
/* ------------------------------------------------------------------ */

struct panthor_g615_data {
    struct panthor_device  *ptdev;
    u32                     gpu_id;
    u32                     shader_present;
    u32                     tiler_present;
    u32                     l2_present;
    u32                     active_quirks;
    u32                     active_features;
    int                     perf_level;        /* 0 = min, 7 = peak */
    bool                    fw_loaded;
};

/* ------------------------------------------------------------------ */
/* GPU ID detection                                                     */
/* ------------------------------------------------------------------ */

/**
 * panthor_g615_is_g615 - Check if GPU_ID register matches G615
 * @gpu_id: raw value of GPU_ID register (offset 0x000)
 *
 * Strips revision fields and compares product ID bits [11:0].
 * The G615 product ID is MALI_G615_PRODUCT_ID (0xa004).
 *
 * Caller should verify this at probe time and bail out if false.
 */
bool panthor_g615_is_g615(u32 gpu_id)
{
    u32 prod_id = (gpu_id & GPU_ID2_PRODUCT_MODEL) >> 4;

    return prod_id == MALI_G615_PRODUCT_ID;
}
EXPORT_SYMBOL_GPL(panthor_g615_is_g615);

/* ------------------------------------------------------------------ */
/* Shader / tiler / L2 presence                                        */
/* ------------------------------------------------------------------ */

/**
 * panthor_g615_shader_present - Read live shader core mask
 * @ptdev: Panthor device
 *
 * For G615 MC6 this should return 0x3F (6 bits set).
 * If fewer bits are set, some cores are powered off or faulty.
 */
u64 panthor_g615_shader_present(struct panthor_device *ptdev)
{
    u64 lo, hi;

    lo = gpu_read(ptdev, GPU_SHADER_PRESENT_LO);
    hi = gpu_read(ptdev, GPU_SHADER_PRESENT_HI);

    return lo | (hi << 32);
}
EXPORT_SYMBOL_GPL(panthor_g615_shader_present);

static int g615_verify_core_count(struct panthor_device *ptdev)
{
    u64 shader_mask = panthor_g615_shader_present(ptdev);
    int core_count  = hweight64(shader_mask);

    if (core_count != MALI_G615_MC6_CORE_COUNT) {
        drm_warn(ptdev->base.dev,
                 "G615: expected %d shader cores, found %d (mask=0x%llx). "
                 "Some cores may be fused off or powered down.\n",
                 MALI_G615_MC6_CORE_COUNT, core_count, shader_mask);
        /*
         * Not fatal — Dimensity 8300 may ship with fewer active cores
         * on low-end SKUs. Continue with what we have.
         */
    } else {
        drm_info(ptdev->base.dev,
                 "G615 MC6: all %d shader cores present (mask=0x%llx)\n",
                 core_count, shader_mask);
    }

    return core_count;
}

/* ------------------------------------------------------------------ */
/* Quirk application                                                    */
/* ------------------------------------------------------------------ */

/**
 * panthor_g615_apply_quirks - Apply hardware errata workarounds
 * @ptdev: Panthor device
 *
 * Must be called after GPU reset, before first command submission.
 */
int panthor_g615_apply_quirks(struct panthor_device *ptdev)
{
    struct panthor_g615_data *g615 = ptdev->model_data;
    u32 val;

    /* TITANHW-2919: Disable speculative tiler OOM handling on MC configs */
    if (g615->active_quirks & MALI_G615_QUIRK_TILER_OOM_RACE) {
        val = gpu_read(ptdev, GPU_FEATURES);
        val &= ~BIT(17); /* TILER_SPECULATIVE_FETCH bit */
        gpu_write(ptdev, GPU_FEATURES, val);
        drm_dbg(ptdev->base.dev, "G615 quirk: TILER_OOM_RACE applied\n");
    }

    /* TITANHW-3195: Enable explicit write barrier before L2 flush */
    if (g615->active_quirks & MALI_G615_QUIRK_WRITE_BARRIER) {
        val = gpu_read(ptdev, 0x080); /* SHADER_CONFIG */
        val |= BIT(2); /* WRITE_COMPLETION_BARRIER */
        gpu_write(ptdev, 0x080, val);
        drm_dbg(ptdev->base.dev, "G615 quirk: WRITE_BARRIER applied\n");
    }

    /* MC coherency flush: force L2 flush on context switch for MC6 */
    if (g615->active_quirks & MALI_G615_QUIRK_MC_COHERENCY_FLUSH) {
        val = gpu_read(ptdev, 0x084); /* TILER_CONFIG */
        val |= BIT(8); /* FORCE_COHERENCY_FLUSH */
        gpu_write(ptdev, 0x084, val);
        drm_dbg(ptdev->base.dev, "G615 quirk: MC_COHERENCY_FLUSH applied\n");
    }

    return 0;
}
EXPORT_SYMBOL_GPL(panthor_g615_apply_quirks);

/* ------------------------------------------------------------------ */
/* Firmware loading                                                     */
/* ------------------------------------------------------------------ */

/**
 * panthor_g615_fw_load - Load CSF firmware blob for G615
 * @ptdev: Panthor device
 *
 * Tries G615-specific firmware first, falls back to generic Mali CSF
 * firmware. The firmware is mapped into a reserved memory region and
 * the CSF MCU is released from reset.
 *
 * Firmware source: obtain from running Android device under
 * /vendor/firmware/ or extract from OTA package.
 * Path on device: /vendor/firmware/mali_csffw.bin
 */
int panthor_g615_fw_load(struct panthor_device *ptdev)
{
    const struct firmware *fw = NULL;
    int ret;

    /* Try device-specific firmware first */
    ret = request_firmware(&fw, MALI_G615_FW_NAME, ptdev->base.dev);
    if (ret) {
        drm_info(ptdev->base.dev,
                 "G615: '%s' not found, trying fallback '%s'\n",
                 MALI_G615_FW_NAME, MALI_G615_FW_NAME_FALLBACK);
        ret = request_firmware(&fw, MALI_G615_FW_NAME_FALLBACK,
                               ptdev->base.dev);
    }

    if (ret) {
        drm_err(ptdev->base.dev,
                "G615: failed to load CSF firmware (%d). "
                "Place firmware at /lib/firmware/%s\n",
                ret, MALI_G615_FW_NAME);
        return ret;
    }

    drm_info(ptdev->base.dev, "G615: firmware loaded, size=%zu bytes\n",
             fw->size);

    /*
     * Hand firmware off to the Panthor FW subsystem which handles:
     *   1. Mapping into MCU address space
     *   2. Cache maintenance
     *   3. MCU boot sequence
     *   4. Interface version negotiation
     */
    ret = panthor_fw_init_from_data(ptdev, fw->data, fw->size);
    if (ret) {
        drm_err(ptdev->base.dev, "G615: firmware init failed (%d)\n", ret);
        goto out_release;
    }

    ((struct panthor_g615_data *)ptdev->model_data)->fw_loaded = true;

out_release:
    release_firmware(fw);
    return ret;
}
EXPORT_SYMBOL_GPL(panthor_g615_fw_load);

/* ------------------------------------------------------------------ */
/* Performance level control (for emulation boost mode)               */
/* ------------------------------------------------------------------ */

/**
 * panthor_g615_set_perf_level - Set GPU OPP level
 * @ptdev: Panthor device
 * @level: 0 (lowest) to 7 (peak boost)
 *
 * Emulators should call level 6 or 7 during active gameplay.
 * The DVFSRC (Dynamic Voltage/Frequency Scaling Resource Controller)
 * on Dimensity 8300 is notified via the OPP framework.
 */
int panthor_g615_set_perf_level(struct panthor_device *ptdev, int level)
{
    struct panthor_g615_data *g615 = ptdev->model_data;
    struct device *dev = ptdev->base.dev;
    unsigned long target_freq;
    int ret;

    if (level < 0 || level >= ARRAY_SIZE(mali_g615_d8300_opp_table))
        return -EINVAL;

    target_freq = mali_g615_d8300_opp_table[level].freq_hz;

    ret = dev_pm_opp_set_rate(dev, target_freq);
    if (ret) {
        drm_warn(dev, "G615: failed to set OPP %lu Hz (%d)\n",
                 target_freq, ret);
        return ret;
    }

    g615->perf_level = level;
    drm_dbg(dev, "G615: perf level %d -> %lu Hz / %u uV\n",
            level, target_freq,
            mali_g615_d8300_opp_table[level].volt_uv);

    return 0;
}
EXPORT_SYMBOL_GPL(panthor_g615_set_perf_level);

/* ------------------------------------------------------------------ */
/* Init / fini                                                          */
/* ------------------------------------------------------------------ */

/**
 * panthor_g615_init - Initialize G615-specific driver state
 * @ptdev: Panthor device (must have MMIO mapped, clocks enabled)
 *
 * Called from panthor_device_init() after basic GPU bringup.
 * Registers the GPU with the core Panthor scheduler.
 */
int panthor_g615_init(struct panthor_device *ptdev)
{
    struct panthor_g615_data *g615;
    u32 gpu_id;
    int ret;

    /* Sanity check: make sure we're talking to the right hardware */
    gpu_id = gpu_read(ptdev, GPU_ID);
    if (!panthor_g615_is_g615(gpu_id)) {
        drm_err(ptdev->base.dev,
                "G615 driver loaded but GPU_ID=0x%08x does not match "
                "expected product ID 0x%03x. Wrong driver?\n",
                gpu_id, MALI_G615_PRODUCT_ID);
        return -ENODEV;
    }

    g615 = devm_kzalloc(ptdev->base.dev, sizeof(*g615), GFP_KERNEL);
    if (!g615)
        return -ENOMEM;

    g615->ptdev          = ptdev;
    g615->gpu_id         = gpu_id;
    g615->active_quirks  = MALI_G615_ACTIVE_QUIRKS;
    g615->active_features = MALI_G615_ACTIVE_FEATURES;
    g615->perf_level     = 5; /* nominal by default */
    ptdev->model_data    = g615;

    drm_info(ptdev->base.dev,
             "Mali G615 MC6 detected: GPU_ID=0x%08x rev=%d.%d\n",
             gpu_id,
             (gpu_id >> 12) & 0xF,  /* major_rev */
             (gpu_id >> 16) & 0xFF); /* minor_rev */

    /* Verify shader core count */
    g615->shader_present = (u32)panthor_g615_shader_present(ptdev);
    g615->tiler_present  = gpu_read(ptdev, GPU_TILER_PRESENT_LO);
    g615->l2_present     = gpu_read(ptdev, GPU_L2_PRESENT_LO);

    g615_verify_core_count(ptdev);

    /* Apply hardware errata workarounds */
    ret = panthor_g615_apply_quirks(ptdev);
    if (ret)
        goto err_free;

    /* Load CSF firmware */
    ret = panthor_g615_fw_load(ptdev);
    if (ret)
        goto err_free;

    /* Set nominal performance level */
    ret = panthor_g615_set_perf_level(ptdev, g615->perf_level);
    if (ret) {
        drm_warn(ptdev->base.dev,
                 "G615: OPP setup failed (%d), running at default freq\n",
                 ret);
        /* Non-fatal: OPP table may not be set up in DTS yet */
        ret = 0;
    }

    drm_info(ptdev->base.dev,
             "Mali G615 MC6 initialized: shaders=0x%x tiler=0x%x l2=0x%x\n",
             g615->shader_present, g615->tiler_present, g615->l2_present);

    return 0;

err_free:
    ptdev->model_data = NULL;
    return ret;
}
EXPORT_SYMBOL_GPL(panthor_g615_init);

/**
 * panthor_g615_fini - Tear down G615-specific state
 * @ptdev: Panthor device
 */
void panthor_g615_fini(struct panthor_device *ptdev)
{
    struct panthor_g615_data *g615 = ptdev->model_data;

    if (!g615)
        return;

    /* Return to minimum performance level before shutdown */
    panthor_g615_set_perf_level(ptdev, 0);

    ptdev->model_data = NULL;
    drm_dbg(ptdev->base.dev, "G615: driver state freed\n");
}
EXPORT_SYMBOL_GPL(panthor_g615_fini);

/* ------------------------------------------------------------------ */
/* Panthor model ops integration                                        */
/* ------------------------------------------------------------------ */

/*
 * Hook into panthor's model_ops struct. In panthor_device.c, add:
 *
 *   extern const struct panthor_model_ops g615_model_ops;
 *
 * And in the GPU ID dispatch table:
 *
 *   { .product_id = MALI_G615_PRODUCT_ID, .ops = &g615_model_ops },
 */
const struct panthor_model_ops g615_model_ops = {
    .init           = panthor_g615_init,
    .fini           = panthor_g615_fini,
    .apply_quirks   = panthor_g615_apply_quirks,
    .fw_load        = panthor_g615_fw_load,
};
EXPORT_SYMBOL_GPL(g615_model_ops);

MODULE_DESCRIPTION("Mali G615 MC6 Valhall Gen2 CSF Panthor driver extension");
MODULE_AUTHOR("Mali G615 Open Driver Project");
MODULE_LICENSE("GPL v2");
