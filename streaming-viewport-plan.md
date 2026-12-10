# Streaming viewport: render HdWolfi on a remote workstation

## Context

wolfi_editor should run on a weak laptop while HdWolfi renders on a strong workstation. The viewport image is streamed back as video. Everything stays on the local network for now. Several users can work at the same time, each in their own scene. Access over the internet must stay possible later.

| Machine | Role | OS |
|---|---|---|
| File server | Holds all scene data | any |
| Workstation | Runs the new render server in Docker | Linux, NVIDIA |
| Laptop (one per user) | Runs wolfi_editor | Linux **and** Windows |

**Outcome:** the viewport's renderer dropdown offers "WOLFI (Remote)". With it selected, navigation, selection, gizmos, undo, playback and render settings work as they do locally. HdWolfi itself is not modified.

## Design

```
Laptop: wolfi_editor                        Workstation: wolfi_render_server
 USD stage (the original) ─ scene edits ──►  USD stage (mirror, never saved)
 camera, tools, gizmo ──── view state ────►  WolfiHydraEngine + HdWolfi
 picks, settings ───────── requests ──────►  ground grid → H.264 encode
 decode → composite ◄── video + camera ────
        └────────── file server (read/write) ┴ (read-only mount) ──┘
```

Decisions:

- **The server has its own USD stage.** The client sends edits, not Hydra data or raw input. Camera, tools and gizmo logic stay in the editor.
- **The server lives in this repository** as a second target. It shares `HydraEngine`, the grid shader, the protocol and the exact OpenUSD build. It can move to its own repository once the protocol is stable.
- **Transport:** QUIC (RFC 9000) through `msquic`, one UDP port per session. Scene edits, picks and settings use reliable streams. Camera state and video move to QUIC datagrams (RFC 9221) in milestone 5.
- **Own video framing.** Frames are numbered, and keyframes are marked as independent. No RTP and no MoQ.
- **Security:** TLS 1.3 from QUIC, with certificates on both sides (mTLS) from a small private certificate authority. The client certificate identifies the user. There is no separate token.
- **No NAT traversal code.** The editor connects to a configured address, which can be a local or a VPN address.
- **Codec:** H.264 through FFmpeg. NVENC encodes; VAAPI (Linux) or D3D11VA (Windows) decodes, with software decoding as fallback. A `Raw` codec stays for tests and debugging.
- **Grid on the server, gizmo on the client.** Video carries no depth. The editor already handles this case: without depth the grid is off and the gizmo is never occluded.
- **Every frame carries the camera it was rendered with,** so gizmo and picking match the image on screen.
- **One server container per user,** with its own port, allowed certificates and scene folders. A crash or a damaged file affects only that user. The folders mounted into the container are the access rules, so no permission system is needed. If the same user connects again, the new connection takes over.

- **The client is optional at build time.** Without its build flag, the editor contains no streaming code and needs neither `msquic` nor FFmpeg. See "Build flags and code separation".

Known limits of this version: the laptop still loads the full USD stage (RAM, file traffic), and gizmos are not dimmed behind geometry. GPU memory and encoder capacity limit how many users fit on one workstation.

## Build flags and code separation

| CMake option (default `OFF`) | Builds | vcpkg manifest feature |
|---|---|---|
| `WOLFI_WITH_REMOTE_VIEWPORT` | Streaming client inside wolfi_editor | `remote-client`: `msquic`, `ffmpeg` (decoding) |
| `WOLFI_BUILD_SERVER` (Linux only) | `wolfi_render_server` | `remote-server`: `msquic`, `ffmpeg` with `nvcodec` |

The two options are independent. Like `hdwolfi` today, the manifest features are switched on before `project()`. `make` and `make.ps1` get `REMOTE=1`, also for deploy builds. A client package does not need HdWolfi.

