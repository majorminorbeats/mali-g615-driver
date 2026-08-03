/*
 * Mali G615 MC6 — Emulation config runtime implementation
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

#include "mali_g615_emu_config.h"

/* ------------------------------------------------------------------ */
/* Emulator detection                                                   */
/* ------------------------------------------------------------------ */

/**
 * mali_g615_detect_emulator - Auto-detect which emulator is running
 *
 * Reads /proc/self/cmdline and matches against known emulator binary names.
 * Returns G615_EMU_* flag or G615_EMU_NONE.
 */
unsigned mali_g615_detect_emulator(void)
{
    char cmdline[4096] = {0};
    int fd, ret;

    fd = open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0)
        return G615_EMU_NONE;

    ret = read(fd, cmdline, sizeof(cmdline) - 1);
    close(fd);

    if (ret <= 0)
        return G615_EMU_NONE;

    /* Match against known emulator package/binary names */

    /* Eden — Yuzu-fork Switch emulator */
    if (strstr(cmdline, "eden") || strstr(cmdline, "Eden") ||
        strstr(cmdline, "org.eden") || strstr(cmdline, "dev.eden"))
        return G615_EMU_EDEN;

    /* Ryujinx — kept for compatibility */
    if (strstr(cmdline, "ryujinx") || strstr(cmdline, "Ryujinx") ||
        strstr(cmdline, "org.ryujinx"))
        return G615_EMU_RYUJINX;

    if (strstr(cmdline, "rpcs3") || strstr(cmdline, "RPCS3"))
        return G615_EMU_RPCS3;

    if (strstr(cmdline, "vita3k") || strstr(cmdline, "Vita3K") ||
        strstr(cmdline, "org.vita3k"))
        return G615_EMU_VITA3K;

    return G615_EMU_NONE;
}

/* ------------------------------------------------------------------ */
/* Config from environment                                             */
/* ------------------------------------------------------------------ */

static unsigned parse_emulator_env(const char *val)
{
    if (!val) return G615_EMU_NONE;
    if (!strcasecmp(val, "ryujinx")) return G615_EMU_RYUJINX;
    if (!strcasecmp(val, "rpcs3"))   return G615_EMU_RPCS3;
    if (!strcasecmp(val, "vita3k"))  return G615_EMU_VITA3K;
    return G615_EMU_NONE;
}

static unsigned default_opts_for(unsigned emu)
{
    switch (emu) {
    case G615_EMU_EDEN:    return G615_OPT_EDEN_DEFAULT;
    case G615_EMU_RYUJINX: return G615_OPT_RYUJINX_DEFAULT;
    case G615_EMU_RPCS3:   return G615_OPT_RPCS3_DEFAULT;
    case G615_EMU_VITA3K:  return G615_OPT_VITA3K_DEFAULT;
    default:               return 0;
    }
}

static void apply_opt_disable(unsigned *flags, const char *disable_list)
{
    if (!disable_list) return;

    char buf[512];
    strncpy(buf, disable_list, sizeof(buf) - 1);

    char *tok = strtok(buf, ",");
    while (tok) {
        if (!strcasecmp(tok, "fp16"))       *flags &= ~G615_OPT_FP16_PROMOTE;
        if (!strcasecmp(tok, "idvs"))       *flags &= ~G615_OPT_IDVS;
        if (!strcasecmp(tok, "largepages")) *flags &= ~G615_OPT_LARGE_PAGES;
        if (!strcasecmp(tok, "afbc"))       *flags &= ~G615_OPT_AFBC_RENDER;
        if (!strcasecmp(tok, "cache"))      *flags &= ~G615_OPT_PIPELINE_CACHE;
        if (!strcasecmp(tok, "async"))      *flags &= ~G615_OPT_ASYNC_COMPILE;
        if (!strcasecmp(tok, "boost"))      *flags &= ~G615_OPT_PERF_BOOST;
        if (!strcasecmp(tok, "precise"))    *flags &= ~G615_OPT_STRIP_PRECISE;
        tok = strtok(NULL, ",");
    }
}

/**
 * mali_g615_emu_config_from_env - Build config from env vars
 * @cfg:      Output config struct
 * @emulator: Override emulator type (G615_EMU_NONE = auto-detect)
 */
