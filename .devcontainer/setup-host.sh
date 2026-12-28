#!/usr/bin/env bash
# Runs on the host before the container starts (the dev container's initializeCommand;
# run it by hand before `docker compose`). Writes .devcontainer/.env with what
# compose.yaml needs from this machine, and a copy of the X11 cookie for the display.
#
# The RO folder the container can see is BROWEDIT_RO_DIR: set it in your shell or edit
# it in .env once; later runs keep it.
set -euo pipefail

dir="$(cd "$(dirname "$0")" && pwd)"
env_file="$dir/.env"
cache="$dir/.cache"
mkdir -p "$cache"

# Keep the RO folder chosen before, unless the shell names another one.
ro_dir="${BROWEDIT_RO_DIR:-}"
if [ -z "$ro_dir" ] && [ -f "$env_file" ]; then
	ro_dir="$(sed -n 's/^BROWEDIT_RO_DIR=//p' "$env_file")"
fi
if [ -z "$ro_dir" ]; then
	ro_dir="$cache/ro"
	mkdir -p "$ro_dir"
	echo "setup-host: no RO folder set; the container gets an empty one ($ro_dir)." >&2
	echo "setup-host: set BROWEDIT_RO_DIR in $env_file to your RO client folder." >&2
fi
if [ ! -d "$ro_dir" ]; then
	echo "setup-host: BROWEDIT_RO_DIR is not a folder: $ro_dir" >&2
	exit 1
fi

# X11: the display's cookie, with the host name wildcarded ("ffff") so it's valid
# inside the container too. An empty file if there's no display.
xauth_file="$cache/Xauthority"
: > "$xauth_file"
if [ -n "${DISPLAY:-}" ] && command -v xauth > /dev/null; then
	xauth nlist "$DISPLAY" | sed -e 's/^..../ffff/' | xauth -f "$xauth_file" nmerge - || true
fi

# GPU: the group that owns the render node (it differs between systems).
render_gid=""
for node in /dev/dri/renderD*; do
	[ -e "$node" ] && render_gid="$(stat -c %g "$node")" && break
done
if [ -z "$render_gid" ]; then
	echo "setup-host: no /dev/dri render node; rendering will fall back to software." >&2
	render_gid="$(getent group video | cut -d: -f3)"
fi

# Sound: the PulseAudio (or PipeWire's PulseAudio) socket, if there is one.
pulse_socket="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/pulse/native"
[ -S "$pulse_socket" ] || pulse_socket=/dev/null

cat > "$env_file" <<EOF
# Written by .devcontainer/setup-host.sh; only BROWEDIT_RO_DIR is kept between runs.
BROWEDIT_RO_DIR=$ro_dir
HOST_UID=$(id -u)
HOST_GID=$(id -g)
DISPLAY=${DISPLAY:-:0}
XAUTH_FILE=$xauth_file
RENDER_GID=$render_gid
PULSE_SOCKET=$pulse_socket
EOF
echo "setup-host: wrote $env_file (RO folder: $ro_dir)"