```
src/render/viewport/   backend interface, registry, local backend                         always built
src/remote/common/     protocol, connection, identity, path mapping                       client or server
src/remote/client/     remote backend, stage sync, decoder, NV12 pass, preferences rows   client only
src/server/            scene mirror, render loop, encoder                                 server only
```

Rules:
- **Separate files before macros.** CMake adds the client sources only when the flag is on. Files in `src/remote/` contain no feature macros.
- **`Viewport` contains no streaming code and no macros.** It only knows the `ViewportBackend` interface and gets the available backends from a registry. Status text and statistics are part of the interface.
- **`WOLFI_WITH_REMOTE_VIEWPORT` as a compile macro appears in two places only:**
  1. `EditorApplication`: one call that registers the remote backend at startup
  2. `PreferencesDialog`: the call that adds the "Remote rendering" rows, which are built in `src/remote/client/`
- **If another place seems to need the macro, extend the interface first.** Use a macro there only if that would make the interface worse, and keep it to a single call.
- A saved "WOLFI (Remote)" default renderer in a build without the client uses the existing "not installed" warning and fallback.

## Milestone 0: Check the risky assumptions

No production code. Stop and revise the plan if one of these fails. The checks and their instructions are in `tools/streaming-checks/`.

1. **Laptop:** `vulkaninfo --summary` reports Vulkan 1.3. HgiVulkan skips older devices, so the editor would not start. Also check that the largest scene opens, and that H.264 hardware decoding exists.
2. **Headless HgiVulkan:** HgiVulkan opens the X display whenever Vulkan offers window surfaces, and crashes if there is none. OpenUSD stays unmodified: the server executable hides the window extensions from HgiVulkan by providing its own `vkEnumerateInstanceExtensionProperties` and `vkEnumerateDeviceExtensionProperties` (`tools/streaming-checks/headless_vulkan.cpp`). **Works** with HdWolfi and Storm, without Vulkan validation errors.
3. **QUIC:** a small `msquic` test between the workstation and both client systems. It checks:
   - 50 Mbit/s of datagrams, with measured loss and delay
   - client certificates from a private authority
   - that `msquic` builds with the deploy triplets and works next to the OpenSSL that Python brings along

   If it fails, fall back to TCP with TLS plus separate UDP video, behind the same `Connection` class.
4. **Container:** Vulkan and `h264_nvenc` both work in a container on the workstation with `--gpus all` and `NVIDIA_DRIVER_CAPABILITIES=graphics,video,compute,utility`. This needs the NVIDIA Container Toolkit on the workstation. Without it, run the server directly on the workstation as a system service; passing the driver files in by hand did not get Vulkan to start in a test.

## Milestone 1: Separate the viewport from the engine

**Status: implemented.** The light cache became its own class, `src/scene/StageLightTracker.{h,cpp}`.

A refactoring with no change in behavior. This part is always built, independent of the flags.

**New `src/render/viewport/ViewportBackend.h`**: the interface `Viewport` talks to.
- `Render(ViewState) -> ViewportFrame`. `ViewState` holds size, camera matrices, time, selection, optional camera light, guide and render parameters. `ViewportFrame` holds color and optional depth image views plus the matrices they were rendered with.
- `Pick(PickRequest, callback)` for click and box selection
- `SetStage`, renderer id and display name, settings list, get/set setting, status text, statistics

**New `ViewportBackendRegistry.{h,cpp}`**: the list of available backends with id, display name and a create function. Local Hydra renderers register one entry per plugin. The dropdown and the default renderer preference read this list instead of `WolfiHydraEngine::GetRendererPlugins()`.

**New `LocalViewportBackend.{h,cpp}`**: wraps `WolfiHydraEngine`. It takes over the engine calls from `Viewport::RenderContent`, `_ActivateRenderer`, `_UpdateCameraLight`, `_UpdateHydraSelection` and the two pick functions, including `StartFrame`/`EndFrame` and `VulkanDevice::PrepareHydraTexture`. Its pick callback runs immediately.

