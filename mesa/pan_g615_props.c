/*
 * Mali G615 MC6 — Mesa/Panfrost userspace GPU properties
 *
 * File: src/panfrost/lib/pan_g615_props.c
 *
 * Panfrost uses a unified property query path (pan_props.c / pan_query.c).
 * This file registers G615-specific caps so that the OpenGL and Vulkan
 * frontends expose the right features to emulators.
 *
 * Integrate by:
 *   1. Including this file in src/panfrost/lib/meson.build
 *   2. Calling pan_g615_register_props() from pan_props_init() when
 *      GPU_ID matches MALI_G615_PRODUCT_ID
 */

#include "pan_props.h"
#include "pan_device.h"
#include "pan_format.h"
#include "pan_texture.h"
#include "pan_g615_props.h"

/* ------------------------------------------------------------------ */
/* GPU feature query                                                    */
/* ------------------------------------------------------------------ */

/*
 * Features reported to the Gallium / Vulkan layer.
 * These determine which OpenGL extensions and Vulkan device features
 * are advertised to emulators (Ryujinx, RPCS3, Vita3K).
 */
static const struct pan_gpu_props g615_gpu_props = {
    /* Core identity */
    .product_id         = 0xa004,           /* Mali G615 */
    .major_rev          = 0,
    .minor_rev          = 0,
    .gpu_freq_khz_max   = 760000,           /* 760 MHz peak (D8300) */

    /* Shader cores */
    .num_core_groups    = 1,
    .num_cores          = 6,                /* MC6 */
    .num_exec_engines   = 2,                /* per core */

    /* Texture units */
    .num_tex_filt_cols_log2 = 2,
    .num_tex_filt_rows_log2 = 2,

    /* Tiler */
    .tiler_features     = 0x809,            /* hierarchy bits + full */

    /* Memory */
    .l2_log2_line_size  = 6,                /* 64-byte cache lines */
    .l2_log2_cache_size = 20,               /* 1MB L2 per slice */
    .l2_slices          = 4,

    /* Threading */
    .thread_max_threads         = 256,
    .thread_max_workgroup_size  = 512,
    .thread_max_barrier_size    = 512,
    .thread_features            = 0x0E,

    /* Shader features */
    .shader_present     = 0x3F,             /* 6 cores, bits 0-5 */
    .tiler_present      = 0x1,
    .l2_present         = 0xF,              /* 4 L2 slices */
};

/* ------------------------------------------------------------------ */
/* OpenGL capability table                                             */
/* ------------------------------------------------------------------ */

void pan_g615_query_gl_caps(struct pan_device *dev,
                             struct pan_gl_caps *caps)
{
    /* Base Valhall Gen2 OpenGL ES 3.2 support */
    caps->es_version_major  = 3;
    caps->es_version_minor  = 2;

    /* OpenGL 4.6 (via Zink / ANGLE) */
    caps->gl_version_major  = 4;
    caps->gl_version_minor  = 6;

    /* Texture limits */
    caps->max_texture_2d_size       = 16384;
    caps->max_texture_3d_size       = 2048;
    caps->max_texture_cube_size     = 16384;
    caps->max_texture_array_layers  = 2048;
    caps->max_combined_texture_units = 96;

    /* GLSL */
    caps->glsl_version              = 460;
    caps->max_vertex_attribs        = 32;
    caps->max_varying_components    = 128;

    /* Compute */
    caps->max_compute_shared_size   = 32768;    /* 32KB */
    caps->max_compute_threads_x     = 1024;
    caps->max_compute_threads_y     = 1024;
    caps->max_compute_threads_z     = 64;
    caps->max_compute_work_groups_x = 65535;
    caps->max_compute_work_groups_y = 65535;
    caps->max_compute_work_groups_z = 65535;

    /* Geometry/Tessellation */
    caps->has_geometry_shader       = true;
    caps->has_tessellation          = true;
    caps->max_tess_gen_level        = 64;