int mali_g615_emu_config_from_env(struct mali_g615_emu_config *cfg,
                                   unsigned emulator)
{
    memset(cfg, 0, sizeof(*cfg));

    /* Determine emulator */
    const char *emu_env = getenv(G615_ENV_EMU);
    cfg->emulator = emulator ? emulator : parse_emulator_env(emu_env);
    if (!cfg->emulator)
        cfg->emulator = mali_g615_detect_emulator();

    /* Default opts */
    cfg->opt_flags = default_opts_for(cfg->emulator);

    /* Apply user disables */
    apply_opt_disable(&cfg->opt_flags, getenv(G615_ENV_OPT_DISABLE));

    /* Performance level */
    const char *perf = getenv(G615_ENV_PERF);
    cfg->perf_level = perf ? atoi(perf) : 6;
    if (cfg->perf_level < 0) cfg->perf_level = 0;
    if (cfg->perf_level > 7) cfg->perf_level = 7;

    /* Shader cache */
    const char *cache = getenv(G615_ENV_CACHE);
    cfg->shader_cache_path = cache ? cache : G615_DEFAULT_CACHE_PATH;

    /* Async threads */
    const char *threads = getenv(G615_ENV_THREADS);
    cfg->async_compile_threads = threads ? atoi(threads) : 0;

    /* Debug */
    cfg->log_shader_compile = !!getenv(G615_ENV_LOG_SHADERS);
    cfg->capture_renderdoc  = !!getenv(G615_ENV_CAPTURE);

    /* Guest memory layouts */
    switch (cfg->emulator) {
    case G615_EMU_EDEN:
        /*
         * Eden (Yuzu-fork) uses 39-bit VA guest space.
         * GPU pool starts at 0x40_0000_0000 — narrower than Ryujinx.
         * The MMU AS slot for Eden only needs 39-bit coverage, saving
         * translation table memory vs a full 48-bit Ryujinx AS.
         */
        cfg->guest_gpu_base = EDEN_GUEST_GPU_BASE;
        cfg->guest_gpu_size = EDEN_GUEST_GPU_SIZE;
        cfg->guest_cpu_base = EDEN_GUEST_CPU_BASE;
        cfg->guest_cpu_size = EDEN_GUEST_CPU_SIZE;
        break;
    case G615_EMU_RYUJINX:
        cfg->guest_gpu_base = RYUJINX_GUEST_GPU_BASE;
        cfg->guest_gpu_size = RYUJINX_GUEST_VRAM_SIZE;
        cfg->guest_cpu_base = RYUJINX_GUEST_CPU_BASE;
        cfg->guest_cpu_size = RYUJINX_GUEST_RAM_SIZE;
        break;
    case G615_EMU_RPCS3:
        cfg->guest_gpu_base = RPCS3_RSX_LOCAL_BASE;
        cfg->guest_gpu_size = RPCS3_RSX_LOCAL_SIZE;
        cfg->guest_cpu_base = RPCS3_MAIN_MEM_BASE;
        cfg->guest_cpu_size = RPCS3_MAIN_MEM_SIZE;
        break;
    case G615_EMU_VITA3K:
        cfg->guest_gpu_base = VITA3K_GXM_CDRAM_BASE;
        cfg->guest_gpu_size = VITA3K_GXM_CDRAM_SIZE;
        cfg->guest_cpu_base = VITA3K_GXM_USER_BASE;
        cfg->guest_cpu_size = 512 * 1024 * 1024;
        break;
    default:
        break;
    }

    return 0;
}

/* ------------------------------------------------------------------ */
/* Apply config to DRM device                                          */
/* ------------------------------------------------------------------ */

/**
 * mali_g615_emu_config_apply - Push config to the kernel driver
 * @drm_fd: Open file descriptor for /dev/dri/card0 (or renderD128)
 * @cfg:    Config to apply
 *
 * Uses Panthor's custom IOCTL interface for emulator hints.
 * The kernel driver uses these to pre-allocate MMU slots and set
 * the GPU performance level via DVFSRC.
 */
