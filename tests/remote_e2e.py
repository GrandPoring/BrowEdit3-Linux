#!/usr/bin/env python3
"""End-to-end test of remote commands: starts the real editor with --remote, drives it
over the socket, and closes it. Needs a display (CI: Xvfb with Mesa) and no game data.

  python3 tests/remote_e2e.py build/browedit3

The editor runs in a temporary folder holding a link to the repository's data/, so no
config.json of yours is read or written.

With real game data: BROWEDIT_TEST_GRF=<one or more GRFs, separated by :> also opens
prontera and checks reading it. BROWEDIT_E2E_SHOTS=<folder> keeps the screenshots.
"""
import base64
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


def image(answer, name):
    """The screenshot's bytes, kept in BROWEDIT_E2E_SHOTS if set."""
    data = base64.b64decode(answer["result"]["data"])
    shots = os.environ.get("BROWEDIT_E2E_SHOTS")
    if shots:
        os.makedirs(shots, exist_ok=True)
        with open(os.path.join(shots, name), "wb") as f:
            f.write(data)
    return data


def look_at_new_map(editor):
    objects = editor.call("objects.list")
    check(objects["ok"] and objects["result"]["total"] == 0, "objects.list: a new map has no objects")

    view = editor.call("view.look_at", x=40, y=30, distance=300, pitch=60, yaw=30)
    check(view["ok"], "view.look_at a cell")
    view = editor.call("view.get")["result"]
    check(abs(view["x"] - 40) < 0.01 and abs(view["y"] - 30) < 0.01 and view["pitch"] == 60 and view["yaw"] == 30,
          "view.get: where view.look_at pointed")

    shot = editor.call("view.screenshot", width=320, height=200)
    check(shot["ok"], "view.screenshot")
    if shot["ok"]:
        data = image(shot, "new_map.jpg")
        check(data[:3] == b"\xff\xd8\xff", "view.screenshot: a JPEG by default")
    shot = editor.call("view.screenshot", width=320, height=200, format="png")
    if shot["ok"]:
        data = image(shot, "new_map.png")
        size = (int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big"))
        check(data[:8] == b"\x89PNG\r\n\x1a\n" and size == (320, 200), "view.screenshot: a 320 x 200 PNG")
    else:
        check(False, "view.screenshot as PNG")

    found = editor.call("models.find", query="anything")
    check(found["ok"] and found["result"]["total"] == 0, "models.find without game data: nothing")
    wrong = editor.call("objects.get", id=0)
    check(not wrong["ok"] and wrong["error"]["layer"] == "editor", "objects.get of a missing id: an editor error")


def real_map(editor):
    maps = editor.call("map.list", filter="prontera")
    check(maps["ok"] and "prontera" in maps["result"]["maps"], "map.list finds prontera in the GRFs")
    opened = editor.call("map.open", name="prontera", )
    check(opened["ok"] and opened["result"]["cells"] == {"width": 312, "height": 392}, "map.open prontera: 312 x 392 cells")
    if not opened["ok"]:
        print(opened)
        return
    info = editor.call("map.info")["result"]
    check(info["name"] == "data\\prontera.rsw" and info["objects"]["models"] > 100, "map.info: prontera, with its models")

    models = editor.call("objects.list", type="model", limit=5)["result"]
    check(models["total"] == info["objects"]["models"] and len(models["objects"]) == 5, "objects.list: models, limited")
    first = models["objects"][0]
    details = editor.call("objects.get", id=first["id"])["result"]
    check(details["model"] == first["model"] and "rotation" in details and "properties" in details, "objects.get: one model's details")
    inside = all(0 <= o["position"]["x"] < 312 and 0 <= o["position"]["y"] < 392
                 for o in editor.call("objects.list", type="model", limit=100000)["result"]["objects"])
    check(inside, "every model's position is a cell on the map")
    area = editor.call("objects.list", area={"x1": 140, "y1": 170, "x2": 170, "y2": 210}, limit=100000)["result"]
    check(all(140 <= o["position"]["x"] <= 170 and 170 <= o["position"]["y"] <= 210 for o in area["objects"]),
          "objects.list by area: only objects inside")

    used = editor.call("models.find", map="prontera", limit=5)
    check(used["ok"] and used["result"]["total"] > 10, "models.find: models prontera uses, from tags.json")
    textures = editor.call("textures.find", map="prontera")
    check(textures["ok"] and textures["result"]["total"] > 5, "textures.find: textures prontera uses")

    # The fountain model sits in the middle of the cells prontera.gat blocks around it
    # (155 to 156, 203 to 204); @warp prontera 156 191 is the open square south of it.
    fountain = [o for o in editor.call("objects.list", type="model", name="분수대")["result"]["objects"]
                if o["model"].endswith("프론테라\\분수대.rsm")]
    check(len(fountain) == 1 and abs(fountain[0]["position"]["x"] - 155.5) < 0.6
          and abs(fountain[0]["position"]["y"] - 203.5) < 0.6, "prontera's fountain model is at cell 155.5, 203.5")
    if fountain:
        editor.call("view.look_at", object=fountain[0]["id"], distance=400, pitch=55, yaw=0)
    shot = editor.call("view.screenshot")
    check(shot["ok"] and len(image(shot, "prontera.jpg")) > 20000, "view.screenshot of prontera")
    editor.call("view.look_at", x=156, y=196, distance=1700, top_down=True)
    shot = editor.call("view.screenshot", width=800, height=1000)
    check(shot["ok"] and len(image(shot, "prontera_top.jpg")) > 20000, "view.screenshot top-down")


def main():
    binary = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "build", "browedit3"))
    with tempfile.TemporaryDirectory(prefix="browedit-e2e-") as work:
        os.symlink(os.path.join(REPO, "data"), os.path.join(work, "data"))
        grfs = [g for g in os.environ.get("BROWEDIT_TEST_GRF", "").split(":") if g]
        if grfs:
            # The editor's path form: backslashes, the RO folder ending in one.
            ro = os.path.dirname(os.path.abspath(grfs[0]))
            with open(os.path.join(work, "config.json"), "w") as f:
                json.dump({"ropath": ro.replace("/", "\\") + "\\",
                           "grfs": [os.path.abspath(g).replace("/", "\\") for g in grfs]}, f)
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
            check({"editor.ping", "commands.list", "map.info", "map.new", "map.open", "map.list", "objects.list",
                   "objects.get", "models.find", "textures.find", "view.get", "view.look_at", "view.screenshot",
                   "editor.quit"} <= set(names),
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

            look_at_new_map(editor)

            # Closing maps: a second one, then everything but the active one.
            check(editor.call("map.new", name="e2e_second", width=20, height=20)["ok"], "map.new a second map")
            info = editor.call("map.info")["result"]
            check(info["name"] == "data\\e2e_second.rsw" and len(info["open_maps"]) == 2, "the new map is active, two open")
            refused = editor.call("map.close", others=True)
            check(not refused["ok"] and refused["error"]["layer"] == "editor", "map.close refuses unsaved changes")
            closed = editor.call("map.close", others=True, discard_changes=True)
            check(closed["ok"] and closed["result"]["closed"] == ["data\\e2e_test.rsw"], "map.close others: the first map")
            info = editor.call("map.info")["result"]
            check(info["open_maps"] == ["data\\e2e_second.rsw"], "map.info: only the active map is left")
            check(not editor.call("map.close", name="e2e_test")["ok"], "map.close of a map that isn't open: an error")
            editor.call("map.close", discard_changes=True)
            check(not editor.call("map.info")["ok"], "map.close of the active map: no map left")
            check(editor.call("map.new", name="e2e_test", width=40, height=30)["ok"], "the closed map's name can be used again")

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

            missing = editor.call("map.open", name="no_such_map_here")
            check(not missing["ok"] and missing["error"]["layer"] == "editor", "map.open of a missing map: an editor error")
            if grfs:
                real_map(editor)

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