**Changes in `src/ui/panels/Viewport.{h,cpp}`**
- Replace `_hydraEngine` with `std::unique_ptr<ViewportBackend>`.
- Picking becomes callback-based. A press on an object starts the free drag in the callback, and only if the button is still down. Callbacks are ignored after a stage or backend change.
- Picking rays and gizmo hit tests use the displayed frame's camera (`_compositeViewMatrix`, `_compositeProjectionMatrix`).
- Cache the result of `_StageHasSceneLights()` and reset it on stage changes. It currently walks the whole stage every frame when there are no lights.

`renderer_settings::ApplyToEngine` in `src/app/RendererSettings.*` becomes `ApplyToBackend` and takes the interface instead of the engine.

## Milestone 2: Scene mirror and first remote image (QUIC streams, raw frames)

**Shared code in `src/remote/common/`**
- `Protocol.{h,cpp}`: message framing and explicit little-endian serialization. Messages: `Hello`, `StageReset`, `LayerDelta`, `ViewState`, `Pick`/`PickResult`, `Setting`, `SettingsList`, `Frame`, `Log`, `Error`. `Hello` carries protocol version and OpenUSD version; any mismatch is refused with a readable reason. Message sizes are limited.
- `Connection.{h,cpp}`: wraps `msquic`, so no other code depends on QUIC. It hands messages from the library's threads to the main thread through queues. Scene edits, picks and settings share one ordered stream; each video frame gets its own stream. View states overwrite each other; edits never do.
- `Identity.{h,cpp}`: loads certificate, key and authority, and checks the other side. `msquic` only checks that the authority issued the certificate; with OpenSSL it never compares the server's name. So each side also requires an exact certificate: the client that of its server, the server one from its list of allowed clients. Removing a certificate from that list blocks a lost laptop, and changing IP addresses does not matter.
- `PathMapping.{h,cpp}`: maps client paths to server paths, including Windows drive letters and backslashes. It also maps the editor's bundled asset folder, because the start-up stage references `default_mesh.usdc` there.

**Server in `src/server/`**
- `main.cpp`: options for port, bind address, certificates, allowed clients, path mappings and renderer plugin. Reuses `PluginPathResolver` and `Logger`.
- `SceneMirror`: receives the root layer, rewrites asset paths with `UsdUtilsModifyAssetPaths`, and applies it to its stage. It reports unresolved files to the editor's Log panel. The old stage is released before a new one opens, so changed files are read again.
- `RenderServer`: owns `HgiVulkan` and `WolfiHydraEngine` on the main thread. It renders only when something changed or `IsConverged()` is false, always with the newest view state, at most 60 fps and with at most two unacknowledged frames.
- `FrameComposer`: a small offscreen pass that draws the grid with the existing `viewport_composite` shader into an RGBA8 image and reads it back. Image rows stay in Hydra's bottom-up order, so no flipping is needed.

**Client: `src/remote/client/RemoteViewportBackend.{h,cpp}`**
- Uploads the received frame into an `HgiTexture`, so `PrepareHydraTexture` and the composite pass work unchanged.
- Creates no local Hydra engine.
- Keeps showing the last frame while waiting, with the connection status on top. It reconnects automatically and then resends the full state. It never switches to local rendering by itself.

**User interface** (only with `WOLFI_WITH_REMOTE_VIEWPORT`)
- "WOLFI (Remote)" in the viewport dropdown and as a default renderer choice.
- A "Remote rendering" group in `PreferencesDialog` with host, port, certificate files and path mappings. New keys `remote.host`, `remote.port`, `remote.certificate`, `remote.privateKey`, `remote.authority` and `remote.pathMappings` in `Settings`. Only file paths are stored, never the key itself.

