# 19. Remote commands

Date: 2026-12-28

## Status

Accepted

## Context

0.3 lets other programs drive a running editor (docs/RemoteCommands.md): end-to-end tests
in CI, scripts, and tools built on top, such as an AI assistant's bridge, which lives in
its own repository. It has to be safe to leave on, easy to debug, and it must not become
a second way of editing that behaves differently from the GUI.

## Decision

- **Transport:** a Unix socket, off unless the editor is started with `--remote`
  (`--remote-socket <path>` to choose where; default `$XDG_RUNTIME_DIR/browedit3/
  remote.sock`). Its folder is created owner-only (0700) and must belong to the user;
  the socket file is 0600. A socket left by a crashed editor is replaced; a live one is
  not. In the platform layer (`platform/LocalSocket.h`, ADR 0007); Windows reports "not
  available yet" (later: a local TCP port with a token, same messages).
- **Messages:** one JSON object per line each way. Request `{"id", "command", "args"}`;
  answer `{"id", "ok": true, "result"}` or `{"id", "ok": false, "error": {"layer",
  "message"}}`, where layer is `protocol`, `arguments` or `editor`. A connection may send
  many requests; each is answered in order.
- **Threads:** a thread accepts clients, one thread per client reads its lines; requests
  go into a queue that the main thread empties at the start of each frame
  (`remote::Server::poll`). Commands therefore never race the renderer or the GUI, and
  OpenGL calls (creating a map makes textures) are safe. A client waits for its answer.
- **Commands describe themselves:** each has a description and a JSON Schema of its
  arguments; `commands.list` returns them. The editor checks arguments against the
  schema before running a command (a subset of JSON Schema: type, properties, required,
  enum, minimum, maximum, items) and refuses unknown arguments, to catch misspellings.
- **Versions:** `editor.ping` returns `protocol` (now 1). Adding commands or optional
  arguments keeps it; changing or removing raises it.
- **Behaviour in one place:** commands that edit go through `Map::doAction` with the
  GUI's undo actions.
- **Logging:** every request and answer is printed and written to `remote.log` beside
  the socket, so any of them can be replayed with `tools/browedit-cmd --raw`.
- **Tests:** the registry and message format are unit tests; `tests/remote_e2e.py`
  starts the real editor under Xvfb with Mesa's software OpenGL and drives it, in CI.

## Consequences

- One editor per socket path: a second editor started with `--remote` and the same path
  refuses to listen (it still opens).
- A slow command (loading a map, the lightmapper) holds the frame, as it does from the
  GUI; the client waits.
- Clients can be generic: they learn the commands from the editor.
- Windows builds compile the feature but can't use it yet.