    /* Transform feedback */
    caps->has_transform_feedback    = true;
    caps->max_xfb_streams           = 4;
    caps->max_xfb_buffers           = 4;

    /* AFBC (Arm Frame Buffer Compression) */
    caps->has_afbc                  = true;
    caps->has_afbc_yuv              = true;
    caps->has_afbc_tiled            = true;

    /* FP16 — critical for Switch shader translation */
    caps->has_fp16                  = true;
    caps->has_int8                  = true;
    caps->has_int64                 = true;

    /* Conservative rasterization (PS3 RSX compatibility) */
    caps->has_conservative_raster   = false; /* G615 doesn't support */

    /* Sample rate shading (used by RPCS3) */
    caps->has_sample_shading        = true;
    caps->min_sample_shading        = 0.0f;

    /* Blend modes */
    caps->has_advanced_blend        = true;     /* KHR_blend_equation_advanced */
    caps->has_independent_blend     = true;

    /* Anisotropic filtering */
    caps->max_anisotropy            = 16.0f;

    /* Draw indirect (used by Ryujinx) */
    caps->has_draw_indirect         = true;
    caps->has_multi_draw_indirect   = true;

    /* Shader image load/store */
    caps->has_image_load_store      = true;
    caps->max_image_units           = 32;

    /* Sparse (for large address space emulation) */
    caps->has_sparse_texture        = false;  /* Valhall Gen2 limitation */
}

/* ------------------------------------------------------------------ */
/* Vulkan capability table                                             */
/* ------------------------------------------------------------------ */

/*
 * Vulkan features are what emulators primarily use on modern Android.
 * Ryujinx targets Vulkan 1.3; RPCS3 uses 1.0+ with specific extensions.
 */
void pan_g615_query_vk_caps(struct pan_device *dev,
                              struct pan_vk_caps *caps)
{
    /* Vulkan version */
    caps->vk_api_version    = VK_MAKE_VERSION(1, 3, 0);

    /* --- Core Vulkan 1.0 features --- */
    caps->features.robustBufferAccess           = true;
    caps->features.fullDrawIndexUint32          = true;
    caps->features.imageCubeArray               = true;
    caps->features.independentBlend             = true;
    caps->features.geometryShader               = true;
    caps->features.tessellationShader           = true;
    caps->features.sampleRateShading            = true;
    caps->features.dualSrcBlend                 = false;  /* G615 limit */
    caps->features.logicOp                      = false;  /* G615 limit */
    caps->features.multiDrawIndirect            = true;
    caps->features.drawIndirectFirstInstance    = true;
    caps->features.depthClamp                   = true;
    caps->features.depthBiasClamp               = true;
    caps->features.fillModeNonSolid             = true;
    caps->features.depthBounds                  = false;
    caps->features.wideLines                    = false;
    caps->features.largePoints                  = false;
    caps->features.alphaToOne                   = false;
    caps->features.multiViewport                = true;
    caps->features.samplerAnisotropy            = true;
    caps->features.textureCompressionETC2       = true;
    caps->features.textureCompressionASTC_LDR   = true;
    caps->features.textureCompressionBC         = false;  /* desktop only */
    caps->features.occlusionQueryPrecise        = true;
    caps->features.pipelineStatisticsQuery      = false;
    caps->features.vertexPipelineStoresAndAtomics   = true;
    caps->features.fragmentStoresAndAtomics     = true;
    caps->features.shaderTessellationAndGeometryPointSize = true;
    caps->features.shaderImageGatherExtended    = true;
    caps->features.shaderStorageImageExtendedFormats = true;
    caps->features.shaderStorageImageMultisample = false;
    caps->features.shaderUniformBufferArrayDynamicIndexing = true;
    caps->features.shaderSampledImageArrayDynamicIndexing  = true;
    caps->features.shaderStorageBufferArrayDynamicIndexing = true;
    caps->features.shaderStorageImageArrayDynamicIndexing  = true;
    caps->features.shaderClipDistance          = true;
    caps->features.shaderCullDistance          = true;
    caps->features.shaderFloat64               = false;  /* Valhall: no FP64 */
    caps->features.shaderInt64                 = true;
    caps->features.shaderInt16                 = true;
    caps->features.variableMultisampleRate     = true;

