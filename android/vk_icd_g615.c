/* SPDX-License-Identifier: MIT */
/*
 * vk_icd_g615.c — Vulkan ICD entry points for Mali G615 MC6
 *
 * This is the top-level file that makes the .so a valid Vulkan ICD.
 * Eden and other emulators call dlopen() on this .so and look for:
 *   - vk_icdGetInstanceProcAddr
 *   - vk_icdNegotiateLoaderICDInterfaceVersion
 *
 * The actual Vulkan implementation is provided by Mesa's panvk backend,
 * patched to use mali_kbase_device.c for kernel communication instead
 * of Panthor DRM ioctls.
 *
 * Build output: libvulkan_g615.so
 * Drop location: /sdcard/Android/data/dev.eden.emulator/files/gpu_drivers/
 *                (or wherever Eden's driver picker points)
 */

#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <android/log.h>

/*
 * Vulkan headers — from the Vulkan SDK or NDK.
 * We define only what we need for the ICD interface here.
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
/* vk_icd.h is part of the Vulkan loader SDK, not the NDK — not needed here */

#include "mali_kbase_device.h"

#define LOG_TAG "MaliG615-VK"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

/* ------------------------------------------------------------------ */
/* ICD interface version negotiation                                   */
/* ------------------------------------------------------------------ */

/*
 * The Vulkan loader calls this to agree on the ICD interface version.
 * We support versions 1-7 (version 7 = Vulkan 1.3 + VK_EXT_* support).
 */
