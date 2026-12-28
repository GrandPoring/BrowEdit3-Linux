#!/usr/bin/env python3
"""End-to-end test of remote commands: starts the real editor with --remote, drives it
over the socket, and closes it. Needs a display (CI: Xvfb with Mesa) and no game data.

  python3 tests/remote_e2e.py build/browedit3

The editor runs in a temporary folder holding a link to the repository's data/, so no
config.json of yours is read or written.
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = []


def check(condition, what):
    print(("ok    " if condition else "FAIL  ") + what)
    if not condition:
        failures.append(what)


class Editor:
    def __init__(self, path):
        self.path = path
        self.next_id = 1

    def raw(self, line, timeout=120):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(timeout)
            s.connect(self.path)
            s.sendall(line.encode() + b"\n")
            data = b""
            while not data.endswith(b"\n"):
                chunk = s.recv(65536)
                if not chunk:
                    break
                data += chunk
        return json.loads(data)

    def call(self, command, **args):
        self.next_id += 1
        answer = self.raw(json.dumps({"id": self.next_id, "command": command, "args": args}))
        assert answer["id"] == self.next_id, answer
        return answer


def main():
    binary = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "build", "browedit3"))
    with tempfile.TemporaryDirectory(prefix="browedit-e2e-") as work:
        os.symlink(os.path.join(REPO, "data"), os.path.join(work, "data"))
        sock = os.path.join(work, "run", "remote.sock")
        log = open(os.path.join(work, "editor.log"), "w")
        editor_process = subprocess.Popen([binary, "--remote", "--remote-socket", sock], cwd=work,
                                          stdout=log, stderr=subprocess.STDOUT)
        try:
            for _ in range(600):
                if os.path.exists(sock) or editor_process.poll() is not None:
                    break
                time.sleep(0.1)
            check(os.path.exists(sock), "the editor opens its socket")
            if not os.path.exists(sock):
                raise SystemExit
            check(oct(os.stat(sock).st_mode & 0o777) == oct(0o600), "the socket is owner-only")
            check(oct(os.stat(os.path.dirname(sock)).st_mode & 0o777) == oct(0o700), "its folder is owner-only")

            editor = Editor(sock)
            ping = editor.call("editor.ping")
            check(ping["ok"] and ping["result"]["protocol"] == 1, "editor.ping answers with protocol 1")

            names = [c["name"] for c in editor.call("commands.list")["result"]["commands"]]
            check({"editor.ping", "commands.list", "map.info", "map.new", "editor.quit"} <= set(names),
                  "commands.list lists the commands")

            info = editor.call("map.info")
            check(not info["ok"] and info["error"]["layer"] == "editor", "map.info without a map: an editor error")

            bad = editor.raw("this is not json")
            check(not bad["ok"] and bad["error"]["layer"] == "protocol", "bad JSON: a protocol error")
            bad = editor.call("map.new", name="x", width="40", height=40)
            check(not bad["ok"] and bad["error"]["layer"] == "arguments", "wrong argument type: an arguments error")

            made = editor.call("map.new", name="e2e_test", width=40, height=30)
            check(made["ok"], "map.new creates a map")
            info = editor.call("map.info")
            check(info["ok"] and info["result"]["ground"] == {"width": 40, "height": 30}, "map.info: 40 x 30 ground tiles")
            check(info["ok"] and info["result"]["cells"] == {"width": 80, "height": 60}, "map.info: 80 x 60 walkability cells")
            check(info["ok"] and info["result"]["open_maps"] == ["data\\e2e_test.rsw"], "map.info lists the open map")

            # Several clients at once, each answered.
            answers = []
            sockets = []
            for i in range(5):
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.settimeout(60)
                s.connect(sock)
                s.sendall(json.dumps({"id": 100 + i, "command": "editor.ping"}).encode() + b"\n")
                sockets.append(s)
            for s in sockets:
                answers.append(json.loads(s.makefile().readline()))
                s.close()
            check(sorted(a["id"] for a in answers) == [100, 101, 102, 103, 104], "five clients at once are all answered")

            refused = editor.call("editor.quit")
            check(not refused["ok"], "editor.quit refuses with unsaved changes")
            check(editor.call("editor.quit", discard_changes=True)["ok"], "editor.quit with discard_changes")
            try:
                code = editor_process.wait(timeout=60)
            except subprocess.TimeoutExpired:
                code = None
            check(code == 0, "the editor exits cleanly")
            check(not os.path.exists(sock), "the socket file is removed on exit")
        finally:
            if editor_process.poll() is None:
                editor_process.kill()
                editor_process.wait()
            log.close()
            if failures:
                print("\n--- editor output ---")
                print(open(os.path.join(work, "editor.log"), errors="replace").read()[-6000:])

    if failures:
        print(f"\n{len(failures)} failed")
        sys.exit(1)
    print("\nall passed")


if __name__ == "__main__":
    main()