    /* --- Vulkan 1.1 features --- */
    caps->vk11.storageBuffer16BitAccess        = true;
    caps->vk11.uniformAndStorageBuffer16BitAccess = true;
    caps->vk11.storagePushConstant16           = true;
    caps->vk11.multiview                       = true;
    caps->vk11.multiviewGeometryShader         = true;
    caps->vk11.variablePointersStorageBuffer   = true;
    caps->vk11.variablePointers                = true;
    caps->vk11.samplerYcbcrConversion          = true;  /* for media */
    caps->vk11.shaderDrawParameters            = true;

    /* --- Vulkan 1.2 features --- */
    caps->vk12.samplerMirrorClampToEdge        = true;
    caps->vk12.drawIndirectCount               = true;
    caps->vk12.storageBuffer8BitAccess         = true;
    caps->vk12.uniformAndStorageBuffer8BitAccess = true;
    caps->vk12.shaderBufferInt64Atomics        = true;
    caps->vk12.shaderFloat16                   = true;  /* FP16 on G615 */
    caps->vk12.shaderInt8                      = true;
    caps->vk12.descriptorIndexing              = true;
    caps->vk12.shaderInputAttachmentArrayDynamicIndexing = true;
    caps->vk12.uniformTexelBufferArrayDynamicIndexing    = true;
    caps->vk12.storageTexelBufferArrayDynamicIndexing    = true;
    caps->vk12.uniformBufferArrayNonUniformIndexing      = true;
    caps->vk12.sampledImageArrayNonUniformIndexing       = true;
    caps->vk12.storageBufferArrayNonUniformIndexing      = true;
    caps->vk12.storageImageArrayNonUniformIndexing       = true;
    caps->vk12.runtimeDescriptorArray          = true;
    caps->vk12.scalarBlockLayout               = true;
    caps->vk12.imagelessFramebuffer            = true;
    caps->vk12.uniformBufferStandardLayout     = true;
    caps->vk12.separateDepthStencilLayouts     = true;
    caps->vk12.hostQueryReset                  = true;
    caps->vk12.timelineSemaphore               = true;
    caps->vk12.bufferDeviceAddress             = true;  /* needed by Ryujinx */
    caps->vk12.vulkanMemoryModel               = true;
    caps->vk12.subgroupBroadcastDynamicId      = true;

    /* --- Vulkan 1.3 features --- */
    caps->vk13.robustImageAccess               = true;
    caps->vk13.inlineUniformBlock              = true;
    caps->vk13.maintenance4                    = true;
    caps->vk13.dynamicRendering                = true;   /* critical for Ryujinx */
    caps->vk13.synchronization2                = true;   /* critical for RPCS3 */
    caps->vk13.computeFullSubgroups            = true;
    caps->vk13.pipelineCreationCacheControl    = true;
    caps->vk13.privateData                     = true;
    caps->vk13.shaderDemoteToHelperInvocation  = true;
    caps->vk13.shaderTerminateInvocation       = true;
    caps->vk13.subgroupSizeControl             = true;