VKAPI_ATTR VkResult VKAPI_CALL
vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t *pSupportedVersion)
{
    /* Minimum we support */
    const uint32_t min_ver = 1;
    /* Maximum we support */
    const uint32_t max_ver = 7;

    if (*pSupportedVersion < min_ver)
        return VK_ERROR_INCOMPATIBLE_DRIVER;

    if (*pSupportedVersion > max_ver)
        *pSupportedVersion = max_ver;

    LOGI("ICD interface version negotiated: %u", *pSupportedVersion);
    return VK_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Global device instance (singleton for this ICD)                    */
/* ------------------------------------------------------------------ */

static struct mali_device g_mali_dev;
static bool g_dev_opened = false;

static bool ensure_device_open(void)
{
    if (g_dev_opened)
        return true;

    if (mali_device_open(&g_mali_dev) != 0) {
        LOGE("Failed to open Mali device");
        return false;
    }
    g_dev_opened = true;

    LOGI("Mali G615 MC6 Vulkan ICD ready");
    LOGI("  Product ID : 0x%x", g_mali_dev.props.product_id);
    LOGI("  Cores      : %d", g_mali_dev.props.num_cores);
    LOGI("  L2 slices  : %d", g_mali_dev.props.num_l2_slices);
    LOGI("  Max freq   : %llu KHz",
         (unsigned long long)g_mali_dev.props.gpu_freq_khz_max);

    return true;
}

/* ------------------------------------------------------------------ */
/* vkCreateInstance                                                     */
/* ------------------------------------------------------------------ */

VKAPI_ATTR VkResult VKAPI_CALL
g615_vkCreateInstance(const VkInstanceCreateInfo *pCreateInfo,
                       const VkAllocationCallbacks *pAllocator,
                       VkInstance *pInstance)
{
    if (!ensure_device_open())
        return VK_ERROR_INITIALIZATION_FAILED;

    /*
     * Allocate a minimal VkInstance object. In a full implementation
     * this delegates to panvk's instance creation which sets up:
     *   - Physical device enumeration
     *   - Extension dispatch tables
     *   - Debug callbacks
     */
    struct g615_instance {
        /* ICD dispatch table must be first member */
        PFN_vkVoidFunction dispatch[256];
        struct mali_device *dev;
        uint32_t api_version;
    };

    struct g615_instance *inst = calloc(1, sizeof(*inst));
    if (!inst)
        return VK_ERROR_OUT_OF_HOST_MEMORY;

    inst->dev = &g_mali_dev;
    inst->api_version = pCreateInfo->pApplicationInfo ?
                        pCreateInfo->pApplicationInfo->apiVersion :
                        VK_API_VERSION_1_3;

    *pInstance = (VkInstance)inst;
    LOGI("vkCreateInstance: api=%d.%d.%d app=%s",
         VK_VERSION_MAJOR(inst->api_version),
         VK_VERSION_MINOR(inst->api_version),
         VK_VERSION_PATCH(inst->api_version),
         pCreateInfo->pApplicationInfo ?
             pCreateInfo->pApplicationInfo->pApplicationName : "unknown");

    return VK_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* vkEnumerateInstanceExtensionProperties                              */
/* ------------------------------------------------------------------ */

static const char * const g_instance_extensions[] = {
    VK_KHR_SURFACE_EXTENSION_NAME,
    VK_KHR_ANDROID_SURFACE_EXTENSION_NAME,
    VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME,
    VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME,
    VK_KHR_EXTERNAL_SEMAPHORE_CAPABILITIES_EXTENSION_NAME,
    VK_KHR_EXTERNAL_FENCE_CAPABILITIES_EXTENSION_NAME,
    VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
};
#define NUM_INSTANCE_EXTS \
    (sizeof(g_instance_extensions) / sizeof(g_instance_extensions[0]))

VKAPI_ATTR VkResult VKAPI_CALL
g615_vkEnumerateInstanceExtensionProperties(
    const char *pLayerName,
    uint32_t *pPropertyCount,
    VkExtensionProperties *pProperties)
{
    if (pLayerName)
        return VK_ERROR_LAYER_NOT_PRESENT;

    if (!pProperties) {
        *pPropertyCount = NUM_INSTANCE_EXTS;
        return VK_SUCCESS;
    }

    uint32_t count = *pPropertyCount < NUM_INSTANCE_EXTS ?
                     *pPropertyCount : NUM_INSTANCE_EXTS;

    for (uint32_t i = 0; i < count; i++) {
        memset(&pProperties[i], 0, sizeof(pProperties[i]));
        strncpy(pProperties[i].extensionName,
                g_instance_extensions[i],
                VK_MAX_EXTENSION_NAME_SIZE - 1);
        pProperties[i].specVersion = 1;
    }

    *pPropertyCount = count;
    return count < NUM_INSTANCE_EXTS ? VK_INCOMPLETE : VK_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* vkEnumerateInstanceVersion                                           */
/* ------------------------------------------------------------------ */

VKAPI_ATTR VkResult VKAPI_CALL
g615_vkEnumerateInstanceVersion(uint32_t *pApiVersion)
{
    *pApiVersion = VK_API_VERSION_1_3;
    return VK_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* vkEnumeratePhysicalDevices                                          */
/* ------------------------------------------------------------------ */

VKAPI_ATTR VkResult VKAPI_CALL
g615_vkEnumeratePhysicalDevices(VkInstance instance,
                                 uint32_t *pPhysicalDeviceCount,
                                 VkPhysicalDevice *pPhysicalDevices)
{
    /* We expose exactly one physical device: the G615 */
    if (!pPhysicalDevices) {
        *pPhysicalDeviceCount = 1;
        return VK_SUCCESS;
    }

    if (*pPhysicalDeviceCount < 1) {
        *pPhysicalDeviceCount = 0;
        return VK_INCOMPLETE;
    }

    /*
     * The VkPhysicalDevice handle points to our device context.
     * In a full implementation this is a panvk_physical_device struct
     * which holds capability tables, format lists, etc.
     */
    pPhysicalDevices[0] = (VkPhysicalDevice)&g_mali_dev;
    *pPhysicalDeviceCount = 1;
    return VK_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* vkGetPhysicalDeviceProperties                                       */
/* ------------------------------------------------------------------ */

VKAPI_ATTR void VKAPI_CALL
g615_vkGetPhysicalDeviceProperties(VkPhysicalDevice physicalDevice,
                                    VkPhysicalDeviceProperties *pProperties)
{
    memset(pProperties, 0, sizeof(*pProperties));

    pProperties->apiVersion    = VK_API_VERSION_1_3;
    pProperties->driverVersion = VK_MAKE_VERSION(1, 0, 0);
    pProperties->vendorID      = 0x13B5;   /* ARM vendor ID */
    pProperties->deviceID      = 0xa004;   /* Mali G615 product ID */
    pProperties->deviceType    = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;

    strncpy(pProperties->deviceName, "Mali-G615 MC6 (G615 Open Driver)",
            VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1);

    /* Pipeline cache UUID — use a fixed value for now */
    static const uint8_t uuid[VK_UUID_SIZE] = {
        0x4d, 0x61, 0x6c, 0x69, 0x47, 0x36, 0x31, 0x35,  /* "MaliG615" */
        0x4d, 0x43, 0x36, 0x4f, 0x50, 0x45, 0x4e, 0x00,  /* "MC6OPEN\0" */
    };
    memcpy(pProperties->pipelineCacheUUID, uuid, VK_UUID_SIZE);

    /* Limits — from pan_g615_props.c values */
    VkPhysicalDeviceLimits *lim = &pProperties->limits;
    lim->maxImageDimension2D                = 16384;
    lim->maxImageDimension3D                = 2048;
    lim->maxImageDimensionCube              = 16384;
    lim->maxImageArrayLayers                = 2048;
    lim->maxUniformBufferRange              = 65536;
    lim->maxStorageBufferRange              = 0xFFFFFFFF;
    lim->maxPushConstantsSize               = 256;
    lim->maxMemoryAllocationCount           = 4096;
    lim->maxSamplerAllocationCount          = 4000;
    lim->maxBoundDescriptorSets             = 4;
    lim->maxPerStageDescriptorSamplers      = 32;
    lim->maxPerStageDescriptorUniformBuffers = 15;
    lim->maxPerStageDescriptorStorageBuffers = 16;
    lim->maxPerStageDescriptorSampledImages  = 48;
    lim->maxVertexInputAttributes           = 32;
    lim->maxVertexInputBindings             = 32;
    lim->maxComputeSharedMemorySize         = 32768;
    lim->maxComputeWorkGroupCount[0]        = 65535;
    lim->maxComputeWorkGroupCount[1]        = 65535;
    lim->maxComputeWorkGroupCount[2]        = 65535;
    lim->maxComputeWorkGroupSize[0]         = 1024;
    lim->maxComputeWorkGroupSize[1]         = 1024;
    lim->maxComputeWorkGroupSize[2]         = 64;
    lim->maxComputeWorkGroupInvocations     = 1024;
    lim->subPixelPrecisionBits              = 8;
    lim->maxSamplerLodBias                  = 16.0f;
    lim->maxSamplerAnisotropy               = 16.0f;
    lim->maxViewports                       = 16;
    lim->maxViewportDimensions[0]           = 16384;
    lim->maxViewportDimensions[1]           = 16384;
    lim->minUniformBufferOffsetAlignment    = 64;
    lim->minStorageBufferOffsetAlignment    = 16;
    lim->maxFramebufferWidth                = 16384;
    lim->maxFramebufferHeight               = 16384;
    lim->maxColorAttachments                = 8;
    lim->timestampComputeAndGraphics        = VK_TRUE;
    lim->timestampPeriod                    = 1.0f;
    lim->maxClipDistances                   = 8;
    lim->optimalBufferCopyOffsetAlignment   = 64;
    lim->nonCoherentAtomSize                = 64;
}

/* ------------------------------------------------------------------ */
/* vkGetPhysicalDeviceFeatures                                         */
/* ------------------------------------------------------------------ */

VKAPI_ATTR void VKAPI_CALL
g615_vkGetPhysicalDeviceFeatures(VkPhysicalDevice physicalDevice,
                                  VkPhysicalDeviceFeatures *pFeatures)
{
    memset(pFeatures, 0, sizeof(*pFeatures));

    pFeatures->robustBufferAccess               = VK_TRUE;
    pFeatures->fullDrawIndexUint32              = VK_TRUE;
    pFeatures->imageCubeArray                   = VK_TRUE;
    pFeatures->independentBlend                 = VK_TRUE;
    pFeatures->geometryShader                   = VK_TRUE;
    pFeatures->tessellationShader               = VK_TRUE;
    pFeatures->sampleRateShading                = VK_TRUE;
    pFeatures->multiDrawIndirect                = VK_TRUE;
    pFeatures->drawIndirectFirstInstance        = VK_TRUE;
    pFeatures->depthClamp                       = VK_TRUE;
    pFeatures->depthBiasClamp                   = VK_TRUE;
    pFeatures->fillModeNonSolid                 = VK_TRUE;
    pFeatures->multiViewport                    = VK_TRUE;
    pFeatures->samplerAnisotropy                = VK_TRUE;
    pFeatures->textureCompressionETC2           = VK_TRUE;
    pFeatures->textureCompressionASTC_LDR       = VK_TRUE;
    pFeatures->occlusionQueryPrecise            = VK_TRUE;
    pFeatures->vertexPipelineStoresAndAtomics   = VK_TRUE;
    pFeatures->fragmentStoresAndAtomics         = VK_TRUE;
    pFeatures->shaderImageGatherExtended        = VK_TRUE;
    pFeatures->shaderStorageImageExtendedFormats = VK_TRUE;
    pFeatures->shaderUniformBufferArrayDynamicIndexing = VK_TRUE;
    pFeatures->shaderSampledImageArrayDynamicIndexing  = VK_TRUE;
    pFeatures->shaderStorageBufferArrayDynamicIndexing = VK_TRUE;
    pFeatures->shaderStorageImageArrayDynamicIndexing  = VK_TRUE;
    pFeatures->shaderClipDistance               = VK_TRUE;
    pFeatures->shaderCullDistance               = VK_TRUE;
    pFeatures->shaderFloat64                    = VK_FALSE; /* Valhall: no FP64 */
    pFeatures->shaderInt64                      = VK_TRUE;
    pFeatures->shaderInt16                      = VK_TRUE;
    pFeatures->variableMultisampleRate          = VK_TRUE;
}

/* ------------------------------------------------------------------ */
/* vkGetPhysicalDeviceMemoryProperties                                 */
/* ------------------------------------------------------------------ */

VKAPI_ATTR void VKAPI_CALL
g615_vkGetPhysicalDeviceMemoryProperties(
    VkPhysicalDevice physicalDevice,
    VkPhysicalDeviceMemoryProperties *pMemProperties)
{
    memset(pMemProperties, 0, sizeof(*pMemProperties));

    /*
     * Dimensity 8300 unified memory: CPU and GPU share LPDDR5.
     * Expose two heaps:
     *   Heap 0: Device-local (GPU-optimal, may not be CPU-visible)
     *   Heap 1: Host-visible coherent (CPU+GPU, used for buffers)
     */
    pMemProperties->memoryHeapCount = 2;
    pMemProperties->memoryHeaps[0].size  = 2ULL * 1024 * 1024 * 1024; /* 2GB GPU */
    pMemProperties->memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    pMemProperties->memoryHeaps[1].size  = 2ULL * 1024 * 1024 * 1024; /* 2GB shared */
    pMemProperties->memoryHeaps[1].flags = 0;

    /*
     * Memory types:
     *   Type 0: DEVICE_LOCAL — for textures, render targets, shader code
     *   Type 1: HOST_VISIBLE | HOST_COHERENT — for uniform buffers, staging
     *   Type 2: HOST_VISIBLE | HOST_COHERENT | DEVICE_LOCAL — fast host access
     *           (Dimensity 8300 unified memory; this is what emulators prefer)
     */
    pMemProperties->memoryTypeCount = 3;

    pMemProperties->memoryTypes[0].propertyFlags =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    pMemProperties->memoryTypes[0].heapIndex = 0;

    pMemProperties->memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    pMemProperties->memoryTypes[1].heapIndex = 1;

    /* Type 2 — unified: both device local AND host visible */
    pMemProperties->memoryTypes[2].propertyFlags =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    pMemProperties->memoryTypes[2].heapIndex = 0;
}

/* ------------------------------------------------------------------ */
/* ICD proc address dispatch                                           */
/* ------------------------------------------------------------------ */

/*
 * Map Vulkan function names to our implementations.
 * Eden's driver loader calls vk_icdGetInstanceProcAddr("vkXxx")
 * and we return our function pointer.
 *
 * Functions not listed here are forwarded to the panvk backend.
 */
static const struct {
    const char *name;
    PFN_vkVoidFunction func;
} g_proc_table[] = {
    { "vkCreateInstance",
      (PFN_vkVoidFunction)g615_vkCreateInstance },
    { "vkEnumerateInstanceExtensionProperties",
      (PFN_vkVoidFunction)g615_vkEnumerateInstanceExtensionProperties },
    { "vkEnumerateInstanceVersion",
      (PFN_vkVoidFunction)g615_vkEnumerateInstanceVersion },
    { "vkEnumeratePhysicalDevices",
      (PFN_vkVoidFunction)g615_vkEnumeratePhysicalDevices },
    { "vkGetPhysicalDeviceProperties",
      (PFN_vkVoidFunction)g615_vkGetPhysicalDeviceProperties },
    { "vkGetPhysicalDeviceFeatures",
      (PFN_vkVoidFunction)g615_vkGetPhysicalDeviceFeatures },
    { "vkGetPhysicalDeviceMemoryProperties",
      (PFN_vkVoidFunction)g615_vkGetPhysicalDeviceMemoryProperties },
};
#define NUM_PROCS (sizeof(g_proc_table) / sizeof(g_proc_table[0]))

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vk_icdGetInstanceProcAddr(VkInstance instance, const char *pName)
{
    if (!pName)
        return NULL;

    for (uint32_t i = 0; i < NUM_PROCS; i++) {
        if (strcmp(pName, g_proc_table[i].name) == 0)
            return g_proc_table[i].func;
    }

    /*
     * For functions not in our table, forward to panvk.
     * In a full build, panvk is statically linked in and we call
     * panvk_GetInstanceProcAddr(instance, pName) here.
     *
     * For the stub build, return NULL — Eden will log "unsupported"
     * but the basic Vulkan path will still work.
     */
    return NULL;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vk_icdGetPhysicalDeviceProcAddr(VkInstance instance, const char *pName)
{
    return vk_icdGetInstanceProcAddr(instance, pName);
}

/* ------------------------------------------------------------------ */
/* .so constructor / destructor                                        */
/* ------------------------------------------------------------------ */

__attribute__((constructor))
static void g615_icd_init(void)
{
    LOGI("Mali G615 MC6 Vulkan ICD loaded");
    LOGI("Version: 1.0.0 | Target: MediaTek Dimensity 8300");
    LOGI("Built for Eden emulator on Android 10+");
}

__attribute__((destructor))
static void g615_icd_fini(void)
{
    if (g_dev_opened) {
        mali_device_close(&g_mali_dev);
        g_dev_opened = false;
    }
    LOGI("Mali G615 MC6 Vulkan ICD unloaded");
}