**Build**
- Split the shared sources in `CMakeLists.txt` into an object library used by both executables. Add both options, their manifest features and source lists as described in "Build flags and code separation".
- Move the OpenUSD runtime setup into a CMake function and use it for both targets. The server must also link libpython completely, because the OpenUSD libraries take Python symbols from the executable.
- Add `msquic` to both manifest features, not to the general dependencies. Use its OpenSSL variant (vcpkg feature `0-rtt`) on Windows too: Windows' own TLS needs Windows 11 and cannot load an authority from a file. The library is always shared, so the deploy packages must include it.
- `deploy/server/make-certs.sh` creates the authority, server and user certificates with `openssl`.

## Milestone 3: Live editing

**`src/remote/client/StageSync.{h,cpp}`** receives the stage through `ViewportBackend::SetStage`, so the editing code stays unchanged. It listens to `SdfNotice::LayersDidChangeSentPerLayer`, collects changed paths and sends one `LayerDelta` per frame. This covers gizmo drags, the Properties panel, imports, delete, paste, undo and Python scripts.

| Change | What is sent |
|---|---|
| Property changed or removed | That property (`SdfCopySpec`) or a delete |
| Prim added, removed or renamed | The prim's subtree or a delete |
| Prim metadata only | The prim's own fields, without children |
| Layer replaced, stage metadata, anything else | The complete root layer |

- Each delta has a revision number. After a gap or a failed apply, the server asks for the full layer.
- Selection is sent as its own message instead of through the session layer.
- Edits to layers other than the root layer are not mirrored and produce a warning in the log.
- Picks run on the server and return prim paths. Render settings use the list the server publishes.
- Playback sends the current time with the view state, and late frames are skipped.

## Milestone 4: H.264 video

- `src/server/VideoEncoder.{h,cpp}`: `h264_nvenc`, low-latency tuning, no B-frames, keyframes on request, 50 Mbit/s by default and configurable.
- `src/remote/client/VideoDecoder.{h,cpp}`: runs on its own thread and shows only the newest frame. Hardware first, then software.
- Upload NV12 as two textures and convert to RGB in a separate pass and shader in `src/remote/client/`. The result is an ordinary color texture, so `VulkanDevice` and `viewport_composite` stay unchanged. Signal the color matrix and range explicitly.
- When the view stops changing, send a few high-quality frames and then nothing. This removes blur on thin lines and frees the network.
- Use even image dimensions. Wait 150 ms after the last resize before changing the stream size, and stretch the old image meanwhile.
- Add `ffmpeg` to both manifest features with only the LGPL parts each side needs. Build it as shared libraries in the Linux deploy triplet, as `materialx` is now, and add its license to the package.
- Show latency, bitrate, dropped frames and the active decoder in the FPS overlay, through the interface's statistics.

Keep the CPU readback unless measurements show it is the bottleneck. Zero-copy through CUDA would be a separate change.

## Milestone 5: QUIC datagrams and adaptive bitrate

- Split frames into packets with frame number and packet index. Use the maximum datagram size `msquic` reports, because VPNs leave less room per packet.
- Show the newest complete frame. Request lost packets again while the frame can still arrive in time; only then request a keyframe, at most once per round trip. In the milestone 0 simulation, 0.1% packet loss already damaged about 7% of the frames at 50 Mbit/s, so a keyframe per loss would be too many.
- Use BBR congestion control. With 1% simulated loss at 50 Mbit/s, the server could send only about 20% of the frames in time with `msquic`'s default (CUBIC), but all of them with BBR. BBR is still marked as a preview in `msquic`.
- Repeat the newest view state until a frame confirms it.
- QUIC may hold datagrams back after packet loss. Drop outdated frames before sending instead of letting them queue up.
- Adapt the bitrate to measured loss, delay and throughput, between a configurable minimum and maximum. 50 Mbit/s becomes the starting value on a LAN.
- If datagrams are not available, keep sending frames over streams and log it.

## Milestone 6: Deployment

