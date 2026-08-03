/* SPDX-License-Identifier: MIT */
/*
 * mali_kbase_device.c — /dev/mali0 device context implementation
 *
 * Handles open/close, property query, memory management,
 * CSF queue setup, and command submission for Mali G615 MC6.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <android/log.h>

#include "mali_kbase_device.h"

#define LOG_TAG "MaliG615"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

/* Kernel interface version we request */
#define KBASE_API_VERSION_MAJOR     3
#define KBASE_API_VERSION_MINOR     0

/* ------------------------------------------------------------------ */
/* Open / negotiate                                                     */
/* ------------------------------------------------------------------ */

int mali_device_open(struct mali_device *dev)
{
    struct kbase_ioctl_version_check ver = {
        .major = KBASE_API_VERSION_MAJOR,
        .minor = KBASE_API_VERSION_MINOR,
    };
    struct kbase_ioctl_set_flags flags = {
        .create_flags = 0,
    };

    memset(dev, 0, sizeof(*dev));
    pthread_mutex_init(&dev->lock, NULL);

    dev->fd = open(MALI_DEVICE_PATH, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (dev->fd < 0) {
        LOGE("Failed to open %s: %s", MALI_DEVICE_PATH, strerror(errno));
        return -errno;
    }

    /* Step 1: version check */
    if (ioctl(dev->fd, KBASE_IOCTL_VERSION_CHECK, &ver) < 0) {
        LOGE("Version check failed: %s", strerror(errno));
        goto err_close;
    }
    LOGI("mali_kbase version: %d.%d (requested %d.%d)",
         ver.major, ver.minor,
         KBASE_API_VERSION_MAJOR, KBASE_API_VERSION_MINOR);

    /* Step 2: set context flags */
    if (ioctl(dev->fd, KBASE_IOCTL_SET_FLAGS, &flags) < 0) {
        LOGE("Set flags failed: %s", strerror(errno));
        goto err_close;
    }

    /* Step 3: read GPU properties */
    if (mali_device_query_props(dev) < 0)
        goto err_close;

    /* Step 4: allocate sync memory (for CPU-GPU timeline seqnos) */
    int ret = mali_bo_alloc(dev, &dev->sync_mem,
                             4096,  /* one page of sync counters */
                             MALI_MEM_COHERENT | BASE_MEM_CSF_EVENT);
    if (ret < 0) {
        LOGE("Failed to alloc sync memory: %d", ret);
        goto err_close;
    }
    dev->sync_counters = mali_bo_map(dev, &dev->sync_mem);
    if (!dev->sync_counters) {
        LOGE("Failed to map sync memory");
        goto err_sync;
    }
    memset((void *)dev->sync_counters, 0, 4096);
    dev->next_seqno = 1;

    dev->initialized = true;
    LOGI("Mali G615 MC6 device opened: %d cores, %d L2 slices",
         dev->props.num_cores, dev->props.num_l2_slices);

    return 0;

err_sync:
    mali_bo_free(dev, &dev->sync_mem);
err_close:
    close(dev->fd);
    dev->fd = -1;
    return -1;
}

void mali_device_close(struct mali_device *dev)
{
    if (!dev->initialized)
        return;

    /* Destroy all queue groups */
    for (uint32_t i = 0; i < dev->num_groups; i++) {
        if (dev->groups[i].active)
            mali_queue_group_destroy(dev, &dev->groups[i]);
    }

    if (dev->sync_counters) {
        mali_bo_unmap(&dev->sync_mem);
        dev->sync_counters = NULL;
    }
    mali_bo_free(dev, &dev->sync_mem);

    close(dev->fd);
    dev->fd = -1;
    dev->initialized = false;

    pthread_mutex_destroy(&dev->lock);
}

/* ------------------------------------------------------------------ */
/* GPU property query                                                   */
/* ------------------------------------------------------------------ */

/* GPU props blob format: [key(2B)][size(1B)][value(size)] repeated */
static uint64_t parse_gpu_prop(const uint8_t *blob, uint32_t blob_sz,
                                uint32_t key)
{
    uint32_t off = 0;
    while (off + 3 <= blob_sz) {
        uint16_t k  = (uint16_t)(blob[off] | (blob[off+1] << 8));
        uint8_t  sz = blob[off+2];
        off += 3;
        if (off + sz > blob_sz) break;
        if (k == key) {
            uint64_t val = 0;
            memcpy(&val, blob + off, sz < 8 ? sz : 8);
            return val;
        }
        off += sz;
    }
    return 0;
}

int mali_device_query_props(struct mali_device *dev)
{
    uint8_t buf[4096];
    struct kbase_ioctl_get_gpuprops req = {
        .buffer = (uint64_t)(uintptr_t)buf,
        .size   = sizeof(buf),
        .flags  = 0,
    };

    int ret = ioctl(dev->fd, KBASE_IOCTL_GET_GPUPROPS, &req);
    if (ret < 0) {
        LOGE("GET_GPUPROPS failed: %s", strerror(errno));
        return -errno;
    }

    uint32_t sz = (uint32_t)ret;
    struct mali_gpu_props *p = &dev->props;

    p->product_id    = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_PRODUCT_ID);
    p->major_rev     = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_MAJOR_REVISION);
    p->minor_rev     = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_MINOR_REVISION);
    p->shader_present = parse_gpu_prop(buf, sz, KBASE_GPUPROP_SHADER_PRESENT);
    p->tiler_present = parse_gpu_prop(buf, sz, KBASE_GPUPROP_TILER_PRESENT);
    p->l2_present    = parse_gpu_prop(buf, sz, KBASE_GPUPROP_L2_PRESENT);
    p->thread_max_threads      = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_THREAD_MAX_THREADS);
    p->thread_max_workgroup_size = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_THREAD_MAX_WORKGROUP_SIZE);
    p->gpu_freq_khz_max = parse_gpu_prop(buf, sz, KBASE_GPUPROP_GPU_FREQ_KHZ_MAX);
    p->mmu_features  = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_MMU_FEATURES);
    p->as_present    = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_AS_PRESENT);
    p->coherency_mode = (uint32_t)parse_gpu_prop(buf, sz, KBASE_GPUPROP_COHERENCY_MODE);

    p->num_cores     = __builtin_popcountll(p->shader_present);
    p->num_l2_slices = __builtin_popcountll(p->l2_present);

    LOGI("GPU: product_id=0x%x rev=%d.%d cores=%d L2=%d freq=%llu KHz",
         p->product_id, p->major_rev, p->minor_rev,
         p->num_cores, p->num_l2_slices,
         (unsigned long long)p->gpu_freq_khz_max);

    return 0;
}

