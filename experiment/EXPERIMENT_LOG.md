# panvk-on-kbase Experiment Log

Goal: determine empirically how far Mesa's real panvk Vulkan driver can get
on an Android kbase kernel (RG477V, Dimensity 8300, Mali G615 MC6, product 0xa004).

## Stages
1. [IN PROGRESS] Cross-compile real Mesa panvk (Mesa 25.1, Valhall CSF support) for Android arm64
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
- Stage 1 attempt 1: Mesa 25.1.0 + libdrm 2.4.124, NDK r26d, API 29. Result: pending.
