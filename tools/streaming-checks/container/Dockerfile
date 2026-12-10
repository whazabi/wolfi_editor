# Runtime for the container check (check-workstation.sh). The GPU driver is not
# in here: the NVIDIA Container Toolkit adds the host's driver at start.
FROM ubuntu:24.04
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        ffmpeg vulkan-tools libvulkan1 \
        libgl1 libegl1 libglx0 libopengl0 libx11-6 libxext6 libxt6t64 libatomic1 \
 && rm -rf /var/lib/apt/lists/*