/* ------------------------------------------------------------------ */
/* Memory management                                                    */
/* ------------------------------------------------------------------ */

int mali_bo_alloc(struct mali_device *dev, struct mali_bo *bo,
                  uint64_t size, uint64_t flags)
{
    uint64_t pages = mali_page_count(size);
    struct kbase_ioctl_mem_alloc req = {
        .va_pages     = pages,
        .commit_pages = pages,
        .extent       = 0,
        .flags        = flags,
    };

    memset(bo, 0, sizeof(*bo));
    bo->size  = pages * PAGE_SIZE;
    bo->flags = flags;

    if (ioctl(dev->fd, KBASE_IOCTL_MEM_ALLOC, &req) < 0) {
        LOGE("MEM_ALLOC failed (size=%llu flags=0x%llx): %s",
             (unsigned long long)size, (unsigned long long)flags,
             strerror(errno));
        return -errno;
    }

    bo->gpu_va = req.gpu_va;
    return 0;
}

void mali_bo_free(struct mali_device *dev, struct mali_bo *bo)
{
    if (!bo->gpu_va) return;

    if (bo->cpu_addr)
        mali_bo_unmap(bo);

    struct kbase_ioctl_mem_free req = { .gpu_addr = bo->gpu_va };
    ioctl(dev->fd, KBASE_IOCTL_MEM_FREE, &req);
    bo->gpu_va = 0;
}

void *mali_bo_map(struct mali_device *dev, struct mali_bo *bo)
{
    if (bo->cpu_addr)
        return bo->cpu_addr;

    int prot = 0;
    if (bo->flags & BASE_MEM_PROT_CPU_RD) prot |= PROT_READ;
    if (bo->flags & BASE_MEM_PROT_CPU_WR) prot |= PROT_WRITE;

    /*
     * mali_kbase maps GPU BOs via mmap() with offset = gpu_va.
     * This works because the kernel driver intercepts mmap() calls
     * on /dev/mali0 and resolves the VA to the BO's backing pages.
     */
    void *addr = mmap(NULL, bo->size, prot, MAP_SHARED,
                      dev->fd, (off_t)bo->gpu_va);
    if (addr == MAP_FAILED) {
        LOGE("mmap BO failed (gpu_va=0x%llx size=%llu): %s",
             (unsigned long long)bo->gpu_va,
             (unsigned long long)bo->size,
             strerror(errno));
        return NULL;
    }

    bo->cpu_addr = addr;
    return addr;
}

