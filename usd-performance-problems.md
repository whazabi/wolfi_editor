# USD stage opening performance

## Koenigsegg Ragnarok first-frame evaluation

This evaluation uses `Koenigsegg_Ragnarok.usd` with the editor's default Storm renderer. It measures from the start of the file-open callback's stage-loading work through the first workspace frame's Vulkan submission, presentation call, and synchronization. The probe supplied the path directly and used the normal stage loader, workspace, viewport, and renderer.

The test used an instrumented Debug build, OpenUSD 26.08, and an NVIDIA GeForce RTX 4090 Laptop GPU. Each fresh process rendered the editor's startup stage for three frames before opening the asset at a 1280 × 900 framebuffer size. The Stage Graph runs replaced the Properties panel while holding the viewport size fixed. Every recorded first frame returned a valid Vulkan color output and completed the editor's frame submission. The timing endpoint was the return from the workspace render call in a hidden window.

The source stage's default prim is `/World`. The editor authors one reference to it and traverses 1,508 prims in the resulting stage. The local resolver reports three unavailable remote payloads under `/Environment`, outside the referenced subtree. The results apply to the locally resolved scene and this Storm/Vulkan configuration. [Stage loader](src/scene/StageLoader.cpp#L70) · [Workspace render](src/app/Workspace.cpp#L92)

**The first Storm render accounted for about 97% of the open-to-frame time.** Across five default-layout runs, the median was **23.01 seconds** from the start of loading to the end of the first workspace frame, with a range of **22.89–23.60 seconds**. The next workspace frame took a median of **45.7 ms**. A separate initial run with a fresh benchmark cache took **26.26 seconds**.

| Rank | Bottleneck | Median for this scene |
| ---: | --- | ---: |
| 1 | Storm's first render tasks, dominated by shader compilation | **22.39 s** |
| 2 | First-frame Vulkan submission and synchronization | **263.8 ms** |
| 3 | Hydra teardown, recreation, and scene population combined | **230.5 ms** |
| 4 | USD source open and editor wrapper composition | **76.2 ms** |
| 5 | Initial whole-stage bounds and camera framing | **42.4 ms** |
| 6 | Stage Graph build, layout, and first draw, when open | **35.5 ms** |
| 7 | Scene light detection and timeline setup | **0.66 ms** and **0.04 ms** |

