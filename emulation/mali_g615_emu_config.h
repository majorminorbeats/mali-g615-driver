/* SPDX-License-Identifier: MIT */
/*
 * Mali G615 MC6 — Emulation tuning layer
 *
 * Runtime configuration for Eden (Switch/Yuzu-fork), RPCS3 (PS3),
 * Vita3K (PS Vita) on MediaTek Dimensity 8300 devices.
 *
 * Use via environment variables or the pan_g615_emu_config API.
 */

#ifndef _MALI_G615_EMU_CONFIG_H_
#define _MALI_G615_EMU_CONFIG_H_

#include <stdint.h>
#include <stdbool.h>

/* ------------------------------------------------------------------ */
/* Emulator type flags (bitmask)                                        */
/* ------------------------------------------------------------------ */

#define G615_EMU_NONE       0x00
#define G615_EMU_EDEN       0x01    /* Nintendo Switch — Eden (Yuzu fork) */
#define G615_EMU_RYUJINX    0x02    /* Nintendo Switch — Ryujinx (kept for compat) */
#define G615_EMU_RPCS3      0x04    /* PlayStation 3 */
#define G615_EMU_VITA3K     0x08    /* PlayStation Vita */

/* Eden is our primary Switch backend */
#define G615_EMU_SWITCH     G615_EMU_EDEN

/* ------------------------------------------------------------------ */
/* Feature tuning flags                                                 */
/* ------------------------------------------------------------------ */

#define G615_OPT_FP16_PROMOTE       (1u << 0)   /* FP32→FP16 shader promo */
#define G615_OPT_IDVS               (1u << 1)   /* Index-Driven VS */
#define G615_OPT_LARGE_PAGES        (1u << 2)   /* 2MB MMU pages for guest RAM */
#define G615_OPT_AFBC_RENDER        (1u << 3)   /* AFBC on render targets */
#define G615_OPT_PIPELINE_CACHE     (1u << 4)   /* Aggressive pipeline caching */
#define G615_OPT_ASYNC_COMPILE      (1u << 5)   /* Background shader compilation */
#define G615_OPT_COHERENT_GUEST_MEM (1u << 6)   /* PBHA coherency for guest RAM */
#define G615_OPT_PERF_BOOST         (1u << 7)   /* Max GPU freq during gameplay */
#define G615_OPT_STRIP_PRECISE      (1u << 8)   /* Remove precise qualifiers */
#define G615_OPT_BATCH_DESCRIPTORS  (1u << 9)   /* Batch descriptor set updates */
#define G615_OPT_THREADED_SUBMIT    (1u << 10)  /* Multi-threaded cmd submission */

/* Default optimization sets per emulator */

/*
 * Eden (Yuzu fork) tuning:
 *   - Uses Yuzu's memory model: 39-bit guest VA (not 48-bit like Ryujinx)
 *   - Heavy use of VK_EXT_extended_dynamic_state / dynamic_state2
 *   - Yuzu's shader decompiler generates more FP32; FP16 promote is safe
 *   - Uses VK_KHR_pipeline_library for faster shader builds
 *   - Threaded GPU submission is core to Eden's perf model
 *   - AFBC can be enabled; Eden respects VK_EXT_image_compression_control
 */
#define G615_OPT_EDEN_DEFAULT     (G615_OPT_FP16_PROMOTE     | \
                                    G615_OPT_IDVS             | \
                                    G615_OPT_LARGE_PAGES      | \
                                    G615_OPT_AFBC_RENDER      | \
                                    G615_OPT_PIPELINE_CACHE   | \
                                    G615_OPT_ASYNC_COMPILE    | \
                                    G615_OPT_PERF_BOOST       | \
                                    G615_OPT_BATCH_DESCRIPTORS | \
                                    G615_OPT_THREADED_SUBMIT)

#define G615_OPT_RYUJINX_DEFAULT  (G615_OPT_FP16_PROMOTE    | \
                                    G615_OPT_IDVS            | \
                                    G615_OPT_LARGE_PAGES      | \
                                    G615_OPT_PIPELINE_CACHE   | \
                                    G615_OPT_ASYNC_COMPILE    | \
                                    G615_OPT_PERF_BOOST       | \
                                    G615_OPT_THREADED_SUBMIT)

#define G615_OPT_RPCS3_DEFAULT    (G615_OPT_IDVS             | \
                                    G615_OPT_LARGE_PAGES      | \
                                    G615_OPT_AFBC_RENDER      | \
                                    G615_OPT_PIPELINE_CACHE   | \
                                    G615_OPT_COHERENT_GUEST_MEM | \
                                    G615_OPT_PERF_BOOST       | \
                                    G615_OPT_BATCH_DESCRIPTORS)

#define G615_OPT_VITA3K_DEFAULT   (G615_OPT_FP16_PROMOTE     | \
                                    G615_OPT_PIPELINE_CACHE   | \
                                    G615_OPT_STRIP_PRECISE    | \
                                    G615_OPT_AFBC_RENDER      | \
                                    G615_OPT_ASYNC_COMPILE)

/* ------------------------------------------------------------------ */
/* Guest memory layout (virtual address space)                         */
/* ------------------------------------------------------------------ */

/*
 * Eden (Yuzu-fork) Switch NX memory map:
 *   Eden uses a 39-bit guest VA space (Yuzu heritage), split into:
 *     ASLR region : 0x0000000000 - 0x007FFFFFFF  (2GB, 32-bit compat)
 *     Stack/heap  : 0x2000000000 - 0x3FFFFFFFFF
 *     GPU heap    : 0x4000000000 - 0x7FFFFFFFFF  (256GB GPU VA pool)
 *   This is narrower than Ryujinx's 48-bit layout — our MMU AS slot
 *   for Eden only needs to cover 39 bits, saving translation table RAM.
 */