void mali_bo_unmap(struct mali_bo *bo)
{
    if (bo->cpu_addr) {
        munmap(bo->cpu_addr, bo->size);
        bo->cpu_addr = NULL;
    }
}

void mali_bo_sync(struct mali_device *dev, struct mali_bo *bo, bool to_gpu)
{
    if (!bo->cpu_addr) return;

    struct kbase_ioctl_sync req = {
        .handle    = bo->gpu_va,
        .user_addr = (uint64_t)(uintptr_t)bo->cpu_addr,
        .size      = bo->size,
        .type      = to_gpu ? 0 : 1,
    };
    ioctl(dev->fd, KBASE_IOCTL_SYNC, &req);
}

int mali_bo_import_dmabuf(struct mali_device *dev, struct mali_bo *bo,
                           int dmabuf_fd, uint64_t flags)
{
    struct kbase_ioctl_mem_import req = {
        .flags   = flags,
        .phandle = (uint64_t)dmabuf_fd,
        .type    = 2,  /* dmabuf */
    };

    memset(bo, 0, sizeof(*bo));
    if (ioctl(dev->fd, KBASE_IOCTL_MEM_IMPORT, &req) < 0) {
        LOGE("MEM_IMPORT dmabuf failed (fd=%d): %s", dmabuf_fd, strerror(errno));
        return -errno;
    }

    bo->gpu_va  = req.gpu_va;
    bo->size    = req.va_pages * PAGE_SIZE;
    bo->flags   = flags;
    bo->imported = true;
    return 0;
}

/* ------------------------------------------------------------------ */
/* CSF queue group                                                      */
/* ------------------------------------------------------------------ */

int mali_queue_group_create(struct mali_device *dev,
                             struct mali_queue_group *grp,
                             uint32_t num_queues,
                             uint8_t priority)
{
    struct kbase_ioctl_cs_queue_group_create req = {
        .tiler_mask    = dev->props.tiler_present,
        .fragment_mask = dev->props.shader_present,
        .compute_mask  = dev->props.shader_present,
        .cs_min        = (uint8_t)num_queues,
        .priority      = priority,
        .tiler_max     = (uint32_t)__builtin_popcountll(dev->props.tiler_present),
        .fragment_max  = dev->props.num_cores,
        .compute_max   = dev->props.num_cores,
        .csi_handlers  = 0,
        .reserved      = 0,
    };

    memset(grp, 0, sizeof(*grp));

    if (ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_GROUP_CREATE, &req) < 0) {
        LOGE("CS_QUEUE_GROUP_CREATE failed: %s", strerror(errno));
        return -errno;
    }

    grp->handle     = req.group_handle;
    grp->num_queues = num_queues;

    /* Init tiler heap for this group */
    int ret = mali_tiler_heap_init(dev, grp);
    if (ret < 0) {
        LOGW("Tiler heap init failed (%d), rendering may be limited", ret);
        /* non-fatal — compute-only workloads don't need tiler */
    }

    /* Allocate and bind each command stream */
    for (uint32_t i = 0; i < num_queues; i++) {
        ret = mali_cs_queue_init(dev, &grp->queues[i],
                                  grp->handle, (uint8_t)i, priority);
        if (ret < 0) {
            LOGE("Failed to init CS queue %d: %d", i, ret);
            /* tear down what we created */
            for (uint32_t j = 0; j < i; j++)
                mali_cs_queue_fini(dev, &grp->queues[j]);
            mali_tiler_heap_term(dev, grp);
            return ret;
        }
    }

    grp->active = true;
    LOGI("Queue group created: handle=%d queues=%d", grp->handle, num_queues);
    return 0;
}

void mali_queue_group_destroy(struct mali_device *dev,
                               struct mali_queue_group *grp)
{
    if (!grp->active) return;

    for (uint32_t i = 0; i < grp->num_queues; i++)
        mali_cs_queue_fini(dev, &grp->queues[i]);

    mali_tiler_heap_term(dev, grp);