    /* --- Device limits (VkPhysicalDeviceLimits) --- */
    caps->limits.maxImageDimension2D            = 16384;
    caps->limits.maxImageDimension3D            = 2048;
    caps->limits.maxImageDimensionCube          = 16384;
    caps->limits.maxImageArrayLayers            = 2048;
    caps->limits.maxUniformBufferRange          = 65536;
    caps->limits.maxStorageBufferRange          = 0xFFFFFFFF;
    caps->limits.maxPushConstantsSize           = 256;      /* bytes */
    caps->limits.maxMemoryAllocationCount       = 4096;
    caps->limits.maxSamplerAllocationCount      = 4000;
    caps->limits.maxBoundDescriptorSets         = 4;
    caps->limits.maxPerStageDescriptorSamplers  = 32;
    caps->limits.maxPerStageDescriptorUniformBuffers = 15;
    caps->limits.maxPerStageDescriptorStorageBuffers = 16;
    caps->limits.maxPerStageDescriptorSampledImages  = 48;
    caps->limits.maxPerStageDescriptorStorageImages  = 4;
    caps->limits.maxVertexInputAttributes       = 32;
    caps->limits.maxVertexInputBindings         = 32;
    caps->limits.maxVertexInputAttributeOffset  = 2047;
    caps->limits.maxVertexInputBindingStride    = 2048;
    caps->limits.maxVertexOutputComponents      = 128;
    caps->limits.maxTessellationGenerationLevel = 64;
    caps->limits.maxFragmentInputComponents     = 128;
    caps->limits.maxFragmentOutputAttachments   = 8;
    caps->limits.maxComputeSharedMemorySize     = 32768;
    caps->limits.maxComputeWorkGroupCount[0]    = 65535;
    caps->limits.maxComputeWorkGroupCount[1]    = 65535;
    caps->limits.maxComputeWorkGroupCount[2]    = 65535;
    caps->limits.maxComputeWorkGroupSize[0]     = 1024;
    caps->limits.maxComputeWorkGroupSize[1]     = 1024;
    caps->limits.maxComputeWorkGroupSize[2]     = 64;
    caps->limits.maxComputeWorkGroupInvocations = 1024;
    caps->limits.subPixelPrecisionBits          = 8;
    caps->limits.mipmapPrecisionBits            = 8;
    caps->limits.maxSamplerLodBias              = 16.0f;
    caps->limits.maxSamplerAnisotropy           = 16.0f;
    caps->limits.maxViewports                   = 16;
    caps->limits.maxViewportDimensions[0]       = 16384;
    caps->limits.maxViewportDimensions[1]       = 16384;
    caps->limits.minMemoryMapAlignment          = 4096;
    caps->limits.minUniformBufferOffsetAlignment = 64;
    caps->limits.minStorageBufferOffsetAlignment = 16;
    caps->limits.maxFramebufferWidth            = 16384;
    caps->limits.maxFramebufferHeight           = 16384;
    caps->limits.maxFramebufferLayers           = 256;
    caps->limits.maxColorAttachments            = 8;
    caps->limits.maxSampleMaskWords             = 1;
    caps->limits.timestampComputeAndGraphics    = true;
    caps->limits.timestampPeriod                = 1.0f;    /* ns per tick */
    caps->limits.maxClipDistances              = 8;
    caps->limits.maxCullDistances              = 8;
    caps->limits.discreteQueuePriorities       = 2;
    caps->limits.optimalBufferCopyOffsetAlignment   = 64;
    caps->limits.optimalBufferCopyRowPitchAlignment = 64;
    caps->limits.nonCoherentAtomSize           = 64;
}

/* ------------------------------------------------------------------ */
/* Format support table                                                */
/* ------------------------------------------------------------------ */

/*
 * Formats that G615 can sample/render/store.
 * Critical ones for emulators are marked with the emulator that needs them.
 */