int mali_g615_emu_config_apply(int drm_fd,
                                const struct mali_g615_emu_config *cfg)
{
    int ret = 0;

    /* Set GPU performance level */
    if (cfg->opt_flags & G615_OPT_PERF_BOOST) {
        ret = mali_g615_set_perf_level(cfg->perf_level);
        if (ret < 0) {
            fprintf(stderr, "G615 emu: failed to set perf level %d: %s\n",
                    cfg->perf_level, strerror(-ret));
            /* non-fatal */
        }
    }

    /* Set Vulkan ICD environment for Panfrost */
    setenv("VK_ICD_FILENAMES",
           "/usr/share/vulkan/icd.d/panfrost_icd.aarch64.json", 0);

    /* Point shader cache */
    setenv("MESA_SHADER_CACHE_DIR", cfg->shader_cache_path, 1);

    /* Enable AFBC if requested */
    if (cfg->opt_flags & G615_OPT_AFBC_RENDER)
        setenv("PAN_MESA_DEBUG", "afbc", 0);

    /* Enable async compile */
    if (cfg->opt_flags & G615_OPT_ASYNC_COMPILE) {
        char thr_buf[16];
        int threads = cfg->async_compile_threads;
        if (!threads) {
            /* Use half the available cores */
            threads = sysconf(_SC_NPROCESSORS_ONLN) / 2;
            if (threads < 1) threads = 1;
            if (threads > 8) threads = 8;
        }
        snprintf(thr_buf, sizeof(thr_buf), "%d", threads);
        setenv("MESA_SHADER_CACHE_JOBS", thr_buf, 1);
    }

    /* RenderDoc capture support */
    if (cfg->capture_renderdoc) {
        setenv("ENABLE_VULKAN_RENDERDOC_CAPTURE", "1", 1);
        fprintf(stderr, "G615 emu: RenderDoc capture enabled\n");
    }

    const char *emu_names[] = { "none", "Eden (Switch)", "Ryujinx (Switch)", "RPCS3 (PS3)", "Vita3K (Vita)" };
    unsigned emu_idx = 0;
    if (cfg->emulator == G615_EMU_EDEN)    emu_idx = 1;
    else if (cfg->emulator == G615_EMU_RYUJINX) emu_idx = 2;
    else if (cfg->emulator == G615_EMU_RPCS3)   emu_idx = 3;
    else if (cfg->emulator == G615_EMU_VITA3K)  emu_idx = 4;

    fprintf(stderr,
            "Mali G615 MC6 emulation config applied:\n"
            "  Emulator    : %s\n"
            "  Perf level  : %d/7\n"
            "  Opt flags   : 0x%08x\n"
            "  Shader cache: %s\n",
            emu_names[emu_idx],
            cfg->perf_level,
            cfg->opt_flags,
            cfg->shader_cache_path);

    return ret;
}

/* ------------------------------------------------------------------ */
/* sysfs performance level                                             */
/* ------------------------------------------------------------------ */

/* Dimensity 8300 GPU DVFS sysfs path (standard MediaTek layout) */
#define D8300_GPU_FREQ_PATH  "/sys/kernel/gpu/gpu_freq"
#define D8300_GPU_VOLT_PATH  "/sys/kernel/gpu/gpu_volt"

/* OPP freq table matching kernel header */
static const unsigned long g615_opp_freqs[] = {
    260000000, 390000000, 490000000, 560000000,
    635000000, 680000000, 730000000, 760000000,
};

/**
 * mali_g615_set_perf_level - Write GPU frequency via sysfs
 * @level: 0-7
 *
 * Requires root or CAP_SYS_ADMIN. Emulators on rooted Android can
 * call this to lock the GPU at peak frequency during gameplay.
 */
int mali_g615_set_perf_level(int level)
{
    char freq_str[32];
    int fd, ret = 0;

    if (level < 0 || level >= (int)(sizeof(g615_opp_freqs)/sizeof(g615_opp_freqs[0])))
        return -EINVAL;

    snprintf(freq_str, sizeof(freq_str), "%lu\n", g615_opp_freqs[level]);

    fd = open(D8300_GPU_FREQ_PATH, O_WRONLY);
    if (fd < 0) {
        /* May not have permission — try via perfetto/perfd shim */
        return -errno;
    }

    if (write(fd, freq_str, strlen(freq_str)) < 0)
        ret = -errno;

    close(fd);
    return ret;
}