    struct kbase_ioctl_cs_queue_group_term req = {
        .group_handle = grp->handle,
    };
    ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_GROUP_TERMINATE, &req);
    grp->active = false;
}

/* ------------------------------------------------------------------ */
/* CSF command stream queue                                            */
/* ------------------------------------------------------------------ */

int mali_cs_queue_init(struct mali_device *dev, struct mali_cs_queue *q,
                        uint8_t group_handle, uint8_t csi_index,
                        uint8_t priority)
{
    memset(q, 0, sizeof(*q));
    pthread_mutex_init(&q->lock, NULL);
    q->group_handle = group_handle;
    q->csi_index    = csi_index;

    /* Allocate ring buffer */
    struct kbase_ioctl_cs_queue_alloc alloc_req = {
        .buffer_size = MALI_RING_BUFFER_SIZE,
        .priority    = priority,
    };
    if (ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_ALLOC, &alloc_req) < 0) {
        LOGE("CS_QUEUE_ALLOC failed: %s", strerror(errno));
        return -errno;
    }

    q->ring_buf.gpu_va = alloc_req.buffer_gpu_addr;
    q->ring_buf.size   = MALI_RING_BUFFER_SIZE;
    q->ring_buf.flags  = MALI_MEM_CS_RING;
    q->doorbell_nr     = alloc_req.doorbell_nr;

    /* Map ring buffer CPU-side */
    q->ring_buf.cpu_addr = mmap(NULL, MALI_RING_BUFFER_SIZE,
                                 PROT_READ | PROT_WRITE, MAP_SHARED,
                                 dev->fd, (off_t)alloc_req.buffer_gpu_addr);
    if (q->ring_buf.cpu_addr == MAP_FAILED) {
        LOGE("Failed to map ring buffer: %s", strerror(errno));
        q->ring_buf.cpu_addr = NULL;
        goto err_free;
    }

    /* Bind queue to group */
    struct kbase_ioctl_cs_queue_bind bind_req = {
        .buffer_gpu_addr = alloc_req.buffer_gpu_addr,
        .group_handle    = group_handle,
        .csi_index       = csi_index,
    };
    if (ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_BIND, &bind_req) < 0) {
        LOGE("CS_QUEUE_BIND failed: %s", strerror(errno));
        goto err_unmap;
    }

    /* Map doorbell page */
    q->doorbell = mmap(NULL, PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
                        dev->fd, (off_t)bind_req.mmap_handle);
    if (q->doorbell == MAP_FAILED) {
        LOGE("Failed to map doorbell: %s", strerror(errno));
        q->doorbell = NULL;
        goto err_unmap;
    }

    q->insert = 0;
    q->active = true;
    return 0;

err_unmap:
    if (q->ring_buf.cpu_addr)
        munmap(q->ring_buf.cpu_addr, MALI_RING_BUFFER_SIZE);
err_free:
    {
        struct kbase_ioctl_cs_queue_free free_req = {
            .buffer_gpu_addr = alloc_req.buffer_gpu_addr,
        };
        ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_FREE, &free_req);
    }
    return -1;
}

void mali_cs_queue_fini(struct mali_device *dev, struct mali_cs_queue *q)
{
    if (!q->active) return;

    if (q->doorbell)
        munmap((void *)q->doorbell, PAGE_SIZE);
    if (q->ring_buf.cpu_addr)
        munmap(q->ring_buf.cpu_addr, MALI_RING_BUFFER_SIZE);

    struct kbase_ioctl_cs_queue_free req = {
        .buffer_gpu_addr = q->ring_buf.gpu_va,
    };
    ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_FREE, &req);

    pthread_mutex_destroy(&q->lock);
    q->active = false;
}

/* ------------------------------------------------------------------ */
/* Tiler heap                                                           */
/* ------------------------------------------------------------------ */

int mali_tiler_heap_init(struct mali_device *dev, struct mali_queue_group *grp)
{
    struct kbase_ioctl_cs_tiler_heap_init req = {
        .chunk_size      = MALI_TILER_CHUNK_SIZE,
        .initial_chunks  = MALI_TILER_INIT_CHUNKS,
        .max_chunks      = MALI_TILER_MAX_CHUNKS,
        .target_in_flight = 65535,
    };

    if (ioctl(dev->fd, KBASE_IOCTL_CS_TILER_HEAP_INIT, &req) < 0) {
        LOGE("TILER_HEAP_INIT failed: %s", strerror(errno));
        return -errno;
    }

    grp->tiler_heap_va = req.gpu_heap_va;
    LOGI("Tiler heap: gpu_va=0x%llx", (unsigned long long)grp->tiler_heap_va);
    return 0;
}

