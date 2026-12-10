# Streaming viewport checks

Milestone 0 of `streaming-viewport-plan.md`: short tests of the assumptions the
remote viewport depends on. Nothing here is part of the editor build.

| Check | Where | Question |
|---|---|---|
| 1. `check-workstation.sh` | workstation | Can HdWolfi render and NVENC encode in a container without a display? |
| 2. `check-laptop.sh` / `.ps1` | laptop, Linux and Windows | Does it have Vulkan 1.3 and fast H.264 decoding? |
| 3. `quic_check` | workstation and laptop | Does 50 Mbit/s of video get through with certificates on both sides? |
| 4. by hand | laptop | Does your largest scene open in the editor? |

Every check ends with `PASS` or `FAIL`.

## Preparation

Build the Linux package on the development machine:

    tools/streaming-checks/make-package.sh

Copy `dist/streaming-checks-linux-x86_64.tar.gz` to the workstation and to the
laptop's Linux system, and unpack it:

    tar -xzf streaming-checks-linux-x86_64.tar.gz && cd streaming-checks

## 1. Workstation

Needs Docker, the NVIDIA driver and the
[NVIDIA Container Toolkit](https://docs.nvidia.com/datacenter/cloud-native/container-toolkit/latest/install-guide.html).

    ./check-workstation.sh
    ./check-workstation.sh /path/to/scene.usd

To test without Docker and the toolkit, directly on the workstation (needs
`vulkan-tools` and `ffmpeg`):

    ./check-workstation.sh --no-docker

Look at `headless.ppm` afterwards: it must show the scene, or an orange cube
without one. With a scene, only its own folder is visible in the container, so
references to files elsewhere are missing.

## 2. Laptop

Linux (needs `vulkan-tools` and `ffmpeg`):

    ./check-laptop.sh

Windows (needs ffmpeg: `winget install Gyan.FFmpeg`):

    powershell -ExecutionPolicy Bypass -File tools\streaming-checks\check-laptop.ps1

## 3. Network

Create the certificates once, on the workstation:

    ./make-certs.sh certs

Copy the `certs` folder to the laptop. These keys are for this test only, so
delete them afterwards. Allow UDP port 47700 in the workstation's firewall, then start the
server there and leave it running:

    bin/quic_check server --certs certs

On the laptop under Linux, with the workstation's address:

    bin/quic_check client --certs certs --host 192.168.1.20

On Windows, build the client first, in the editor's source folder. This also
checks that `msquic` builds there:

    cmake -S tools/streaming-checks -B build/streaming-checks -A x64 `
        "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
        "-DVCPKG_OVERLAY_TRIPLETS=$PWD/deploy/triplets" -DVCPKG_TARGET_TRIPLET=x64-windows-deploy
    cmake --build build/streaming-checks --config Release
    build\streaming-checks\Release\quic_check client --certs certs --host 192.168.1.20

Run it over cable and over Wi-Fi. If 50 Mbit/s fails, find the rate that works
with `--mbit 20`. To compare the congestion control, start the server with
`--congestion cubic`; the default is `bbr`.

`quic_check` uses `msquic` with OpenSSL on Windows too. Windows' own TLS would
need Windows 11 and cannot load a private authority from a file.

## 4. Largest scene

Open your largest scene in the normal editor on the laptop. The first version of
the remote viewport still loads the whole scene there. Note the loading time and
the memory the editor uses. The frame rate does not matter.

## What to report

The output of each check, plus `render.log` if the workstation check fails.
