# BrowEdit3 development and run image (docs/adr/0015-dev-container.md).
# Ubuntu 24.04, the system the Linux port is built and tested on.
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive

# Build: clang 18 (GCC can't build the editor, ADR 0011), CMake, the libraries.
# Run: Mesa for Intel/AMD GPUs (NVIDIA's libraries come from the NVIDIA container
# toolkit), zenity for file dialogs, PulseAudio client libraries for sound, ffmpeg for
# cinematic export. Tools: git, gdb, glxinfo.
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential clang cmake git ca-certificates \
        libglfw3-dev zlib1g-dev libgl-dev \
        libgl1-mesa-dri libglx-mesa0 mesa-utils \
        zenity libpulse0 ffmpeg \
        gdb less sudo \
    && rm -rf /var/lib/apt/lists/*

ENV CC=clang CXX=clang++ LANG=C.UTF-8

# The image's "ubuntu" user, given the host user's ids so files written to the
# checkout and the RO folder belong to them, with sudo and no password (to install
# packages while working; it's root inside the container only).
ARG USER_UID=1000
ARG USER_GID=1000
RUN if [ "$USER_GID" != "$(id -g ubuntu)" ]; then groupmod -g "$USER_GID" ubuntu; fi \
    && if [ "$USER_UID" != "$(id -u ubuntu)" ]; then usermod -u "$USER_UID" -g "$USER_GID" ubuntu; fi \
    && mkdir -p /home/ubuntu/browedit3 /ro \
    && chown -R ubuntu:ubuntu /home/ubuntu /ro \
    && echo "ubuntu ALL=(root) NOPASSWD:ALL" > /etc/sudoers.d/ubuntu \
    && chmod 0440 /etc/sudoers.d/ubuntu

USER ubuntu
WORKDIR /home/ubuntu
