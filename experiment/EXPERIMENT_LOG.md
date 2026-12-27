# panvk-on-kbase Experiment Log

Goal: determine empirically how far Mesa's real panvk Vulkan driver can get
on an Android kbase kernel (RG477V, Dimensity 8300, Mali G615 MC6, product 0xa004).

## Stages
1. [DONE 2026-12-27] Cross-compile real Mesa panvk (Mesa 25.1, Valhall CSF support) for Android arm64
2. [ ] Confirm Vulkan loader discovers the ICD on device (Eden driver picker / vulkaninfo)
3. [ ] Trace panvk init; identify first panthor-specific kernel dependency
4. [ ] Implement minimum kbase shim to pass that point (insertion point: src/panfrost/lib/kmod/ pan_kmod vtable)
5. [ ] Repeat until hard architectural blocker
6. [ ] Document every panthor assumption encountered

## Known panthor dependencies to watch for (predicted blockers)
- DRM device node /dev/dri/renderD* (kbase exposes /dev/mali0, not a DRM node)
- DRM_IOCTL_PANTHOR_DEV_QUERY (GPU props; kbase equivalent: KBASE_IOCTL_GET_GPUPROPS)
- DRM_IOCTL_PANTHOR_VM_CREATE / VM_BIND (explicit VA management; kbase: KBASE_IOCTL_MEM_ALLOC with same_va)
- DRM syncobjs (kbase: fences via KBASE_IOCTL_FENCE or base_jd_atom deps; CSF: KCPU queues)
- DRM_IOCTL_PANTHOR_GROUP_CREATE / QUEUE_SUBMIT (kbase CSF: CS_QUEUE_GROUP_CREATE / CS_QUEUE_KICK)

## Findings
(append findings per run here)

### Run history
- Stage 1 attempt 1: Mesa 25.1.0 + libdrm 2.4.124, NDK r26d. Result: FAILED at configure.
- Stage 1 attempt 2 (2026-12-27, reproduced off-CI on x86_64 Ubuntu 24.04): SUCCESS.
  libvulkan_panfrost.so, aarch64, 887 build steps, 10.6 MB stripped.

### Stage 1 findings (what the build needed)
1. `meson.build:833: Dependency "libclc" not found`. panvk needs precompiled CL
   shaders, so a cross build must be given host tools: build Mesa natively first
   (`-Dmesa-clc=enabled -Dprecomp-compiler=enabled -Dgallium-drivers=panfrost`,
   LLVM 18 + libclc + SPIRV-LLVM-Translator + spirv-tools + libdrm-dev), take
   `mesa_clc`, `vtn_bindgen2`, `panfrost_compile`, put them on PATH, then cross
   configure with `-Dmesa-clc=system -Dprecomp-compiler=system`.
2. `u_sync_provider.c: 'xf86drm.h' file not found`. `sys_root` in the cross file
   makes meson set PKG_CONFIG_SYSROOT_DIR, which prefixes libdrm's include path
   with the NDK sysroot. Fix: drop `sys_root` (the NDK clang wrapper already knows it).
3. libdrm built static so the driver has no libdrm.so dependency.
4. `cpp_link_args = ['-static-libstdc++']` removes the libc++_shared.so dependency.

### Resulting binary
- Exports: vk_icdGetInstanceProcAddr, vk_icdGetPhysicalDeviceProcAddr,
  vk_icdNegotiateLoaderICDInterfaceVersion, HMI (Android hwvulkan HAL symbol).
- NEEDED: libcutils.so liblog.so libnativewindow.so libsync.so libm.so libz.so libdl.so libc.so.
  libcutils.so and libsync.so are NOT public NDK libraries. Whether Eden's
  driver loader (libadrenotools namespace) can resolve them is the Stage 2 question.

### Stage 3, predicted from source (not yet observed on device)
First panthor dependency is device discovery, before any ioctl:
- `vk_instance` enumerates with libdrm `drmGetDevices2()` (scans /dev/dri).
- `panvk_physical_device_try_create()` (src/panfrost/vulkan/panvk_instance.c:90)
  rejects anything without a DRM render node on the platform bus, then
  `panvk_physical_device_init()` opens `nodes[DRM_NODE_RENDER]` and hands the fd to
  `pan_kmod_dev_create()`, which picks a backend by DRM driver name (panfrost/panthor).
- kbase exposes /dev/mali0, which is not a DRM node. Expected result on the RG477V:
  vkEnumeratePhysicalDevices returns 0 devices (VK_SUCCESS, count 0), or the
  .so fails to dlopen on libcutils/libsync. Either is a finding.

### Size of the Stage 4 shim (measured from the 25.1.0 tree)
- pan_kmod vtable to reimplement for kbase (src/panfrost/lib/kmod/panthor_kmod.c:1193):
  dev_create, dev_destroy, dev_query_props, dev_query_user_va_range, bo_alloc,
  bo_free, bo_import, bo_export, bo_get_mmap_offset, bo_wait, vm_create,
  vm_destroy, vm_bind, vm_query_state, query_timestamp.
- That is not the whole surface: src/panfrost/vulkan/csf/panvk_vX_queue.c makes
  16 direct DRM_IOCTL_PANTHOR_* / drmSyncobj* calls (group create, tiler heap,
  queue submit, syncobj wait) that bypass pan_kmod and must also be rerouted.
- The earlier android/pan_kmod_mali_kbase.c in this repo was written against a
  guessed pan_kmod API and does not match this vtable; treat it as notes only.