1. **Storm compiles shaders synchronously during the first render.** In a separate OpenUSD trace, `HdStGLSLProgram::CompileShader` accounted for **20.66 seconds** across 56 calls, with **15.78 seconds** in drawing programs and **4.87 seconds** in frustum-culling programs. Vulkan pipeline creation calls accounted for another **1.24 seconds** in that traced run. The entire render-task interval took **23.57 seconds** with tracing enabled. In the five baseline runs, the same task interval dropped to **6.9 ms** on the next frame. [Hydra render call](src/render/hydra/HydraEngine.cpp#L852) · [Renderer task dispatch](src/render/hydra/HydraEngine.cpp#L845)
2. **The first frame drains queued Vulkan work before returning.** Almost all of the 263.8 ms submission-and-wait interval occurred while restoring Hydra output layouts and flushing the graphics queue with a wait for completion. That interval includes queued GPU work as well as the layout transition. [End of frame](src/render/VulkanDevice.cpp#L260) · [Blocking layout restore](src/render/VulkanDevice.cpp#L386)
3. **Stage changes rebuild the Hydra engine and repopulate the scene index.** Individually, renderer and scene-index creation took **143.5 ms**, scene population took **79.0 ms**, and teardown took **4.9 ms**. The table uses the median of the sum per run. [Stage change](src/ui/panels/Viewport.cpp#L288) · [Renderer activation](src/ui/panels/Viewport.cpp#L1646) · [Scene population](src/render/hydra/HydraEngine.cpp#L665)
4. **Most USD loader time went to opening the source stage.** The initial source open took **59.6 ms** and building the wrapper took **15.5 ms**. This file needs only one reference, which limits the opportunity to batch. The separate loader prototype comparison below measured only a small difference for this scene. [Stage loader](src/scene/StageLoader.cpp#L70) · [Reference selection](src/scene/StageLoader.cpp#L93)
5. **Initial camera framing computes world bounds before rendering.** This cost repeats when the viewport initializes its camera for a new stage. [Camera initialization](src/ui/panels/Viewport.cpp#L347) · [Stage bounds](src/ui/panels/Viewport.cpp#L681)
6. **An open Stage Graph panel adds work on the first and following frames.** Across the five alternate-layout runs, its first draw took **35.5 ms**, including graph construction and layout. The next draw still took **20.9 ms**. Default panel drawing totaled about **0.10 ms** on the first frame. [Graph rebuild and draw](src/ui/panels/GraphPanel.cpp#L34) · [Stage Graph layout](src/ui/panels/StageGraphPanel.cpp#L39) · [Per-edge node lookups](src/render/graph/GraphRenderer.cpp#L124)
7. **Light detection and playback setup had little impact on this file.** The light check ran on every frame. The authored timeline range let playback read metadata directly. [Light traversal](src/ui/panels/Viewport.cpp#L667) · [Timeline setup](src/scene/PlaybackState.cpp#L163)

## Koenigsegg Ragnarok first-frame evaluation with HdWolfi

This run used the supplied Release plugin at `/home/whazabi/git/whazabi_renderer/build/plugin/usd/Release/hdWolfi/resources/plugInfo.json`. The probe confirmed that the exact `libhdWolfi.so` was loaded, that `HdWolfiPlugin` was active before and after the stage change, and that the first and next frames returned a valid Vulkan color output. It used the same GPU, framebuffer size, layouts, and timing endpoint as the Storm evaluation above.

The instrumented editor used the plugin's matching Release OpenUSD 26.08 runtime. To compare renderers on the same runtime, the probe also repeated the default-layout Storm run with that configuration. Each condition had five fresh-process measurements after an initial round. Each process warmed the renderer on three frames of the startup stage before opening the asset.

| Renderer and layout | Median first frame | First-frame range | Median next frame |
| --- | ---: | ---: | ---: |
| HdWolfi, default layout | **6.45 s** | 6.37–6.54 s | **10.2 ms** |
| HdWolfi, Stage Graph open | **6.51 s** | 6.41–6.58 s | **30.1 ms** |
| Storm, default layout, same Release OpenUSD runtime | **3.12 s** | 3.10–3.19 s | **43.0 ms** |

**HdWolfi's initial resource synchronization was the largest cost.** The total render-task interval accounted for about **97%** of the first frame in the default layout. The earlier **23.01 s** Storm result used Debug OpenUSD. On the matched Release runtime, HdWolfi took about **2.1× as long** to complete the first frame as Storm and completed the next frame sooner.

| Rank | Phase | Median with HdWolfi |
| ---: | --- | ---: |
| 1 | First render tasks, including initial resource synchronization | **6.29 s** |
| 2 | Hydra teardown, recreation, and scene population combined | **138.5 ms** |
| 3 | Stage Graph build, layout, and first draw, when open | **25.8 ms** |
| 4 | USD source open and wrapper composition | **15.1 ms** |
| 5 | Viewport handling of the renderer's first color output | **8.6 ms** |
| 6 | Initial whole-stage bounds and camera framing | **5.4 ms** |
| 7 | Vulkan submission and synchronization, light detection, and timeline setup | **0.28 ms**, **0.25 ms**, and **0.007 ms** |

1. **HdWolfi builds and uploads scene resources synchronously.** The plugin reported **4.45 s** in resource synchronization, **234.5 ms** in its draw interval, and **0.20 ms** obtaining the scene snapshot. It processed **598 meshes** and recorded **628 surface vertex uploads**. The other work inside the render tasks accounted for about **1.61 s**. On the next frame, the render tasks took **1.67 ms**, including **0.006 ms** of resource synchronization. [HdWolfi render and synchronization](../whazabi_renderer/src/hydra/Renderer.cpp#L433) · [Engine resource synchronization](../whazabi_renderer/src/engine/Renderer.cpp#L879)
2. **Geometry batching dominated the resource synchronization in a debugger run.** One call to `BuildBindlessBatches` took **2.89 s** of the **5.05 s** synchronization interval. It transforms vertices to world space, packs scene-wide draw buffers, and flushes uploads. The 628 calls to `BuildGeometry` took **1.26 s** combined. The same debugger run measured **516 ms** for lazy engine-adapter construction and **266 ms** for first-use render-pass setup. These timings include breakpoint overhead. Render-pass setup occurs within the draw interval. [Geometry preparation](../whazabi_renderer/src/engine/Renderer.cpp#L484) · [Bindless batching](../whazabi_renderer/src/engine/Renderer.cpp#L626) · [Lazy engine setup](../whazabi_renderer/src/hydra/EngineAdapter.cpp#L149) · [Render-pass setup](../whazabi_renderer/src/engine/Renderer.cpp#L550)
3. **Destroying the startup renderer dominated Hydra lifecycle work.** Teardown took **132.9 ms**, creation of the new Hydra engine **0.32 ms**, and scene population **5.47 ms**. The table uses the median of the sum per run. The **0.32 ms** creation phase precedes the lazy engine-adapter construction measured inside the first render. [Viewport stage change](src/ui/panels/Viewport.cpp#L288) · [Scene population](src/render/hydra/HydraEngine.cpp#L665) · [Lazy adapter construction](../whazabi_renderer/src/hydra/Renderer.cpp#L444)
4. **Panel and USD work were much smaller than the renderer cost.** The Stage Graph took **25.8 ms** on its first draw and **20.3 ms** on the next draw. The source USD open took **12.5 ms** and the wrapper took **2.2 ms**. The authored timeline range kept playback setup at **0.007 ms**. [Graph drawing](src/ui/panels/GraphPanel.cpp#L34) · [Stage loader](src/scene/StageLoader.cpp#L70) · [Timeline setup](src/scene/PlaybackState.cpp#L163)

HdWolfi reported **197 materials falling back to `displayColor`** and one **4-byte texture**. The comparison measures timing for each renderer's supported output. The three unavailable remote payloads under `/Environment` remained outside the referenced subtree. [HdWolfi material fallback](../whazabi_renderer/src/hydra/SurfacePrims.cpp#L88) · [Editor reference selection](src/scene/StageLoader.cpp#L93)

## Earlier evaluation on synthetic scenes

The findings below are ranked by expected impact on the time from closing the file picker to seeing the first frame of the new stage. The Open callback loads the stage synchronously on the same thread that handles input and renders the UI, so composition and stage setup can make the editor temporarily unresponsive. [Open callback](src/ui/panels/Viewport.cpp#L275) · [Editor loop](src/app/EditorApplication.cpp#L59)

1. **Eager payload loading and a second composition pass.** `UsdStage::Open` uses the default `LoadAll` policy. The loader then creates a Y-up in-memory editor stage and composes referenced content from the source file into it. When the source has no `defaultPrim`, the loader authors an override and reference for every top-level prim. Across the synthetic scenes, opening the source stage took **214–229 ms** and building the wrapper took **33–277 ms**. The wrapper was slowest on the stage with 200 top-level prims. [Stage loader](src/scene/StageLoader.cpp#L70)
2. **Full-stage timeline scan when the file has no authored time range.** The workspace initializes playback before updating the panels. When the stage has no authored range, playback visits every prim, enumerates its attributes, and queries each attribute's time samples. This took **225–226 ms** on the synthetic static scenes and **under 1 ms** on the equivalent payload scene with an authored range. The cost applies even when the Playback panel is closed. [Stage handoff](src/app/Workspace.cpp#L565) · [Timeline fallback](src/scene/PlaybackState.cpp#L43) · [Range selection](src/scene/PlaybackState.cpp#L163)
3. **Hydra teardown, recreation, and first render.** Each stage change destroys the viewport's Hydra engine. On the next frame, the viewport recreates the renderer and scene indices, populates the scene, and runs the first render. The impact depends on the renderer and can move higher for scenes with complex geometry or materials. [Viewport stage change](src/ui/panels/Viewport.cpp#L288) · [Renderer creation](src/render/hydra/HydraEngine.cpp#L1577) · [Scene population](src/render/hydra/HydraEngine.cpp#L665) · [First render](src/render/hydra/HydraEngine.cpp#L852)
4. **Whole-stage bounds calculation before the first draw.** The viewport frames the camera by computing world bounds at the stage's pseudo-root with a fresh bounds cache. Authored extent hints can reduce the work. This took **39–95 ms** across the synthetic scenes. [First-frame camera setup](src/ui/panels/Viewport.cpp#L347) · [Stage bounds](src/ui/panels/Viewport.cpp#L681)
5. **Stage Graph rebuild and drawing when the panel is open.** The first draw builds and lays out the loaded prim tree. Each edge then performs two linear node lookups, so drawing edges scales quadratically with prim count and can dominate on large stages. This cost applies when the Stage Graph panel has been added to the workspace. [Default layout](src/app/Workspace.cpp#L60) · [Graph rebuild](src/ui/panels/GraphPanel.cpp#L34) · [Tree construction](src/ui/panels/StageGraphPanel.cpp#L39) · [Edge drawing](src/render/graph/GraphRenderer.cpp#L124) · [Node lookup](src/render/graph/GraphModel.cpp#L24)
6. **Repeated light detection.** The viewport searches the stage every frame for a prim with `UsdLuxLightAPI`. With no lights, it traverses all active, loaded prims included by the default traversal. This took about **1.6 ms** per scan in the synthetic scenes and is more likely to affect ongoing frame rate than file-open time. [Per-frame light check](src/ui/panels/Viewport.cpp#L358) · [Light traversal](src/ui/panels/Viewport.cpp#L667)

## Measurement scope

The timings are medians from five headless Debug runs per synthetic scene, each with roughly 6,200 prims. The scenes covered a payload with and without an authored time range and a file with 200 top-level prims. Hydra, GPU execution, and panel drawing in this earlier evaluation were assessed from code. See the Koenigsegg Ragnarok first-frame evaluation above for measurements of those phases.

## Solutions for eager payload loading and duplicate composition

**Start by batching the wrapper references and adding a separate lightweight path for sources with a top-level `defaultPrim`.** Together these address the two costly cases while keeping the existing `/World` hierarchy, Y-up conversion, and fully loaded stage at handoff.

1. **Batch wrapper reference authoring.** Collect the source and target paths up front, then create the wrapper's prim specs and write their references directly with the Sdf API in one `SdfChangeBlock`. Capture the editor root layer and all source data before opening the block, and let the stage process the changes after it closes. This replaces the per-root `OverridePrim` and `AddReference` calls with one batch. It targets files with many top-level prims and retains the current composed root selection. [Current reference authoring](src/scene/StageLoader.cpp#L24) · [SdfChangeBlock API](https://openusd.org/release/api/class_sdf_change_block.html)
2. **Open the temporary source stage with `LoadNone` when a top-level default prim can be used.** Use the lightweight stage to read the default prim, up axis, and playback metadata. Keep `LoadAll` on the final editor stage so payloads are composed there once. Limit the fast path to a valid top-level default prim and use the existing full source open for missing, nested, or unresolved defaults. The current `GetChildren()` traversal filters out unloaded prims, so applying `LoadNone` to the no-default path can silently drop payload-bearing roots. A root-layer check with `GetDefaultPrimAsPath()` can route files with no eligible default directly to the fallback before a temporary stage is composed. This saves payload work. Sublayers and ordinary references still compose in the lightweight stage. [Current root selection](src/scene/StageLoader.cpp#L93) · [UsdStage API](https://openusd.org/release/api/class_usd_stage.html) · [SdfLayer API](https://openusd.org/release/api/class_sdf_layer.html)
3. **Use a layer-only fast path for assets with a supported structure.** For a source format or asset convention that guarantees a directly authored, valid top-level default prim, inspect the root layer and build the editor reference from that information. This can eliminate the temporary stage. A general implementation would need to preserve stage metadata fallbacks and resolver context, and fall back to composed discovery when the root layer alone cannot establish the target. For example, roots may be contributed by sublayers. [Stage metadata copy](src/scene/StageLoader.cpp#L45) · [SdfLayer API](https://openusd.org/release/api/class_sdf_layer.html) · [UsdStage resolver behavior](https://openusd.org/release/api/class_usd_stage.html)
4. **Offer an opt-in mode that opens the final stage with payloads unloaded.** Show available model bounds and load selected branches in batches with `UsdStage::LoadAndUnload`. This can shorten startup on payload-heavy scenes when the user only needs part of the stage. It changes which geometry is available at first draw. It works best when assets have authored extent hints and the editor can update framing and the inferred timeline as payloads arrive. [Payload loading API](https://openusd.org/release/api/class_usd_stage.html) · [Bounds of unloaded models](https://openusd.org/release/api/class_usd_geom_b_box_cache.html)
5. **Open the original stage directly and handle up-axis conversion in the viewport.** This removes the wrapper composition for every file. It changes visible prim paths and the current behavior of showing only the default prim subtree when one exists. It also requires a consistent coordinate conversion across rendering, camera framing, picking, guides, and transform tools. Keep editor changes in a session or other in-memory edit layer if they should stay separate from the source. [Current wrapper and up-axis handling](src/scene/StageLoader.cpp#L77) · [Hydra root transform](src/render/hydra/HydraEngine.cpp#L889) · [Viewport transform tools](src/ui/panels/Viewport.cpp#L1393) · [UsdStage session layers](https://openusd.org/release/api/class_usd_stage.html)

Moving stage preparation off the UI thread can keep the editor responsive while composition runs in the background. Hand the prepared stage back to the main thread before panel or Hydra setup, and keep stage mutations exclusive. [Editor loop](src/app/EditorApplication.cpp#L59) · [OpenUSD threading model](https://openusd.org/release/api/_usd__page__multi_threading.html)

### Prototype results

Temporary headless Debug prototypes measured the total loader call, through the return of a fully loaded editor stage. Each result is the median of five runs on a synthetic file with about 6,200 prims.

| Synthetic file | Current loader logic | Prototype | Loader time |
| --- | ---: | --- | ---: |
| One top-level default prim with a payload | 427 ms | Temporary source stage opened with `LoadNone` | 373 ms |
| 200 top-level prims with no default prim | 695 ms | Wrapper references authored in one batch | 464 ms |

The prototypes produced identical wrapper layer text and traversed prim paths and types on six fixtures, including missing and nested defaults, roots from a sublayer, a Z-up stage, and authored timeline metadata. The lightweight prototype attempted a second source open when no default prim resolved, so the proposed eligibility check matters for fallback performance. The runs used synthetic files and covered loader time only. Renderer behavior, production assets, and end-to-end latency still need validation.

### Koenigsegg Ragnarok loader prototype evaluation

The supplied `Samples/Showcases/2023_2_1/Ragnarok/Koenigsegg_Ragnarok.usd` declares `/World` as its default prim. The loader authors one reference at `/World/Content`, and the editor stage contains 1,508 prims in the standard traversal. Each loader variant ran in 24 fresh processes after one warm-up round, with the order randomized within each round. These are headless Debug timings with the local OpenUSD plugin configuration and a warm filesystem cache.

| Loader variant | Median | Middle 50% of runs |
| --- | ---: | ---: |
| Current loader logic | 120.3 ms | 114.4–130.8 ms |
| Temporary source opened with `LoadNone` | 117.6 ms | 113.0–127.7 ms |
| Batched wrapper reference authoring | 118.4 ms | 115.7–123.4 ms |
| Both changes | 116.7 ms | 112.1–126.4 ms |

The combined median was 3.6 ms lower, about 3%. The timing ranges overlapped, leaving the size of any speedup uncertain. With only one wrapper reference, there is little reference authoring work to batch.

All 100 runs, including warm-ups, produced the same wrapper layer text and traversed prim paths and types. The current and batching-only variants each emitted three unresolved remote payload warnings under `/Environment`. That branch is outside the referenced `/World` subtree. The two variants that opened the temporary source with `LoadNone` emitted none of those warnings in this configuration.

A separate 10-run headless baseline instrumented the CPU phases. The source open took a median of **101.62 ms**, wrapper composition **19.00 ms**, and first-frame camera bounds **104.76 ms**. The authored time range kept playback setup at **0.04 ms**. Camera bounds alone took nearly as long as the loader in that probe. See the first-frame evaluation above for the timings in the running editor workspace. [Stage loader](src/scene/StageLoader.cpp#L70) · [Camera bounds](src/ui/panels/Viewport.cpp#L681) · [Timeline setup](src/scene/PlaybackState.cpp#L163)