#define EDEN_GUEST_CPU_BASE         0x0000000000ULL
#define EDEN_GUEST_CPU_SIZE         (0x80ULL << 30)         /* 128GB */
#define EDEN_GUEST_GPU_BASE         0x4000000000ULL         /* Yuzu NVFlinger GPU pool */
#define EDEN_GUEST_GPU_SIZE         (0x40ULL << 30)         /* 64GB GPU VA */
#define EDEN_GUEST_RAM_SIZE         (4ULL * 1024 * 1024 * 1024)   /* 4GB LPDDR5 */
#define EDEN_GUEST_VRAM_SIZE        (1ULL * 1024 * 1024 * 1024)   /* 1GB unified */

/* Ryujinx uses 48-bit VA (kept for reference) */
#define RYUJINX_GUEST_CPU_BASE      0x0000008000000000ULL
#define RYUJINX_GUEST_GPU_BASE      0x0000010000000000ULL
#define RYUJINX_GUEST_RAM_SIZE      (4ULL * 1024 * 1024 * 1024)
#define RYUJINX_GUEST_VRAM_SIZE     (1ULL * 1024 * 1024 * 1024)

/* PS3 RSX memory map */
#define RPCS3_RSX_LOCAL_BASE        0xC0000000ULL
#define RPCS3_RSX_LOCAL_SIZE        (256 * 1024 * 1024) /* 256MB VRAM */
#define RPCS3_MAIN_MEM_BASE         0x00000000ULL
#define RPCS3_MAIN_MEM_SIZE         (256 * 1024 * 1024) /* 256MB XDR RAM */

/* PS Vita GXM memory map */
#define VITA3K_GXM_GPU_BASE         0xE0000000ULL
#define VITA3K_GXM_CDRAM_BASE       0x40000000ULL
#define VITA3K_GXM_CDRAM_SIZE       (192 * 1024 * 1024) /* 192MB CDRAM */
#define VITA3K_GXM_USER_BASE        0x80000000ULL

/* ------------------------------------------------------------------ */
/* Config struct                                                        */
/* ------------------------------------------------------------------ */

struct mali_g615_emu_config {
    /* Which emulator we're tuning for */
    unsigned emulator;              /* G615_EMU_* */

    /* Active optimization flags */
    unsigned opt_flags;            /* G615_OPT_* */

    /* GPU performance level during emulation (0=min, 7=peak) */
    int      perf_level;

    /* Shader cache path (NULL = use default /data/local/tmp/g615_cache/) */
    const char *shader_cache_path;

    /* Max async compile threads (0 = use nproc/2) */
    int      async_compile_threads;

    /* Guest memory regions */
    uint64_t guest_gpu_base;
    uint64_t guest_gpu_size;
    uint64_t guest_cpu_base;
    uint64_t guest_cpu_size;

    /* Debug flags */
    bool     log_shader_compile;
    bool     log_gpu_faults;
    bool     capture_renderdoc;     /* Enable RenderDoc capture support */
    bool     validate_descriptors;  /* Extra Vulkan validation (slow) */
};

/* ------------------------------------------------------------------ */
/* API                                                                  */
/* ------------------------------------------------------------------ */

/* Initialize config from environment variables */
int mali_g615_emu_config_from_env(struct mali_g615_emu_config *cfg,
                                   unsigned emulator);

/* Apply config to an open DRM device fd */
int mali_g615_emu_config_apply(int drm_fd,
                                const struct mali_g615_emu_config *cfg);

/* Auto-detect running emulator from /proc/self/cmdline */
unsigned mali_g615_detect_emulator(void);

/* Set GPU perf level (writes to sysfs DVFS interface on D8300) */
int mali_g615_set_perf_level(int level);

/* ------------------------------------------------------------------ */
/* Environment variable interface                                       */
/* ------------------------------------------------------------------ */

/*
 * Set these before launching the emulator:
 *
 *   MALI_G615_EMU=eden|ryujinx|rpcs3|vita3k
 *   MALI_G615_PERF_LEVEL=0..7          (default: 6)
 *   MALI_G615_OPT_DISABLE=fp16,idvs    (comma-separated opts to disable)
 *   MALI_G615_SHADER_CACHE=/path/to/cache
 *   MALI_G615_ASYNC_THREADS=4
 *   MALI_G615_LOG_SHADERS=1
 *   MALI_G615_CAPTURE=1                (RenderDoc)
 */
#define G615_ENV_EMU            "MALI_G615_EMU"
#define G615_ENV_PERF           "MALI_G615_PERF_LEVEL"
#define G615_ENV_OPT_DISABLE    "MALI_G615_OPT_DISABLE"
#define G615_ENV_CACHE          "MALI_G615_SHADER_CACHE"
#define G615_ENV_THREADS        "MALI_G615_ASYNC_THREADS"
#define G615_ENV_LOG_SHADERS    "MALI_G615_LOG_SHADERS"
#define G615_ENV_CAPTURE        "MALI_G615_CAPTURE"

/* Default shader cache location (Android) */
#define G615_DEFAULT_CACHE_PATH  "/data/local/tmp/mali_g615_shader_cache"

#endif /* _MALI_G615_EMU_CONFIG_H_ */
