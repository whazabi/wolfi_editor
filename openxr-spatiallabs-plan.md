# wolfi_editor on Acer SpatialLabs (PSV27-2) through OpenXR + DisplayXR

## Context
We want the editor's 3D viewport to show glasses-free stereo on the Acer SpatialLabs PSV27-2, on both Windows and Linux.

The research changes the original idea of writing our own OpenXR runtime:
- **The display is Leia/Dimenco "Simulated Reality" (SR) hardware.** Leia's software does the weaving (interlacing the left and right eye images for the lens), runs eye tracking on the host, and holds the per-panel calibration. Only Leia's service can switch the 3D lens on, and it needs an authenticated serial handshake with the panel. A runtime we write ourselves would still hit these blockers, so we won't write one.
- **Acer's own OpenXR runtime only supports D3D11/D3D12 on Windows.** It has no Vulkan support, which rules it out for us.
- **DisplayXR (github.com/DisplayXR/displayxr-runtime) is the runtime to target.**
  - It is open source (BSL-1.0), forked from Monado, and built for 3D displays.
  - It has a Vulkan compositor on Windows and Linux, plus a `sim_display` plug-in for working without hardware.
  - It has a Leia SR plug-in, which ships on Windows and is in progress on Linux.
  - Its "handle" app class plus `XR_DXR_local_3d_zone` matches our case: the app keeps its own window, the 3D viewport rect is woven, and the 2D UI is submitted as a `Local2D` layer at full resolution.
- **Real 3D on Linux depends on Leia.** It needs Leia's non-public `leiasr-runtime` package and the DisplayXR Leia plug-in's Linux build. Until then, Linux development runs on `sim_display`, which shows the same code path without the lens.

The goal is to make wolfi_editor a generic OpenXR client that works with DisplayXR, and works with any OpenXR runtime where possible.

## Current architecture: blockers found
- **Device ownership.** The editor's Vulkan instance and device come from OpenUSD `HgiVulkan`, with no hooks (`src/render/VulkanDevice.cpp:647` `_CreateHgi`, `:660` `_AdoptHgiDevice`; `OpenUSD/pxr/imaging/hgiVulkan/instance.cpp:91`, `device.cpp:79`). DisplayXR requires `XR_KHR_vulkan_enable2`, where the runtime creates the instance and device itself.
- **Presentation.** The editor owns the window's `VkSwapchain` (`VulkanDevice.cpp:722`). In handle class the runtime presents into our window, so in XR mode our swapchain has to go away.
- **Symmetric frustum everywhere.**
  - hdwolfi's projection: `whazabi_renderer/src/hydra/Renderer.cpp:62-81`. It ignores aperture offsets, and `HdWolfiCameraData` in `Session.h:133` has no fields for them.
  - The composite ray frame: `BuildCameraRayFrame` at `VulkanDevice.cpp:566` and `src/render/shaders/viewport_composite.slang`.
- **One view per frame.** The engine's targets and TAA history are cached for a single view (`engine/Renderer.cpp` `Targets()` around :1732, TAA around :2289-2305 and :2751). Rendering two eyes alternately would rebuild targets and reset TAA every frame.
- **Frame loop.** `Workspace::Render` and `VulkanDevice::EndFrame` (`:254`, fence wait at `:300`) have to fit into `xrWaitFrame` / `xrBeginFrame` / `xrEndFrame`.
- **Windows image sharing.** Sharing images between hdwolfi and the editor without a copy only works with Linux fd handles (`whazabi_renderer/src/hydra/VulkanHost.cpp:14`). Windows falls back to a CPU copy (`EngineAdapter.cpp:176`).

## Plan

### Branching
- All work happens on a new `OpenXR` branch, created from `main` in wolfi_editor (`git switch -c OpenXR main`). Nothing is committed to `main`.
- The same applies to the sibling repo `../whazabi_renderer` (hdwolfi): branch `OpenXR` from its `main`.
- The OpenUSD patch from Phase 2 lives in a vcpkg overlay port on the wolfi_editor `OpenXR` branch.
- The untracked plan files currently in the working tree (`hdwolfi-resource-sync-optimization-plan.md`, `usd-performance-problems.md`) are left untracked and untouched.

### Phase 0: Runtime bring-up (no code)
- **Linux:** install the `displayxr-runtime` .deb and run `cube_zones_vk_linux` on `sim_display`, in an X11 session.
- **Windows:** install DisplayXR, then the Leia SR plug-in, and run `cube_zones_vk_win` on the PSV27-2. This confirms the full stack works with this panel before we write any code.
- Ask Leia for `leiasr-runtime` (Linux) access in parallel.

### Phase 1: Make hdwolfi stereo-capable (whazabi_renderer)
1. **Full projection from the camera.** Use the camera's full projection instead of rebuilding a symmetric one: add `horizontalApertureOffset` / `verticalApertureOffset` to `HdWolfiCameraData` and honour them in `_Projection()`. Better still, pass the free camera's projection matrix straight through, since `SetFreeCameraMatrices` already supplies it.
2. **Per-view caches.** Key render targets and TAA history by a per-view id (camera id + view index) instead of a single slot, so the two eyes don't evict each other. Expose the view index through the render settings or the camera.
3. **Windows image sharing.** Add `VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT` and win32 semaphores in `VulkanHost` and `HgiVulkanBridge`, so Windows no longer goes through the CPU copy. HgiVulkan already enables the win32 external memory and semaphore extensions.
4. **Later, optional.** Real multiview rendering. The core layer already supports it (`core/DynamicRendering.cpp` `viewMask`), but the engine doesn't use it.