- `deploy/server/Dockerfile`: built from the existing deploy image with `HDWOLFI=1`. Runs as a non-root user.
- `deploy/server/docker-compose.yml`: one service per user with its own UDP port, allowed certificates, NVIDIA access and read-only scene folders.
- After a configurable idle time without a client, the server closes the scene and frees its GPU memory.
- New Make target `deploy-server`.
- README section: setup for all three machines, certificates, path mapping examples for Linux and Windows, the workstation's firewall ports, troubleshooting.
- README note on remote access: use a VPN such as WireGuard or Tailscale, which also works without router access. On networks you don't administer, get the admin's approval first.

## Verification

**Automated (new CTest setup, the editor has none yet)**
- Protocol round trips, truncated and oversized messages
- Path mapping for Linux, drive-letter and UNC paths
- `StageSync`: apply edits, undo, import, paste and delete to one stage, replay the messages into a second one, and compare the exported root layers
- Packet reassembly with loss, duplicates, reordering and different packet sizes
- Connections with a missing, foreign, expired or removed client certificate, or the wrong server certificate, are refused
- Server on localhost with the `Raw` codec: the image matches a local HdWolfi render (marked `gpu`)

**Build configurations (from milestone 2 on)**
- All four combinations of the two flags build on Linux; both client settings build on Windows.
- Without flags: vcpkg installs neither `msquic` nor `ffmpeg`, the editor does not link them, and neither the dropdown nor the preferences show anything about remote rendering.
- `grep -rn WOLFI_WITH_REMOTE_VIEWPORT src` finds only the two agreed places.

**By hand after each milestone**
1. M1: navigation, all gizmos, click and box selection, renderer switching, preferences, undo and playback behave as before with Storm and WOLFI.
2. M2: on one machine, open the default stage and the Koenigsegg scene remotely. Restart the server and check that the image returns.
3. M3: repeat the M1 checks remotely. Run a Python script that adds prims, then undo it.
4. M4: compare colors with the local viewport and read thin wires and grid lines at rest.
5. M5: simulate 1% loss and 10 ms jitter with `tc netem`. The image recovers without visible corruption remaining. Limit the bandwidth and check that the bitrate follows. Repeat once through a VPN.
6. M6: run the real three-machine setup with a Linux and a Windows client at the same time, as two users with different scenes. Stop one server and check that the other user is not affected.

**Targets on wired LAN at 1080p:** 60 fps while navigating and under 50 ms from input to image. These are goals, not measurements. Measure both in M4 and M5.

## Order and stopping points

M0 and M1 come first; M1 is useful on its own. After M2 you can judge the concept, after M4 daily use on a wired LAN, and M5 mainly helps on Wi-Fi and VPN connections. Each milestone is a separate change that leaves the editor working.

## Future work (proposals, not part of this plan)

**Training sessions: one session, many viewers.** A trainer works as usual while others watch the same viewport. Viewers see the trainer's camera and cannot edit.
- The scene is rendered and encoded once, however many people watch.
- **MoQ (Media over QUIC) fits this case,** because it distributes one source through relays to many viewers. It would be a second output next to the trainer's own connection, which stays as it is.
- Numbered frames and marked keyframes already prepare for it. Viewers joining late need regular keyframes, which the normal stream does not send.
- For a handful of viewers on a LAN, sending the same encoded frames over several QUIC connections may be enough. Compare that with MoQ first.
- In December 2026, MoQ Transport was still an IETF draft (draft 23). Check the standard and the C++ libraries again before deciding.
- Open questions: viewer permissions, audio for the trainer's voice, and whether viewers watch in wolfi_editor or a browser.

**Internet access without a fast file connection.** The laptop also reads the full scene from the file server, which would be slow over the internet. Options are a local file cache, loading only part of the scene on the laptop, or running the whole editor remotely.

**Starting sessions on demand.** A small service could start containers when users connect, instead of one permanent container per user.

**Editing one scene together.** This needs a server that owns the scene and resolves conflicts, and would be a separate project.
