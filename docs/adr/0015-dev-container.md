# 15. A dev container to build and run the Linux version

Date: 2026-12-28

## Status

Accepted

## Context

Building the Linux version needs clang 18, CMake and a few libraries on the host
([ADR 0011](0011-clang-is-the-linux-compiler.md)), and some hosts trip over their own setup (a
second GCC version made clang crash, see `docs/LinuxPort.md`). Running it needs a GPU,
a display, a sound server and an RO client folder.

BrowEdit also comes from code that wasn't written for Linux, with crashes and
out-of-bounds reads found while testing. Running it with access to the whole home
folder is more than it needs: it reads its own `data/` and one RO folder, and writes
maps into that folder.

## Decision

- `.devcontainer/` holds an **Ubuntu 24.04** image (the system the port is built and
  tested on) with the build tools and the run-time libraries (Mesa, zenity,
  PulseAudio client, ffmpeg).
- One **Compose file** is used both by VS Code's dev container and from a terminal.
  `setup-host.sh` writes its `.env` from the host: display and X11 cookie, the render
  node's group, the sound socket, the user's ids and the RO folder.
- The container sees the checkout, one RO folder (`/ro`), a volume for BrowEdit's
  config, `/dev/dri`, the X11 socket and the sound socket. It runs as the host user's
  id, with passwordless `sudo` inside the container (as in the user's other dev
  containers), so packages can be added without rebuilding the image.
- The NVIDIA GPU is an **opt-in** second Compose file and dev container configuration,
  since it needs the NVIDIA container toolkit on the host.
- It builds into `build-container/`, apart from a host build in `build/`, since CMake
  caches absolute paths.

## Consequences

- One `docker compose` or "Reopen in Container" gives a working build and editor;
  the host needs only Docker.
- With sudo, anything running in the container can become root there. That root has
  Docker's default capabilities and the same mounts, so it can change the checkout and
  the RO folder, but nothing else of the host.
- The container is a wall around files, not around the desktop: X11 lets any client
  read other windows' input. Wayland-only isolation would need GLFW's Wayland backend
  (not tested yet).
- The CI job installs the same packages on the same Ubuntu, but doesn't use the image;
  if the two drift apart, the image is the one to fix.