### Phase 2: Let OpenXR create the Vulkan instance and device (OpenUSD overlay port)
- Add an optional hook to `HgiVulkan`: create callbacks for the instance and device, or adopt an instance and device created outside. Ship it as a vcpkg overlay port patch for `usd`, the same way whazabi_renderer already overlays MaterialX.
- In `VulkanDevice::_CreateHgi`, when XR is active, create the OpenXR instance and system first. Then let HgiVulkan create its instance and device through `xrCreateVulkanInstanceKHR` / `xrCreateVulkanDeviceKHR`, on the physical device from `xrGetVulkanGraphicsDevice2KHR`.
- hdwolfi runs on its own Vulkan device. It must pick the same physical device, so it gets that device's UUID from the editor; external memory already handles the rest.
- **Fallback if the patch is rejected:** give the XR session its own Vulkan device and share images across devices (the same sharing mechanism as hdwolfi). This costs extra copies.

### Phase 3: XR module in the editor (`src/render/xr/`)
- **`XrRuntime`**
  - Loads the OpenXR loader (`openxr-loader` from vcpkg).
  - Creates the instance with `XR_KHR_vulkan_enable2`, `XR_DXR_xlib_window_binding` or `XR_DXR_win32_window_binding`, `XR_DXR_display_info`, `XR_DXR_view_rig` and `XR_DXR_local_3d_zone`. Headers come from DisplayXR's `src/external/openxr_includes`; we vendor them or fetch them with CMake.
  - Creates the session bound to the GLFW native window; `EditorApplication.cpp:124-146` already pulls the native handles.
  - Handles session state events.
- **Two XR swapchains**
  - A projection swapchain sized from `display_info`'s recommended scale; each eye is a sub-rect or array layer.
  - A full-window `Local2D` swapchain for the editor UI.
- **Frame loop:** `xrWaitFrame` paces `Workspace::Render`; then `xrBeginFrame`, record, `xrEndFrame` with layers [projection, Local2D]. The fence-per-frame logic in `EndFrame` moves into the presenter.
- **3D-ness mask:** an explicit rect-list mask (`XR_DXR_local_3d_zone` tier 2) set to the 3D viewport panel's rect. It is updated when panels resize or move, and the rest of the window is 2D.

### Phase 4: Presenter abstraction in `VulkanDevice` / `Workspace`
- Split presentation into two implementations:
  - `SwapchainPresenter`, which is today's code, moved as-is.
  - `XrPresenter`: acquires the Local2D image and renders the UI pass into it instead of the window swapchain. Pipelines need to match its format and render pass, or switch to dynamic rendering.
- Under `XrPresenter` the window's `VkSwapchain` is destroyed and the runtime presents.
- Switch modes at runtime with a menu toggle or `--xr`. If no runtime or display is found, fall back to the swapchain cleanly.

### Phase 5: Stereo in the viewport
- Choose one `ui::Viewport` as the XR viewport. Each frame:
  1. Chain `XrDisplayRigDXR` on `xrLocateViews` so the runtime computes the window-relative off-axis (Kooima) projection.
  2. Map the editor's orbit camera to the rig: virtual screen = focus plane, and an m2v scale from the physical panel size in `display_info`.
  3. For each eye, `SetCameraState(eyeView, eyeAsymmetricProj)` → `Render` (per-view caches from Phase 1).
  4. Run the composite pass (grid and gizmo) per eye into that eye's area of the projection swapchain.
- In `viewport_composite.slang` and `BuildCameraRayFrame`, build rays from the inverse projection, or add off-center terms, so asymmetric frusta work.
- Picking and gizmo interaction keep using the mono centre camera, so input mapping stays unchanged.
- Convergence and depth-budget settings via `XR_DXR_stereo_comfort` or `XR_DXR_depth_budget`, if needed.

## Critical files
- Editor:
  - `src/render/VulkanDevice.{h,cpp}`: Hgi creation, presenter split, ray frame.
  - `src/app/EditorApplication.cpp`: XR init order and native window handles.
  - `src/app/Workspace.cpp`: frame loop and UI pass target.
  - `src/ui/panels/Viewport.cpp`: per-eye render.
  - `src/render/shaders/viewport_composite.slang`.
  - New `src/render/xr/*`.
  - `CMakeLists.txt` and `vcpkg.json`: add openxr-loader and the usd overlay.
- hdwolfi (`../whazabi_renderer`):
  - `src/hydra/Renderer.cpp`: `_Projection`, `_Render`.
  - `src/hydra/Session.h`.
  - `src/engine/Renderer.cpp`: targets and TAA keyed per view.
  - `src/hydra/VulkanHost.cpp` and `HgiVulkanBridge.h`: win32 handles.
- OpenUSD overlay: `pxr/imaging/hgiVulkan/instance.cpp` and `device.cpp`, via a vcpkg overlay patch.

## Verification
1. **Phase 1:** render with an off-centre projection in plain 2D mode (debug toggle); grid, gizmo and geometry should line up. Render two alternating views; TAA should stay stable with no per-frame target reallocation (check with a RenderDoc capture).
2. **Linux:** `XR_RUNTIME_JSON=… wolfi-editor --xr` on `sim_display`. Expect a sharp 2D UI, a stereo or woven preview in the viewport rect only, and resizing the viewport panel to update the mask.
3. **Windows on the PSV27-2:** the same steps, plus checks that the lens switches only in the viewport rect, that the eye-tracked parallax follows head motion, and frame timing with RenderDoc and the DisplayXR logs.
4. **Fallback:** with no OpenXR runtime installed, the editor starts in normal swapchain mode.
