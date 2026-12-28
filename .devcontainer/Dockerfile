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
# The host's GPU render group (setup-host.sh finds it), named "render" here too, so
# the user has it and tools like `groups` can name it.
ARG RENDER_GID=
RUN if [ "$USER_GID" != "$(id -g ubuntu)" ]; then groupmod -g "$USER_GID" ubuntu; fi \
    && if [ "$USER_UID" != "$(id -u ubuntu)" ]; then usermod -u "$USER_UID" -g "$USER_GID" ubuntu; fi \
    && mkdir -p /home/ubuntu/browedit3 /ro \
    && chown -R ubuntu:ubuntu /home/ubuntu /ro \
    && echo "ubuntu ALL=(root) NOPASSWD:ALL" > /etc/sudoers.d/ubuntu \
    && chmod 0440 /etc/sudoers.d/ubuntu \
    # bash's "To run a command as administrator" hint shows until this file exists.
    && touch /home/ubuntu/.sudo_as_admin_successful \
    && chown ubuntu:ubuntu /home/ubuntu/.sudo_as_admin_successful \
    && if [ -n "$RENDER_GID" ] && ! getent group "$RENDER_GID" > /dev/null; then \
           if getent group render > /dev/null; then groupmod -g "$RENDER_GID" render; \
           else groupadd -g "$RENDER_GID" render; fi; \
       fi \
    && if [ -n "$RENDER_GID" ]; then usermod -aG "$(getent group "$RENDER_GID" | cut -d: -f1)" ubuntu; fi

USER ubuntu
WORKDIR /home/ubuntu
