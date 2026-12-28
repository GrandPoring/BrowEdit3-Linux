# Building and running BrowEdit3 in a container

An Ubuntu 24.04 container with everything needed to build, test and run the Linux
version, so nothing has to be installed on the host but Docker. Why, and what it can
reach: [ADR 0015](../docs/adr/0015-dev-container.md).

## What the container can reach

- the checkout, at `/workspaces/BrowEdit3-Linux`;
- one RO client folder, at `/ro` (read and write, since BrowEdit saves maps there);
- its own volume for BrowEdit's `config.json` and `imgui.ini`;
- the GPU (`/dev/dri`, and the NVIDIA GPU in the NVIDIA configuration);
- the X11 display and the PulseAudio/PipeWire sound socket.

It runs as your user id, as `ubuntu`, who has `sudo` without a password (for
`sudo apt install` while working). Root there is an ordinary container root: it can't
reach more of the host than the list above. It does have network access (VS Code
installs its server through it).

X11 is no strong wall: a program on the display can read other windows' input. The
container keeps BrowEdit away from your files, not from your desktop session.

## Set up once

On the host, you need Docker with Compose and, for the NVIDIA GPU, the NVIDIA
container toolkit. Choose the RO folder BrowEdit may see:

```sh
BROWEDIT_RO_DIR=/path/to/your/ro-client .devcontainer/setup-host.sh
```

This writes `.devcontainer/.env`. It remembers the folder, so later runs don't need
the variable; to change it, edit `BROWEDIT_RO_DIR` in `.env`. Without it, the container
gets an empty folder.

## With VS Code

Install the Dev Containers extension, then "Dev Containers: Reopen in Container" and
choose one of the two configurations:

- **BrowEdit3 (Mesa)**: renders on an Intel or AMD GPU.
- **BrowEdit3 (NVIDIA)**: renders on the NVIDIA GPU (PRIME offload). The GPU
  lightmapper needs this one on laptops whose Intel driver lacks
  `GL_ARB_bindless_texture`.

The container runs `setup-host.sh` itself each time it starts. In its terminal:

```sh
.devcontainer/browedit.sh test   # build into build-container/, run the tests
.devcontainer/browedit.sh run    # build, then start the editor
```

## From a terminal

```sh
.devcontainer/setup-host.sh
cd .devcontainer
docker compose run --rm browedit .devcontainer/browedit.sh test
docker compose run --rm browedit .devcontainer/browedit.sh run
```

For the NVIDIA GPU, add both compose files:
`docker compose -f compose.yaml -f compose.nvidia.yaml run --rm browedit .devcontainer/browedit.sh run`.

## First start of the editor

In the configuration window, choose `/ro` as the RO folder, and its GRFs (in `/ro`)
in the order the client loads them. The `Using renderer` line in the terminal says
which GPU it's using; `glxinfo -B` in the container says the same without starting
BrowEdit.

## When something doesn't work

- `cannot open display`: run `setup-host.sh` again (the X11 cookie changes with each
  login), then restart the container.
- `llvmpipe` as the renderer: the container can't use the GPU. Check that
  `/dev/dri` exists on the host.
- No sound: `setup-host.sh` found no sound socket under `$XDG_RUNTIME_DIR/pulse/`.
- A file dialog that stays blank (shows what was behind it): GTK's GPU renderer.
  `compose.yaml` sets `GSK_RENDERER=cairo` for this; check it's in the container's
  environment (`env | grep GSK`). The dialogs are dark through
  `ADW_DEBUG_COLOR_SCHEME=prefer-dark`; set it to `prefer-light` for light ones.