static const struct pan_format_support g615_format_table[] = {
    /* Common render targets */
    { PIPE_FORMAT_R8G8B8A8_UNORM,       PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_B8G8R8A8_UNORM,       PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R8G8B8A8_SRGB,        PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_B8G8R8A8_SRGB,        PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R5G6B5_UNORM,         PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R4G4B4A4_UNORM,       PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R5G5B5A1_UNORM,       PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R10G10B10A2_UNORM,    PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R11G11B10_FLOAT,      PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R16G16B16A16_FLOAT,   PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },
    { PIPE_FORMAT_R32G32B32A32_FLOAT,   PAN_FMT_SAMPLE | PAN_FMT_RENDER | PAN_FMT_STORE },

    /* Depth/stencil — critical for all emulators */
    { PIPE_FORMAT_Z16_UNORM,            PAN_FMT_DEPTH },
    { PIPE_FORMAT_Z24X8_UNORM,          PAN_FMT_DEPTH },
    { PIPE_FORMAT_Z24_UNORM_S8_UINT,    PAN_FMT_DEPTH | PAN_FMT_STENCIL },
    { PIPE_FORMAT_Z32_FLOAT,            PAN_FMT_DEPTH },
    { PIPE_FORMAT_Z32_FLOAT_S8X24_UINT, PAN_FMT_DEPTH | PAN_FMT_STENCIL },

    /* Compressed — Switch (ETC2, ASTC), PS3 (DXT), Vita (PVRTC via sw) */
    { PIPE_FORMAT_ETC2_RGB8,            PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ETC2_RGBA8,           PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ETC2_RGB8A1,          PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ETC1_RGB8,            PAN_FMT_SAMPLE },
    { PIPE_FORMAT_RGTC1_UNORM,          PAN_FMT_SAMPLE },  /* BC4 */
    { PIPE_FORMAT_RGTC2_UNORM,          PAN_FMT_SAMPLE },  /* BC5 */
    { PIPE_FORMAT_ASTC_4x4,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_5x4,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_5x5,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_6x5,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_6x6,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_8x5,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_8x6,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_8x8,             PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_10x5,            PAN_FMT_SAMPLE },
    { PIPE_FORMAT_ASTC_10x10,           PAN_FMT_SAMPLE },

    /* YUV — for video decode (PS3/Vita media playback) */
    { PIPE_FORMAT_IYUV,                 PAN_FMT_SAMPLE },
    { PIPE_FORMAT_NV12,                 PAN_FMT_SAMPLE },
    { PIPE_FORMAT_NV21,                 PAN_FMT_SAMPLE },
    { PIPE_FORMAT_YUYV,                 PAN_FMT_SAMPLE },

    /* Integer formats (compute shaders) */
    { PIPE_FORMAT_R8_UINT,              PAN_FMT_SAMPLE | PAN_FMT_STORE },
    { PIPE_FORMAT_R8_SINT,              PAN_FMT_SAMPLE | PAN_FMT_STORE },
    { PIPE_FORMAT_R16_UINT,             PAN_FMT_SAMPLE | PAN_FMT_STORE },
    { PIPE_FORMAT_R32_UINT,             PAN_FMT_SAMPLE | PAN_FMT_STORE },
    { PIPE_FORMAT_R32G32_UINT,          PAN_FMT_SAMPLE | PAN_FMT_STORE },
    { PIPE_FORMAT_R32G32B32A32_UINT,    PAN_FMT_SAMPLE | PAN_FMT_STORE },
};

/* ------------------------------------------------------------------ */
/* Registration entry point                                            */
/* ------------------------------------------------------------------ */

/**
 * pan_g615_register_props - Register G615 properties with Panfrost core
 * @dev: Panfrost device
 *
 * Called from pan_props_init() when GPU product ID matches G615.
 */
void pan_g615_register_props(struct pan_device *dev)
{
    dev->gpu_props    = &g615_gpu_props;
    dev->format_table = g615_format_table;
    dev->format_count = ARRAY_SIZE(g615_format_table);

    /* Register capability query callbacks */
    dev->query_gl_caps = pan_g615_query_gl_caps;
    dev->query_vk_caps = pan_g615_query_vk_caps;

    dev->arch = MALI_ARCH_VALHALL;
    dev->csf  = true;   /* CSF = Command Stream Frontend (not Job Manager) */

    /* Subgroup size: Valhall uses warp size of 16 */
    dev->subgroup_size = 16;

    /* Enable AFBC by default for render targets */
    dev->afbc_enabled = true;
}