void mali_tiler_heap_term(struct mali_device *dev, struct mali_queue_group *grp)
{
    if (!grp->tiler_heap_va) return;

    struct kbase_ioctl_cs_tiler_heap_term req = {
        .gpu_heap_va = grp->tiler_heap_va,
    };
    ioctl(dev->fd, KBASE_IOCTL_CS_TILER_HEAP_TERM, &req);
    grp->tiler_heap_va = 0;
}

/* ------------------------------------------------------------------ */
/* Command emission helpers                                            */
/* ------------------------------------------------------------------ */

void mali_cs_emit(struct mali_cs_queue *q, const uint32_t *words, uint32_t count)
{
    volatile uint8_t *ring = (volatile uint8_t *)q->ring_buf.cpu_addr;
    uint32_t mask = MALI_RING_BUFFER_SIZE - 1;

    pthread_mutex_lock(&q->lock);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t pos = (q->insert + i * 4) & mask;
        uint32_t w = words[i];
        ring[pos+0] = (w >>  0) & 0xFF;
        ring[pos+1] = (w >>  8) & 0xFF;
        ring[pos+2] = (w >> 16) & 0xFF;
        ring[pos+3] = (w >> 24) & 0xFF;
    }
    q->insert += count * 4;
    pthread_mutex_unlock(&q->lock);
}

void mali_cs_kick(struct mali_cs_queue *q)
{
    struct kbase_ioctl_cs_queue_kick kick = {
        .buffer_gpu_addr = q->ring_buf.gpu_va,
    };
    /* Writing to the doorbell is faster than ioctl for frequent kicks */
    if (q->doorbell) {
        __atomic_store_n((volatile uint32_t *)q->doorbell,
                          q->insert, __ATOMIC_RELEASE);
    }
    /* Also issue the ioctl as fallback / for the kernel to notice */
    /* ioctl(dev->fd, KBASE_IOCTL_CS_QUEUE_KICK, &kick); */
    (void)kick;
}

void mali_cs_emit_nop(struct mali_cs_queue *q)
{
    uint32_t cmd = CSF_CMD(CSF_OP_NOP, 1);
    mali_cs_emit(q, &cmd, 1);
}

void mali_cs_emit_flush(struct mali_cs_queue *q, uint32_t flags)
{
    uint32_t cmds[2] = {
        CSF_CMD(CSF_OP_FLUSH_CACHE, 2),
        flags,
    };
    mali_cs_emit(q, cmds, 2);
}

void mali_cs_emit_sync_set(struct mali_cs_queue *q,
                            uint64_t sync_addr, uint32_t value)
{
    uint32_t cmds[4] = {
        CSF_CMD(CSF_OP_SYNC_SET32, 4),
        (uint32_t)(sync_addr & 0xFFFFFFFF),
        (uint32_t)(sync_addr >> 32),
        value,
    };
    mali_cs_emit(q, cmds, 4);
}

void mali_cs_emit_sync_wait(struct mali_cs_queue *q,
                             uint64_t sync_addr, uint32_t value)
{
    uint32_t cmds[4] = {
        CSF_CMD(CSF_OP_SYNC_WAIT, 4),
        (uint32_t)(sync_addr & 0xFFFFFFFF),
        (uint32_t)(sync_addr >> 32),
        value,
    };
    mali_cs_emit(q, cmds, 4);
}

int mali_cs_wait(struct mali_device *dev, struct mali_cs_queue *q,
                  uint64_t seqno, uint64_t timeout_ns)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t deadline = (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec + timeout_ns;

    /* Spin-wait on the sync counter — coherent memory so no explicit sync */
    while (1) {
        uint64_t cur = __atomic_load_n(dev->sync_counters, __ATOMIC_ACQUIRE);
        if (cur >= seqno)
            return 0;

        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t now = (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
        if (now >= deadline)
            return -ETIMEDOUT;

        /* Short yield to avoid burning CPU while waiting */
        struct timespec sleep_ts = { .tv_sec = 0, .tv_nsec = 100000 }; /* 100µs */
        nanosleep(&sleep_ts, NULL);
    }
}
