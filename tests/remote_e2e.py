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
import struct
import zlib
import os
import shutil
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
    shot = editor.call("view.screenshot", width=320, height=200, effects_frames=30)
    check(shot["ok"], "view.screenshot after letting the effects run half a second")
    shot = editor.call("view.screenshot", width=320, height=200, format="png")
    if shot["ok"]:
        data = image(shot, "new_map.png")
        size = (int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big"))
        check(data[:8] == b"\x89PNG\r\n\x1a\n" and size == (320, 200), "view.screenshot: a 320 x 200 PNG")
    else:
        check(False, "view.screenshot as PNG")

    found = editor.call("models.find", query="anything")
    check(found["ok"] and found["result"]["total"] == 0, "models.find without game data: nothing")
    torches = editor.call("effects.find", query="torch")
    check(torches["ok"] and any(e["effect_id"] == 47 and e["name"] == "EF_TORCH" for e in torches["result"]["effects"]),
          "effects.find: the torch, from the editor's own effect list")
    native = editor.call("effects.find", query="smoke", native=True)["result"]["effects"]
    check(all(e["shown"] in ("native", "emitter") for e in native), "effects.find native: only effects the editor draws")
    emitter = editor.call("effects.find", query="974")["result"]["effects"]
    check(any(e["effect_id"] == 974 and e["shown"] == "emitter" for e in emitter), "effects.find: particle emitters are the editor's own")
    missing = editor.call("effects.used", map="no_such_map")
    check(not missing["ok"] and missing["error"]["layer"] == "editor", "effects.used of a missing map: an editor error")
    wrong = editor.call("objects.get", id=0)
    check(not wrong["ok"] and wrong["error"]["layer"] == "editor", "objects.get of a missing id: an editor error")


def png_rgb(data):
    """A PNG's pixels as rows of (r, g, b): 8-bit RGB or RGBA, as the editor writes them."""
    width, height, depth, kind = struct.unpack(">IIBB", data[16:26])
    assert depth == 8 and kind in (2, 6), "an 8-bit RGB or RGBA PNG"
    n = 3 if kind == 2 else 4
    raw, at = b"", 8
    while at < len(data):
        length, tag = struct.unpack(">I4s", data[at:at + 8])
        if tag == b"IDAT":
            raw += data[at + 8:at + 8 + length]
        at += 12 + length
    raw = zlib.decompress(raw)
    stride, rows, previous = width * n, [], bytearray(width * n)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - n] if i >= n else 0
            b = previous[i]
            c = previous[i - n] if i >= n else 0
            if kind == 1: line[i] = (line[i] + a) & 255
            elif kind == 2: line[i] = (line[i] + b) & 255
            elif kind == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([tuple(line[x * n:x * n + 3]) for x in range(width)])
        previous = line
    return rows


def colour_centres(rows, x1=0, x2=None):
    """Where the red, green and blue parts of a picture are: their mean (x, y), or None."""
    sums = {"red": [0, 0, 0], "green": [0, 0, 0], "blue": [0, 0, 0]}
    for y, row in enumerate(rows):
        for x, (r, g, b) in enumerate(row[x1:x2]):
            top = max(r, g, b)
            if top < 60:
                continue
            name = "red" if r == top else "green" if g == top else "blue"
            if sorted((r, g, b))[1] > top * 0.5:
                continue  # not a clear colour
            sums[name][0] += x
            sums[name][1] += y
            sums[name][2] += 1
    return {k: (v[0] / v[2], v[1] / v[2]) if v[2] > 20 else None for k, v in sums.items()}


def asymmetric_model(ro, post=20):
    """A test model that isn't symmetric, written into the RO folder: a white slab with a
    red post at its south-east corner, a green post at the north-west and a low blue block
    at the south-west. RSM 1.4, one mesh; the model's space is x east, y down, z north."""
    folder = os.path.join(ro, "data", "texture", "e2e")
    os.makedirs(folder, exist_ok=True)
    pixels = bytes([0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255])  # red, green, blue, white (BGR)
    with open(os.path.join(folder, "colours.bmp"), "wb") as f:
        f.write(struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54)
                + struct.pack("<IiiHHIIiiII", 40, 4, 1, 1, 24, 0, len(pixels), 2835, 2835, 0, 0) + pixels)
    verts, faces = [], []

    def box(x1, x2, y1, y2, top, colour):  # x east, y north, z up
        base = len(verts)
        for z in (0, top):
            for y in (y1, y2):
                for x in (x1, x2):
                    verts.append((x, -z, y))
        for a, b, c, d in ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)):
            faces.append((base + a, base + b, base + c, colour))
            faces.append((base + a, base + c, base + d, colour))
    box(-10, 10, -10, 10, 2, 3)
    box(6, 10, -10, -6, post, 0)
    box(-10, -6, 6, 10, 20, 1)
    box(-10, -6, -10, -6, 7, 2)
    name40 = lambda s: s.encode() + b"\0" * (40 - len(s))
    b = bytearray(b"GRSM" + bytes([1, 4]) + struct.pack("<ii", 0, 2) + bytes([255]) + bytes(16))
    b += struct.pack("<i", 1) + name40("e2e\\colours.bmp") + name40("asym") + struct.pack("<i", 1)
    b += name40("asym") + name40("") + struct.pack("<ii", 1, 0)
    b += struct.pack("<9f", 1, 0, 0, 0, 1, 0, 0, 0, 1) + struct.pack("<3f", 0, 0, 0) + struct.pack("<3f", 0, 0, 0)
    b += struct.pack("<f3f3f", 0, 0, 1, 0, 1, 1, 1)
    b += struct.pack("<i", len(verts)) + b"".join(struct.pack("<3f", *v) for v in verts)
    b += struct.pack("<i", 4) + b"".join(struct.pack("<I2f", 0xFFFFFFFF, (i + 0.5) / 4, 0.5) for i in range(4))
    b += struct.pack("<i", len(faces)) + b"".join(struct.pack("<3h3hhhii", a, c, d, t, t, t, 0, 0, 1, 1) for a, c, d, t in faces)
    b += struct.pack("<iii", 0, 0, 0)
    folder = os.path.join(ro, "data", "model", "e2e")
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, "asym.rsm"), "wb") as f:
        f.write(b)
    return "e2e\\asym.rsm"


def near(a, b, tolerance=0.02):
    return abs(a - b) <= tolerance


def edit_objects(editor, ro):
    """Adding, changing, deleting, undo and redo, saving and loading back (no game data)."""
    light = editor.call("objects.add_light", x=10, y=12, range=50)
    check(light["ok"] and light["result"]["type"] == "light", "objects.add_light")
    if not light["ok"]:
        print(light)
        return
    lid = light["result"]["id"]
    check(near(light["result"]["position"]["height"], 15), "a light goes 15 above the ground by default")
    effect = editor.call("objects.add_effect", effect_id=974, x=20, y=20, loop=2,
                         emitter={"texture": "effect\\smoke3.bmp", "rate": [2, 4], "color": [1, 0.5, 0.25, 1], "gravity": [0, -2, 0]})
    check(effect["ok"] and effect["result"]["effect_id"] == 974, "objects.add_effect (an emitter, with settings)")
    eid = effect["result"]["id"]
    emitter = editor.call("objects.get", id=eid)["result"]["emitter"]
    check(emitter["texture"] == "effect\\smoke3.bmp" and emitter["rate"] == [2, 4] and near(emitter["color"][1], 0.5)
          and emitter["maxcount"] == 30, "objects.get: the emitter's settings, the rest the defaults")
    refused = editor.call("objects.add_effect", effect_id=47, x=20, y=20, emitter={"rate": [1, 2]})
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "emitter settings only for an emitter (974)")
    refused = editor.call("objects.add_effect", effect_id=974, x=20, y=20, emitter={"wings": 2})
    check(not refused["ok"] and "not an emitter setting" in refused["error"]["message"], "an unknown emitter setting: refused")
    changed = editor.call("objects.set", id=eid, properties={"emitter": {"speed": 2, "size": [4, 6]}})
    check(changed["ok"] and near(editor.call("objects.get", id=eid)["result"]["emitter"]["speed"], 2), "objects.set: emitter settings")
    editor.call("edit.undo")
    check(near(editor.call("objects.get", id=eid)["result"]["emitter"]["speed"], 0.5), "edit.undo puts the emitter back")
    editor.call("edit.redo")
    missing = editor.call("objects.add_model", model="nothing\\here.rsm", x=5, y=5)
    check(not missing["ok"] and missing["error"]["layer"] == "editor", "objects.add_model of a missing model: an editor error")
    missing = editor.call("objects.add_sound", sound="nothing.wav", x=5, y=5)
    check(not missing["ok"] and missing["error"]["layer"] == "editor", "objects.add_sound of a missing sound: an editor error")
    check(editor.call("objects.list")["result"]["total"] == 2, "objects.list: the two new objects")

    moved = editor.call("objects.move", id=lid, to={"x": 30, "y": 25})["result"]["objects"][0]["position"]
    check(near(moved["x"], 30) and near(moved["y"], 25) and near(moved["height"], 15), "objects.move to a cell keeps the height above ground")
    both = editor.call("objects.move", ids=[lid, eid], by={"x": -5})["result"]["objects"]
    check(near(both[0]["position"]["x"], 25) and near(both[1]["position"]["x"], 15), "objects.move by an offset, two objects")
    refused = editor.call("objects.move", ids=[lid, eid], to={"x": 1})
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "objects.move to: one object only")
    refused = editor.call("objects.rotate", id=lid, to={"y": 90})
    check(not refused["ok"] and "only models" in refused["error"]["message"], "objects.rotate refuses a light (its file keeps no rotation)")
    refused = editor.call("objects.scale", id=eid, uniform=2)
    check(not refused["ok"] and refused["error"]["layer"] == "editor", "objects.scale refuses an effect")
    changed = editor.call("objects.set", id=lid, properties={"color": {"r": 0.5}, "range": 80, "name": "lamp"})
    check(changed["ok"], "objects.set: colour, range, name")
    details = editor.call("objects.get", id=lid)["result"]
    check(details["name"] == "lights\\lamp" and near(details["properties"]["range"], 80)
          and near(details["properties"]["color"][0], 0.5), "objects.get: the light as changed")
    bad = editor.call("objects.set", id=lid, properties={"range": 10, "wings": 2})
    check(not bad["ok"] and bad["error"]["layer"] == "arguments", "objects.set of an unknown property: an arguments error")
    check(near(editor.call("objects.get", id=lid)["result"]["properties"]["range"], 80), "a refused objects.set changes nothing")

    history = editor.call("edit.history")["result"]
    check(len(history["undo"]) >= 5 and all(h.startswith("remote:") for h in history["undo"][:5]),
          "edit.history: one labelled step per command")
    editor.call("edit.undo")
    details = editor.call("objects.get", id=lid)["result"]
    check(near(details["properties"]["range"], 50) and details["name"] == "lights\\light", "edit.undo puts the properties back")
    editor.call("edit.redo")
    check(near(editor.call("objects.get", id=lid)["result"]["properties"]["range"], 80), "edit.redo applies them again")
    editor.call("objects.delete", id=eid)
    check(editor.call("objects.list")["result"]["total"] == 1, "objects.delete")
    editor.call("edit.undo")
    check(editor.call("objects.list")["result"]["total"] == 2, "edit.undo brings a deleted object back")
    by_name = editor.call("objects.get", name="lamp")
    check(by_name["ok"] and by_name["result"]["name"] == "lights\\lamp", "objects.get by a name alone")
    gone = editor.call("objects.delete", names=["lights\\lamp"])
    check(gone["ok"] and gone["result"]["deleted"] == ["lights\\lamp"] and gone["result"]["objects"][0]["type"] == "light"
          and "id" not in gone["result"]["objects"][0], "objects.delete by name, answering with what it removed")
    editor.call("edit.undo")
    missing = editor.call("objects.move", names=["no_such_lamp"], by={"x": 1})
    check(not missing["ok"] and missing["error"]["layer"] == "editor", "objects.move of a missing name: an editor error")
    twice = editor.call("objects.delete", ids=[lid], names=["lamp"])
    check(not twice["ok"] and twice["error"]["layer"] == "arguments", "objects.delete takes ids or names, not both")

    saved = editor.call("map.save", **{"as": "e2e_saved"})
    check(saved["ok"], "map.save as a new name")
    files = [os.path.join(ro, "data", "e2e_saved" + e) for e in (".rsw", ".gnd", ".gat")]
    check(all(os.path.exists(f) for f in files), "map.save wrote the .rsw, .gnd and .gat into the RO folder")
    info = editor.call("map.info")["result"]
    check(info["name"] == "data\\e2e_saved.rsw" and not info["changed"], "the map has its new name, nothing unsaved")
    again = editor.call("map.save", **{"as": "e2e_saved"})
    check(not again["ok"] and again["error"]["layer"] == "editor", "map.save as an existing name needs overwrite")

    editor.call("map.close")
    reopened = editor.call("map.open", name="e2e_saved")
    check(reopened["ok"] and reopened["result"]["objects"]["lights"] == 1 and reopened["result"]["objects"]["effects"] == 1,
          "the saved map opens again with its light and effect")
    objects = {o["type"]: o for o in editor.call("objects.list")["result"]["objects"]}
    light = editor.call("objects.get", id=objects["light"]["id"])["result"]
    kept = (near(light["position"]["x"], 25) and near(light["position"]["y"], 25) and near(light["position"]["height"], 15)
            and near(light["properties"]["range"], 80) and near(light["properties"]["color"][0], 0.5))
    check(kept, "the light kept its place and properties")
    if not kept:
        print(json.dumps({k: light[k] for k in ("position", "rotation", "scale")}), light["properties"]["range"])
    effect = editor.call("objects.get", id=objects["effect"]["id"])["result"]
    check(near(effect["position"]["x"], 15) and near(effect["properties"]["loop"], 2), "the effect kept its place and loop")
    emitter = effect.get("emitter", {})
    check(emitter.get("texture") == "effect\\smoke3.bmp" and near(emitter.get("speed", 0), 2) and emitter.get("size") == [4, 6]
          and near(emitter.get("color", [0, 0])[1], 0.5, 0.01), "the emitter's settings came back from the map's effect .lub")
    editor.call("map.close")


def ground_and_light(editor, ro, grfs):
    """Heights, textures, walkability, water and light on a new map, saved and loaded back."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_ground", width=8, height=8)
    hill = editor.call("ground.heights", operation="raise", circle={"x": 8, "y": 8, "radius": 6, "falloff": 1}, amount=20)
    check(hill["ok"] and near(hill["result"]["highest"], 20, 1), "ground.heights raises a hill")
    top = editor.call("ground.at", x=8, y=8)["result"]
    check(top["ground_height"] > 15, "ground.at: the hill's top is high")
    flat = editor.call("ground.heights", operation="flatten", area={"x1": 0, "y1": 8, "x2": 15, "y2": 15}, height=5)
    check(flat["ok"] and near(editor.call("ground.at", x=4, y=12)["result"]["ground_height"], 5), "ground.heights flattens to a height")
    refused = editor.call("ground.heights", operation="raise", all=True)
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "ground.heights raise needs an amount")
    two = editor.call("ground.heights", operation="smooth", all=True, area={"x1": 0, "y1": 0, "x2": 1, "y2": 1})
    check(not two["ok"] and two["error"]["layer"] == "arguments", "ground.heights takes one region")

    walk = editor.call("walk.from_ground")
    check(walk["ok"] and walk["result"]["cells"] == 256, "walk.from_ground over the whole map")
    cell = editor.call("ground.at", x=4, y=12)["result"]
    check(cell["walk"] == "walkable" and near(cell["walk_height"], 5), "walkability follows the flat ground")
    side = editor.call("ground.at", x=8, y=4)["result"]
    check(near(side["walk_height"], side["ground_height"], 0.5), "walkability heights follow a slope")
    rows = editor.call("walk.get", area={"x1": 0, "y1": 10, "x2": 5, "y2": 13})["result"]
    check(len(rows["rows"]) == 4 and all(len(r) == 6 for r in rows["rows"]) and set("".join(rows["rows"])) == {"."},
          "walk.get: rows of cells, walkable flat ground as dots")
    blocked = editor.call("walk.set", type="blocked", area={"x1": 0, "y1": 0, "x2": 1, "y2": 1})
    check(blocked["ok"] and blocked["result"]["cells"] == 4 and editor.call("ground.at", x=1, y=1)["result"]["walk"] == "blocked",
          "walk.set blocks cells")
    corner = editor.call("walk.get", area={"x1": 0, "y1": 0, "x2": 2, "y2": 2})["result"]
    check(corner["rows"] == ["...", "##.", "##."] and corner["types"] == {"blocked": 4, "walkable": 5}, "walk.get: north first, blocked as #")
    whole = editor.call("walk.get")["result"]
    check(len(whole["rows"]) == 16 and sum(whole["types"].values()) == 256, "walk.get of the whole map")
    again = editor.call("walk.from_ground")
    check(again["ok"] and again["result"]["kept"] == 4 and again["result"]["cells"] == 252
          and editor.call("ground.at", x=1, y=1)["result"]["walk"] == "blocked", "walk.from_ground keeps the cells set by hand")
    editor.call("edit.undo")
    forced = editor.call("walk.from_ground", overwrite=True)
    check(forced["ok"] and forced["result"]["overwritten"] == 4 and editor.call("ground.at", x=1, y=1)["result"]["walk"] == "walkable",
          "walk.from_ground overwrite: true works them out too")
    check(editor.call("walk.from_ground")["result"]["kept"] == 0, "and forgets they were set by hand")
    editor.call("edit.undo")
    editor.call("edit.undo")
    check(editor.call("walk.from_ground")["result"]["kept"] == 4 and editor.call("ground.at", x=1, y=1)["result"]["walk"] == "blocked",
          "edit.undo brings the marks back")

    heights = editor.call("ground.heights_get", area={"x1": 0, "y1": 10, "x2": 5, "y2": 13})
    check(heights["ok"] and len(heights["result"]["rows"]) == 4 and all(len(r) == 6 for r in heights["result"]["rows"])
          and all(near(h, 5) for r in heights["result"]["rows"] for h in r), "ground.heights_get: the flattened area, rows of heights")
    hill = editor.call("ground.heights_get", area={"x1": 0, "y1": 0, "x2": 15, "y2": 15}, step=4)["result"]
    check(hill["xs"] == [0, 4, 8, 12, 15] and hill["ys"] == [15, 11, 7, 3, 0] and hill["highest"] == max(map(max, hill["rows"]))
          and near(hill["rows"][3][2], editor.call("ground.at", x=8, y=3)["result"]["ground_height"]),
          "ground.heights_get step: every 4th cell and the edges, as ground.at gives them")
    shot = editor.call("view.screenshot", width=320, height=200, walk=True, models=False)
    check(shot["ok"], "view.screenshot with walkability drawn")

    before = len(editor.call("edit.history", limit=100)["result"]["undo"])
    batch = editor.call("batch", label="two lights", commands=[
        {"command": "objects.add_light", "args": {"x": 3, "y": 3}},
        {"command": "objects_add_light", "args": {"x": 5, "y": 5, "range": 30}}])
    check(batch["ok"] and len(batch["result"]["results"]) == 2, "batch runs commands, by command or tool name")
    history = editor.call("edit.history", limit=100)["result"]["undo"]
    check(len(history) == before + 1 and history[0] == "remote: two lights", "batch is one undo step")
    lights = editor.call("objects.list", type="light")["result"]["total"]
    failed = editor.call("batch", commands=[
        {"command": "objects.add_light", "args": {"x": 7, "y": 7}},
        {"command": "objects.move", "args": {"id": 9999, "to": {"x": 1, "y": 1}}}])
    check(not failed["ok"] and "commands[1]" in failed["error"]["message"] and failed["error"]["layer"] == "editor",
          "a failing batch says which command failed")
    check(editor.call("objects.list", type="light")["result"]["total"] == lights, "a failing batch takes back what it did")
    check(len(editor.call("edit.history", limit=100)["result"]["undo"]) == before + 1, "a failing batch leaves no undo step")
    refused = editor.call("batch", commands=[{"command": "map.save"}])
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "batch refuses map commands")
    editor.call("edit.undo")
    check(editor.call("objects.list", type="light")["result"]["total"] == lights - 2, "undoing a batch takes all of it back")

    water = editor.call("water.set", level=2, type=1)
    check(water["ok"] and near(water["result"]["zones"][0]["level"], 2), "water.set: the level")
    light = editor.call("light.set", longitude=120, latitude=60, diffuse={"r": 1, "g": 0.9, "b": 0.8})
    check(light["ok"] and light["result"]["longitude"] == 120 and near(light["result"]["diffuse"]["b"], 0.8), "light.set")
    undone = editor.call("edit.undo")
    check(editor.call("light.get")["result"]["longitude"] == 45, "edit.undo puts the light back")
    editor.call("edit.redo")

    if grfs:
        textures = editor.call("textures.find", map="prontera", limit=5)["result"]["textures"]
        check(len(textures) > 0, "textures.find by map")
        painted = editor.call("ground.paint", texture=textures[0], all=True, scale=4)
        check(painted["ok"] and painted["result"]["tiles"] == 64, "ground.paint the whole map")
        used = editor.call("ground.textures")["result"]["textures"]
        check(any(t["texture"] == textures[0] and t["tiles"] == 64 for t in used), "ground.textures counts the painted tiles")
    missing = editor.call("ground.paint", texture="no\\such.bmp", all=True)
    check(not missing["ok"] and missing["error"]["layer"] == "editor", "ground.paint of a missing texture: an editor error")

    baked = editor.call("light.bake", quality=1)
    check(baked["ok"], "light.bake starts")
    status = {}
    for _ in range(300):
        status = editor.call("light.status")["result"]
        if not status["running"]:
            break
        time.sleep(0.5)
    check(not status.get("running", True), "light.bake finishes")
    check(editor.call("edit.history", limit=1)["result"]["undo"][0] == "Changed Lightmap", "the bake is one undo step")

    editor.call("map.save", **{"as": "e2e_ground"})
    editor.call("map.close")
    editor.call("map.open", name="e2e_ground")
    again = editor.call("ground.at", x=4, y=12)["result"]
    check(near(again["ground_height"], 5) and near(again["walk_height"], 5), "heights and walkability are kept")
    check(editor.call("ground.at", x=1, y=1)["result"]["walk"] == "blocked", "a blocked cell is kept")
    check(near(editor.call("water.get")["result"]["zones"][0]["level"], 2), "the water level is kept")
    check(editor.call("light.get")["result"]["longitude"] == 120, "the light is kept")
    if grfs:
        check(editor.call("ground.at", x=4, y=4)["result"]["texture"] == textures[0], "the texture is kept")
    shot = editor.call("view.look_at", x=8, y=8, distance=120, pitch=45)
    shot = editor.call("view.screenshot", width=480, height=320)
    check(shot["ok"], "a picture of the shaped ground")
    image(shot, "ground.jpg")
    editor.call("map.close")


def ground_detail(editor, grfs):
    """Turned textures, ground.tiles, cliffs and walls."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_detail", width=8, height=8)
    blank = editor.call("ground.tiles", area={"x1": 0, "y1": 0, "x2": 3, "y2": 3})["result"]
    check(blank["rows"] == ["....", "...."] and blank["legend"] == {}, "ground.tiles: a new map's tiles have no texture")
    cliff = editor.call("ground.heights", operation="set", area={"x1": 4, "y1": 4, "x2": 11, "y2": 11}, height=15, edge="cliff")
    check(cliff["ok"] and cliff["result"]["tiles"] == 16, "ground.heights edge cliff moves whole tiles")
    inside, outside = editor.call("ground.at", x=4, y=4)["result"], editor.call("ground.at", x=3, y=4)["result"]
    check(near(inside["ground_height"], 15) and near(outside["ground_height"], 0), "a cliff: a drop between neighbouring cells")
    # Before walkability is worked out again: things go on the ground, not on stale walkability.
    lamp = editor.call("objects.add_light", x=6, y=6)["result"]["id"]
    where = editor.call("objects.get", id=lamp)["result"]["position"]
    check(near(where["ground_height"], 15) and near(where["height"], 30), "a light added on raised ground sits above the ground, not the old walkability")
    editor.call("objects.delete", id=lamp)
    refused = editor.call("ground.heights", operation="smooth", all=True, edge="cliff")
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "smooth takes no edge")
    nothing = editor.call("ground.walls", remove=True, all=True)
    check(nothing["ok"] and nothing["result"]["walls"] == 0, "ground.walls remove with no walls: none")
    if not grfs:
        editor.call("map.close", discard_changes=True)
        return
    texture = editor.call("textures.find", map="prontera", limit=1)["result"]["textures"][0]
    editor.call("ground.paint", texture=texture, all=True)
    turns = [(90, "none", "1"), (180, "none", "2"), (270, "none", "3"), (0, "horizontal", "4"), (90, "vertical", "7")]
    for i, (rotate, flip, _) in enumerate(turns):
        editor.call("ground.paint", texture=texture, area={"x1": 2 * i, "y1": 14, "x2": 2 * i + 1, "y2": 15}, scale=1, rotate=rotate, flip=flip)
    top = editor.call("ground.tiles", area={"x1": 0, "y1": 14, "x2": 15, "y2": 15})["result"]
    check(top["rows"] == ["a1a2a3a4a7a0a0a0"] and list(top["legend"].values()) == [texture],
          "ground.tiles reads back each tile's turn and flip")
    corner = editor.call("ground.at", x=0, y=14)["result"]
    check(corner["turn"] == 1 and corner["scale"] == 1 and corner["uv"][0] == [1.0, 1.0], "ground.at: the tile's turn, scale and corners")
    editor.call("ground.paint", texture=texture, area={"x1": 2, "y1": 0, "x2": 9, "y2": 7}, scale=4, align="area")
    sw, ne = editor.call("ground.at", x=2, y=0)["result"], editor.call("ground.at", x=9, y=7)["result"]
    check(sw["uv"][0] == [0.0, 1.0] and ne["uv"][3] == [1.0, 0.0], "ground.paint align area: one whole copy over the area")
    refused = editor.call("ground.paint", texture=texture, all=True, align="area")
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "align area needs an area")
    walls = editor.call("ground.walls", texture=texture, all=True, width=2)
    check(walls["ok"] and walls["result"]["walls"] == 16, "ground.walls: the cliff's 16 wall faces")
    check(editor.call("edit.history", limit=1)["result"]["undo"][0].startswith("remote: walls"), "ground.walls is one undo step")
    removed = editor.call("ground.walls", remove=True, area={"x1": 0, "y1": 0, "x2": 15, "y2": 15})
    check(removed["ok"] and removed["result"]["walls"] == 16, "ground.walls remove takes them away")
    editor.call("edit.undo")
    shot = editor.call("view.look_at", x=8, y=8, distance=100, pitch=40, yaw=20)
    image(editor.call("view.screenshot", width=480, height=320), "walls.jpg")
    editor.call("map.close", discard_changes=True)


def copy_between_maps(editor):
    """objects.copy and ground.copy from a reference map."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_source", width=8, height=8)
    editor.call("ground.heights", operation="set", area={"x1": 2, "y1": 2, "x2": 5, "y2": 5}, height=10, edge="cliff")
    editor.call("walk.set", type="blocked", area={"x1": 2, "y1": 2, "x2": 3, "y2": 3})
    editor.call("objects.add_light", x=4, y=4, range=33)
    editor.call("map.new", name="e2e_target", width=8, height=8)
    editor.call("map.open", name="e2e_source")
    editor.call("map.info")
    check(editor.call("map.info")["result"]["name"] == "data\\e2e_source.rsw", "map.open makes an open map active, and it stays active")
    editor.call("map.open", name="e2e_target")
    editor.call("map.info")
    check(editor.call("map.info")["result"]["name"] == "data\\e2e_target.rsw", "and back")
    missing = editor.call("ground.copy", **{"from": "nowhere", "area": {"x1": 0, "y1": 0, "x2": 7, "y2": 7}, "to": {"x": 0, "y": 0}})
    check(not missing["ok"] and "isn't open" in missing["error"]["message"], "ground.copy from a map that isn't open")
    ground = editor.call("ground.copy", **{"from": "e2e_source", "area": {"x1": 2, "y1": 2, "x2": 5, "y2": 5}, "to": {"x": 8, "y": 8}})
    check(ground["ok"] and ground["result"]["tiles"] == 4 and ground["result"]["cells"] == 16, "ground.copy: 4 tiles, 16 cells")
    at = editor.call("ground.at", x=9, y=9)["result"]
    check(near(at["ground_height"], 10) and near(editor.call("ground.at", x=7, y=9)["result"]["ground_height"], 0),
          "ground.copy moves the heights to the new place")
    check(at["walk"] == "blocked" and editor.call("ground.at", x=10, y=10)["result"]["walk"] == "walkable",
          "ground.copy brings walkability")
    objects = editor.call("objects.copy", **{"from": "e2e_source", "area": {"x1": 0, "y1": 0, "x2": 7, "y2": 7}, "to": {"x": 6, "y": 6}})
    check(objects["ok"] and objects["result"]["copied"] == 1, "objects.copy: the light")
    light = editor.call("objects.list", type="light")["result"]["objects"]
    check(len(light) == 1 and near(light[0]["position"]["x"], 10) and near(light[0]["position"]["y"], 10)
          and near(editor.call("objects.get", id=light[0]["id"])["result"]["properties"]["range"], 33),
          "the copy keeps its place in the area, its height above ground and its properties")
    history = editor.call("edit.history", limit=2)["result"]["undo"]
    check(history[0].startswith("remote: copy objects") and history[1].startswith("remote: copy ground"), "each copy is one undo step")
    editor.call("edit.undo")
    editor.call("edit.undo")
    check(editor.call("objects.list")["result"]["total"] == 0 and near(editor.call("ground.at", x=9, y=9)["result"]["ground_height"], 0),
          "undo takes the copies back")
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)


def water_and_fog(editor):
    """Water zones one at a time, kept through a save; fog and its table entry."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_water", width=8, height=8)
    old = editor.call("water.set", split={"width": 2, "height": 2}, level=1)
    check(not old["ok"] and old["error"]["layer"] == "editor" and "upgrade" in old["error"]["message"],
          "water zones on an old ground file need upgrade")
    split = editor.call("water.set", split={"width": 2, "height": 2}, upgrade=True)
    check(split["ok"] and len(split["result"]["zones"]) == 4 and split["result"]["ground_version"] == "0x0109"
          and split["result"]["zones"][1]["cells"] == {"x1": 8, "y1": 0, "x2": 15, "y2": 7}, "water.set split: 4 zones and their cells")
    one = editor.call("water.set", at={"x": 12, "y": 12}, level=3, type=2)
    zones = {(z["x"], z["y"]): z for z in one["result"]["zones"]}
    check(near(zones[(1, 1)]["level"], 3) and zones[(1, 1)]["type"] == 2 and near(zones[(0, 0)]["level"], -10),
          "water.set at a cell changes only its zone")
    editor.call("ground.heights", operation="set", all=True, height=0)
    editor.call("walk.from_ground")
    check(editor.call("ground.at", x=12, y=12)["result"]["walk"] == "blocked" and editor.call("ground.at", x=4, y=4)["result"]["walk"] == "walkable",
          "walk.from_ground follows each zone's level")
    fog = editor.call("fog.set", near=0.1, far=0.6, color={"r": 1, "g": 0.8, "b": 0.6, "a": 1})
    check(fog["ok"] and fog["result"]["table_entry"].splitlines() == ["e2e_water.rsw#", "0.1#", "0.6#", "0xffffcc99#", "0.5#"],
          "fog.set and its fogParameterTable entry")
    check(not editor.call("fog.set", far=2)["ok"], "fog.set: 0 to 1")
    editor.call("map.save", **{"as": "e2e_water"})
    editor.call("map.close")
    editor.call("map.open", name="e2e_water")
    again = editor.call("water.get")["result"]
    zones = {(z["x"], z["y"]): z for z in again["zones"]}
    check(again["split"] == {"width": 2, "height": 2} and near(zones[(1, 1)]["level"], 3) and zones[(1, 1)]["type"] == 2
          and near(zones[(0, 1)]["level"], -10), "the water zones are kept")
    editor.call("map.close", discard_changes=True)


def model_front(editor, ro):
    """models.preview shows a model the way round the map does: a model that isn't
    symmetric, on a map and in the preview, its posts on the same sides."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    model = asymmetric_model(ro)
    editor.call("map.new", name="e2e_front", width=10, height=10)
    added = editor.call("objects.add_model", model=model, x=10, y=10)
    check(added["ok"], "objects.add_model: a model from the RO folder")
    if not added["ok"]:
        return
    editor.call("view.look_at", object=added["result"]["id"], yaw=0, pitch=45, distance=120)
    on_map = colour_centres(png_rgb(image(editor.call("view.screenshot", width=320, height=240, format="png"), "front_map.png")))
    check(all(on_map.values()) and on_map["red"][0] > on_map["green"][0] and on_map["blue"][0] < on_map["red"][0],
          "on the map, from the south: the south-east post right, the north-west one left")
    preview = editor.call("models.preview", models=[model], size=200, format="png")
    seen = colour_centres(png_rgb(image(preview, "front_preview.png")))
    check(all(seen.values()) and seen["red"][0] > seen["green"][0], "models.preview: the same way round as the map, not mirrored")
    check(all(seen.values()) and seen["blue"][1] > seen["red"][1] and seen["blue"][1] > seen["green"][1],
          "models.preview: from the south-west, the south-west corner nearest (lowest in the picture)")
    if not all(seen.values()) or not all(on_map.values()):
        print("   map", on_map, "preview", seen)

    asymmetric_model(ro, post=30)
    check(near(editor.call("models.info", model=model)["result"]["height"], 20), "a changed model file: the editor still has it as it was")
    reloaded = editor.call("models.reload", models=[model, "e2e\\nothing.rsm"])
    check(reloaded["ok"] and near(reloaded["result"]["reloaded"][0]["height"], 30) and reloaded["result"]["placed"] == 1
          and reloaded["result"]["missing"] == ["e2e\\nothing.rsm"], "models.reload reads it again, and redraws the placed one")
    check(near(editor.call("models.info", model=model)["result"]["height"], 30), "models.info after models.reload: the new size")
    box = editor.call("objects.get", id=added["result"]["id"])
    check(box["ok"] and near(box["result"].get("box", {}).get("top", 0), 30, 0.5), "the placed model's box follows")
    editor.call("map.close", discard_changes=True)


def previews(editor, grfs):
    """textures.preview and models.preview: one picture for a list of names."""
    missing = editor.call("textures.preview", textures=["no\\such.bmp", "nor\\this.bmp"], size=64)
    check(missing["ok"] and [i["missing"] for i in missing["result"]["items"]] == ["not found", "not found"]
          and missing["result"]["width"] == 2 * 64 + 3 * 4, "textures.preview lists missing names and leaves them blank")
    many = editor.call("textures.preview", textures=["x.bmp"] * 65)
    check(not many["ok"] and many["error"]["layer"] == "arguments", "textures.preview takes at most 64")
    if not grfs:
        return
    textures = editor.call("textures.find", map="prontera", limit=10)["result"]["textures"]
    sheet = editor.call("textures.preview", textures=textures, size=96, columns=5)
    check(sheet["ok"] and sheet["result"]["items"][6]["row"] == 1 and sheet["result"]["items"][6]["column"] == 1
          and all("pixels" in i for i in sheet["result"]["items"]), "textures.preview: a grid in the order given")
    data = image(sheet, "textures_preview.jpg")
    check(data[:3] == b"\xff\xd8\xff" and sheet["result"]["width"] == 5 * 96 + 6 * 4, "textures.preview: a JPEG sheet")
    models = editor.call("models.preview", models=["프론테라\\분수대.rsm", "no\\such.rsm"], size=128, format="png")
    items = models["result"]["items"] if models["ok"] else []
    check(models["ok"] and items[0]["width"] > 2 and items[1]["missing"] == "not found", "models.preview: sizes, and missing names")
    check(len(image(models, "models_preview.png")) > 5000, "models.preview: a picture with something drawn")
    # 150 pixels: rows of 450 bytes, not a multiple of 4 (the readback once wrote past them).
    for _ in range(3):
        odd = editor.call("models.preview", models=["프론테라\\분수대.rsm"] * 4, size=150)
    check(odd["ok"] and editor.call("editor.ping")["ok"], "models.preview at an odd size, again and again")


def cinematic(editor, work):
    """A camera shot set and read back, undone, kept through a save; a frame at a time;
    the path checked against the ground; a short recording (ffmpeg, if there is one)."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_cine", width=20, height=20)
    empty = editor.call("cinematic.get")
    check(empty["ok"] and empty["result"]["positions"] == [], "cinematic.get: a new map has no shot")
    no_path = editor.call("cinematic.frame", time=1)
    check(not no_path["ok"] and no_path["error"]["layer"] == "editor", "cinematic.frame without a path: an editor error")
    shot = editor.call("cinematic.set",
                       positions=[{"time": 0, "x": 5, "y": 5, "height": 40}, {"time": 2, "x": 30, "y": 30, "height": 40},
                                  {"time": 4, "x": 35, "y": 5, "height": 60}],
                       rotations=[{"time": 0, "focus": "point", "point": {"x": 20, "y": 20}}])
    check(shot["ok"], "cinematic.set")
    got = editor.call("cinematic.get")["result"]
    p = got["positions"]
    check(len(p) == 3 and near(p[1]["x"], 30) and near(p[1]["y"], 30) and near(p[1]["height"], 40) and "curve" in p[1],
          "cinematic.get: the positions in cells, with curve handles")
    check(near(p[1]["curve"]["x"], 15) and near(p[1]["curve"]["y"], 0), "positions without a curve get a smooth one")
    check(near(got["length"], 4), "the length grows to the last keyframe")
    r = got["rotations"]
    check(len(r) == 1 and r[0]["focus"] == "point" and near(r[0]["point"]["x"], 20) and near(r[0]["point"]["height"], 0),
          "a look-at point, its height from the ground")
    editor.call("cinematic.set", rotations=[{"time": 0, "focus": "fixed", "yaw": 90, "pitch": 30, "turn_speed": 2}])
    r = editor.call("cinematic.get")["result"]["rotations"]
    check(r[0]["focus"] == "fixed" and near(r[0]["yaw"], 90) and near(r[0]["pitch"], 30) and near(r[0]["turn_speed"], 2),
          "a fixed direction as yaw and pitch")
    check(editor.call("edit.history", limit=1)["result"]["undo"][0] == "Cinematic shot", "cinematic.set is one undo step")
    frame = editor.call("cinematic.frame", time=2, width=320, height=200)
    check(frame["ok"] and image(frame, "cinematic_frame.jpg")[:3] == b"\xff\xd8\xff", "cinematic.frame: a picture at a time")
    if frame["ok"]:
        cam = frame["result"]["camera"]
        check(near(cam["x"], 30) and near(cam["y"], 30) and near(cam["height"], 40) and near(cam["yaw"], 90) and near(cam["pitch"], 30),
              "cinematic.frame: where the camera is and which way it looks")
    editor.call("edit.undo")
    check(editor.call("cinematic.get")["result"]["rotations"][0]["focus"] == "point", "edit.undo puts the shot back")

    check(editor.call("cinematic.check")["result"]["ok"], "cinematic.check: a path in the air is clear")
    editor.call("ground.heights", operation="set", all=True, height=50)
    under = editor.call("cinematic.check")["result"]
    check(not under["ok"] and under["problems"][0]["what"] == "ground" and near(under["problems"][0]["from"], 0),
          "cinematic.check: the camera under the ground")
    editor.call("edit.undo")

    editor.call("map.save", **{"as": "e2e_cine"})
    editor.call("map.close")
    editor.call("map.open", name="e2e_cine")
    check(len(editor.call("cinematic.get")["result"]["positions"]) == 3, "the shot is kept through a save")

    video = os.path.join(work, "my videos", "e2e shot.mp4")
    os.makedirs(os.path.dirname(video))
    # Two at once, in one batch so the first can't end before the second asks.
    twice = editor.call("batch", commands=[{"command": "cinematic.record", "args": {"file": video + ".2.mp4", "fps": 10, "width": 320, "height": 240}},
                                           {"command": "cinematic.record", "args": {"file": video}}])
    check(not twice["ok"] and "already" in twice["error"]["message"], "one recording at a time")
    editor.call("cinematic.cancel")
    started = editor.call("cinematic.record", file=video, fps=10, width=320, height=240, to=2)
    check(started["ok"] and started["result"]["frames"] == 20, "cinematic.record starts: 20 frames")
    status = started.get("result", {})
    for _ in range(600):
        status = editor.call("cinematic.status")["result"]
        if not status["running"]:
            break
        time.sleep(0.2)
    if shutil.which("ffmpeg"):
        check(not status["running"] and not status["failed"] and status["message"].startswith("Saved"), "the recording ends: saved")
        with open(video, "rb") if os.path.exists(video) else open(os.devnull, "rb") as f:
            check(f.read(12)[4:8] == b"ftyp", "an MP4, in a folder with a space in its name")
    else:
        check(status["failed"] and "ffmpeg" in status["message"], "without ffmpeg, the recording says so")
    editor.call("map.close", discard_changes=True)


def checking_pictures(editor):
    """Pictures for checking a map: a camera at a place, many views in one sheet, fog,
    the selection, and what's in view."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_pictures", width=20, height=20)
    light = editor.call("objects.add_light", x=20, y=20)["result"]["id"]
    at = editor.call("view.look_from", **{"from": {"x": 10, "y": 10, "height": 5}, "toward": {"x": 30, "y": 10}})
    check(at["ok"], "view.look_from")
    view = editor.call("view.get")["result"]
    check(near(view["x"], 30) and near(view["y"], 10) and near(view["yaw"], 90) and near(view["distance"], 100.12, 0.1)
          and near(view["pitch"], 2.86, 0.05), "view.look_from: the camera there, looking toward the point")
    up = editor.call("view.look_from", **{"from": {"x": 10, "y": 10, "height": 2}, "toward": {"x": 12, "y": 10, "height": 40}})
    check(up["ok"] and up["result"]["pitch"] < 0, "view.look_from may look up")
    check(not editor.call("view.look_from", **{"from": {"x": 5, "y": 5}, "toward": {"x": 5, "y": 5}})["ok"], "view.look_from: from and toward apart")
    check(editor.call("view.screenshot", width=200, height=150)["ok"], "a picture looking up")

    editor.call("cinematic.set", positions=[{"time": 0, "x": 5, "y": 5, "height": 50}, {"time": 2, "x": 35, "y": 35, "height": 50}])
    before = editor.call("view.get")["result"]
    sheet = editor.call("view.screenshots", size=256, views=[
        {"x": 20, "y": 20, "distance": 200, "pitch": 45, "label": "above"},
        {"from": {"x": 2, "y": 2, "height": 10}, "toward": {"x": 20, "y": 20}},
        {"time": 1}])
    check(sheet["ok"] and len(sheet["result"]["items"]) == 3 and sheet["result"]["items"][0]["label"] == "above"
          and sheet["result"]["width"] == 3 * 256 + 4 * 4 and sheet["result"]["height"] == 192 + 8,
          "view.screenshots: three views in one sheet")
    if sheet["ok"]:
        image(sheet, "contact_sheet.jpg")
    check(editor.call("view.get")["result"] == before, "view.screenshots puts the camera back")
    check(not editor.call("view.screenshots", views=[])["ok"], "view.screenshots: at least one view")

    editor.call("view.look_at", x=20, y=20, distance=150, pitch=40)
    editor.call("fog.set", near=0, far=0.05, color={"r": 1, "g": 0, "b": 0, "a": 1})
    clear = image(editor.call("view.screenshot", width=160, height=120, format="png"), "no_fog.png")
    foggy = image(editor.call("view.screenshot", width=160, height=120, format="png", fog=True), "fog.png")
    check(clear != foggy, "view.screenshot fog: true draws the fog")

    selected = editor.call("view.select", ids=[light])
    check(selected["ok"] and selected["result"]["selected"] == [light], "view.select")
    check(not editor.call("view.select", ids=[9999])["ok"], "view.select of a missing id: an error")
    check(editor.call("view.select", ids=[])["ok"], "view.select [] clears")

    stats = editor.call("view.stats")
    check(stats["ok"] and stats["result"]["models"] == 0 and stats["result"]["lights"] == 1, "view.stats: the light in view")
    editor.call("view.look_at", x=20, y=20, distance=50, pitch=10, yaw=180)
    away = editor.call("view.look_from", **{"from": {"x": 20, "y": 25, "height": 5}, "toward": {"x": 20, "y": 39, "height": 5}})
    check(editor.call("view.stats")["result"]["lights"] == 0, "view.stats: not a light behind the camera")
    editor.call("map.close", discard_changes=True)


def resize(editor):
    """map.resize both ways: objects move with the ground or go, walkability and water
    follow, undo and redo, kept through a save."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_resize", width=20, height=20)
    near_light = editor.call("objects.add_light", x=10, y=10)["result"]["id"]
    corner_light = editor.call("objects.add_light", x=2, y=2)["result"]["id"]
    editor.call("ground.heights", operation="set", area={"x1": 10, "y1": 10, "x2": 11, "y2": 11}, height=7)

    def lights():
        return sorted((o["position"]["x"], o["position"]["y"]) for o in editor.call("objects.list", type="light")["result"]["objects"])

    grown = editor.call("map.resize", left=3, bottom=2, right=-1, height=4)
    check(grown["ok"] and grown["result"]["ground"] == {"width": 22, "height": 22} and grown["result"]["removed"] == []
          and grown["result"]["cells_moved_by"] == {"x": 6, "y": 4}, "map.resize: 3 tiles on the west, 2 on the south, 1 cut on the east")
    check(lights() == [(8, 6), (16, 14)], "objects move with the ground")
    check(near(editor.call("ground.at", x=16, y=14)["result"]["ground_height"], 7), "the ground moves with them")
    new_ground = editor.call("ground.at", x=1, y=1)["result"]
    check(near(new_ground["ground_height"], 4) and new_ground["walk"] == "walkable", "new ground: flat at the height, walkable")
    check(len(editor.call("walk.get")["result"]["rows"]) == 44, "walkability is 44 cells tall")
    check(editor.call("view.screenshot", width=200, height=150, walk=True)["ok"], "a picture with walkability after growing")

    cut = editor.call("map.resize", left=-5)
    check(cut["ok"] and len(cut["result"]["removed"]) == 1 and cut["result"]["removed"][0]["type"] == "light",
          "map.resize: a light left off the map is deleted and listed")
    check(lights() == [(6, 14)], "the other light moves west")
    check(editor.call("edit.history", limit=1)["result"]["undo"][0].startswith("remote: resize"), "map.resize is one undo step")
    editor.call("edit.undo")
    check(lights() == [(8, 6), (16, 14)] and editor.call("map.info")["result"]["ground"]["width"] == 22, "edit.undo brings the cut back")
    editor.call("edit.undo")
    check(lights() == [(2, 2), (10, 10)] and editor.call("map.info")["result"]["ground"] == {"width": 20, "height": 20},
          "and the first resize")
    editor.call("edit.redo")
    check(lights() == [(8, 6), (16, 14)], "edit.redo")

    check(not editor.call("map.resize", left=-30)["ok"], "map.resize: at least a tile left")
    failed = editor.call("map.resize", top=2, texture="no\\such.bmp")
    check(not failed["ok"] and editor.call("map.info")["result"]["ground"]["height"] == 22, "a resize that fails is taken back")

    editor.call("water.set", split={"width": 4, "height": 4}, upgrade=True)
    editor.call("map.resize", right=-19)
    check(editor.call("water.get")["result"]["split"]["width"] == 3, "water zones: at most one a tile")
    editor.call("map.save", **{"as": "e2e_resize"})
    editor.call("map.close")
    editor.call("map.open", name="e2e_resize")
    info = editor.call("map.info")["result"]
    check(info["ground"] == {"width": 3, "height": 22} and lights() == [], "the resized map is kept through a save")
    editor.call("map.close", discard_changes=True)


def place_model(editor, ro):
    """A model from the GRF on a new map, saved and loaded back."""
    editor.call("map.close", others=True, discard_changes=True)
    editor.call("map.close", discard_changes=True)
    editor.call("map.new", name="e2e_models", width=40, height=40)
    model = "프론테라\\분수대.rsm"
    added = editor.call("objects.add_model", model=model, x=40, y=40, rotation={"y": 45})
    check(added["ok"] and added["result"]["model"] == model, "objects.add_model: prontera's fountain on a new map")
    mid = added["result"]["id"]
    turned = editor.call("objects.rotate", id=mid, by={"y": 45})
    check(turned["ok"] and near(turned["result"]["objects"][0]["rotation"]["y"], 90), "objects.rotate a model by 45 degrees")
    grown = editor.call("objects.scale", id=mid, by=1.5)
    check(grown["ok"] and near(grown["result"]["objects"][0]["scale"]["y"], 1.5), "objects.scale a model by 1.5")
    sound = editor.call("sounds.find", query="fountain")
    check(sound["ok"], "sounds.find")
    editor.call("map.save", **{"as": "e2e_models"})
    editor.call("map.close")
    editor.call("map.open", name="e2e_models")
    models = editor.call("objects.list", type="model")["result"]["objects"]
    check(len(models) == 1 and models[0]["model"] == model and near(models[0]["position"]["x"], 40), "the model is there after saving and loading")
    details = editor.call("objects.get", id=models[0]["id"])["result"] if models else {"rotation": {}, "scale": {}}
    check(near(details["rotation"].get("y", 0), 90) and near(details["scale"].get("x", 0), 1.5), "it kept its rotation and scale")
    mid = models[0]["id"] if models else 0
    info = editor.call("models.info", model=model)["result"]
    check(info["width"] > 2 and info["depth"] > 2 and info["height"] > 5, "models.info: the fountain's size")
    box = editor.call("objects.get", id=mid)["result"].get("box", {})
    check(box and box["x1"] < 40 < box["x2"] and box["y1"] < 40 < box["y2"] and box["bottom"] < box["top"],
          "objects.get: a model's box around its position")
    editor.call("objects.move", id=mid, by={"x": 4, "y": 0})
    moved = editor.call("objects.get", id=mid)["result"]["box"]
    check(near(moved["x1"], box["x1"] + 4, 0.1) and near(moved["width"], box["width"], 0.1), "the box follows a move at once")
    editor.call("objects.move", id=mid, by={"x": -4, "y": 0})
    listed = editor.call("objects.list", type="model", boxes=True)["result"]["objects"]
    check(listed and "box" in listed[0], "objects.list with boxes")
    scattered = editor.call("objects.scatter", models=[model], area={"x1": 0, "y1": 0, "x2": 79, "y2": 79}, spacing=10, seed=3)
    check(scattered["ok"] and scattered["result"]["placed"] > 20, "objects.scatter fills an area")
    if scattered["ok"]:
        placed = [o for o in editor.call("objects.list", type="model", boxes=True, limit=1000)["result"]["objects"] if o["id"] != mid]
        inside = [o for o in placed if box["x1"] - 0.5 <= o["position"]["x"] <= box["x2"] + 0.5 and box["y1"] - 0.5 <= o["position"]["y"] <= box["y2"] + 0.5]
        check(not inside, "objects.scatter keeps clear of an existing model's box")
        check(editor.call("edit.history", limit=1)["result"]["undo"][0].startswith("remote: scatter"), "objects.scatter is one undo step")
        taken = editor.call("objects.scatter", models=[model], area={"x1": 0, "y1": 0, "x2": 79, "y2": 79}, spacing=10, seed=3)
        check(not taken["ok"] and "no place" in taken["error"]["message"], "the same scatter again finds every place taken")
        again = editor.call("objects.scatter", models=[model], area={"x1": 0, "y1": 0, "x2": 79, "y2": 79}, spacing=10, seed=3, avoid_models=False)
        check(again["ok"] and again["result"]["placed"] >= scattered["result"]["placed"], "with avoid_models false it places them anyway")
        editor.call("edit.undo")
        editor.call("edit.undo")
        check(editor.call("objects.list", type="model")["result"]["total"] == 1, "undo takes scattered models back")
    in_batch = editor.call("batch", commands=[{"command": "objects.add_model", "args": {"model": model, "x": 10, "y": 10}},
                                               {"command": "walk.from_ground"}])
    check(not in_batch["ok"] and "drawn" in in_batch["error"]["message"], "walk.from_ground refuses models not drawn yet")
    editor.call("walk.from_ground")
    check(editor.call("ground.at", x=40, y=40)["result"]["walk"] == "blocked", "walk.from_ground: a fountain blocks its cells")
    check(editor.call("ground.at", x=10, y=10)["result"]["walk"] == "walkable", "walk.from_ground: open ground stays walkable")
    editor.call("walk.from_ground", clearance=0.6)
    check(editor.call("ground.at", x=40, y=40)["result"]["walk"] == "walkable", "walk.from_ground: what's above the clearance doesn't block")
    editor.call("objects.set", id=mid, properties={"gatCollision": False})
    editor.call("walk.from_ground")
    check(editor.call("ground.at", x=40, y=40)["result"]["walk"] == "walkable", "walk.from_ground: a model without gatCollision doesn't block")
    editor.call("objects.set", id=mid, properties={"gatType": 1})
    editor.call("walk.from_ground")
    check(editor.call("ground.at", x=40, y=40)["result"]["walk"] == "blocked", "walk.from_ground: a model's gatType sets its cells")
    editor.call("view.look_at", object=mid, distance=150, pitch=40)
    editor.call("view.select", ids=[mid])
    plain = image(editor.call("view.screenshot", width=320, height=240, format="png"), "unselected.png")
    outlined = image(editor.call("view.screenshot", width=320, height=240, format="png", selection=True), "selected.png")
    check(plain != outlined, "view.screenshot: the selection outline only when asked")
    stats = editor.call("view.stats")["result"]
    check(stats["models"] == 1 and stats["triangles"] > 100 and stats["heaviest"][0]["id"] == mid, "view.stats: the fountain and its triangles")
    editor.call("view.select", ids=[])
    middle = (box["bottom"] + box["top"]) / 2
    editor.call("cinematic.set", positions=[{"time": 0, "x": 20, "y": 40, "height": middle}, {"time": 2, "x": 60, "y": 40, "height": middle}])
    through = editor.call("cinematic.check")["result"]
    check(any(p["what"] == "model" and p["object"] == mid for p in through["problems"]), "cinematic.check: a path through the fountain")
    shot = editor.call("view.look_at", object=models[0]["id"], distance=200, pitch=40)
    shot = editor.call("view.screenshot", width=640, height=400)
    check(shot["ok"] and len(image(shot, "placed_model.jpg")) > 5000, "a picture of the placed model")
    texture = editor.call("textures.find", map="prontera", limit=1)["result"]["textures"][0]
    grown = editor.call("map.resize", top=3, left=2, texture=texture)
    check(grown["ok"] and grown["result"]["ground"] == {"width": 42, "height": 43}, "map.resize with a texture")
    tile = editor.call("ground.at", x=1, y=84)["result"]
    check(tile.get("texture") == texture, "the new ground is painted")
    model_at = editor.call("objects.get", id=mid)["result"]["position"]
    check(near(model_at["x"], 44) and near(model_at["y"], 40), "the fountain moves with the ground")
    editor.call("map.close", discard_changes=True)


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
    hugel = editor.call("effects.used", map="hugel", places=3)
    check(hugel["ok"] and hugel["result"]["total"] == 18 and hugel["result"]["effects"][0]["effect_id"] == 44
          and hugel["result"]["effects"][0]["count"] == 18 and len(hugel["result"]["effects"][0]["places"]) == 3,
          "effects.used: hugel's 18 chimney smokes, without opening it")
    if hugel["ok"]:
        place = hugel["result"]["effects"][0]["places"][0]
        check(0 <= place["x"] < 400 and 0 <= place["y"] < 400 and place["height"] > 20, "effects.used: places in cells, above the ground")
    # Native effects draw with the editor's own data; the torch's flame is in data.grf.
    preview = editor.call("effects.preview", effect_id=47, frames=3, seconds=0.5, size=96, columns=3)
    check(preview["ok"] and preview["result"]["drawn"] and len(preview["result"]["items"]) == 3
          and preview["result"]["width"] == 3 * 96 + 4 * 4, "effects.preview: three pictures of the torch, drawn")
    smoke = editor.call("effects.preview", emitter={"texture": "effect\\smoke2.bmp", "rate": [20, 30]}, frames=2, seconds=1, size=96)
    check(smoke["ok"] and smoke["result"]["drawn"] and smoke["result"]["effect_id"] == 974, "effects.preview of emitter settings")
    refused = editor.call("effects.preview", effect_id=47, emitter={"rate": [1, 2]})
    check(not refused["ok"] and refused["error"]["layer"] == "arguments", "effects.preview: emitter settings only for 974")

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


def missing_data_folder(binary):
    """Started from a folder without BrowEdit's data/ (shaders, hotkeys), the editor shows a
    warning box (zenity on Linux; a stand-in here records it) and exits with an error."""
    with tempfile.TemporaryDirectory(prefix="browedit-nodata-") as work:
        bin_dir = os.path.join(work, "bin")
        os.makedirs(bin_dir)
        record = os.path.join(work, "zenity.args")
        zenity = os.path.join(bin_dir, "zenity")
        with open(zenity, "w") as f:
            f.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >> " + json.dumps(record) + "\n")
        os.chmod(zenity, 0o755)
        env = dict(os.environ, PATH=bin_dir + os.pathsep + os.environ.get("PATH", ""))
        try:
            run = subprocess.run([binary], cwd=work, env=env, capture_output=True, timeout=60)
            code, output = run.returncode, (run.stdout + run.stderr).decode(errors="replace")
        except subprocess.TimeoutExpired:
            code, output = None, ""
        check(code == 1, "without its data folder the editor exits with an error")
        check("data folder is not found" in output, "and says why")
        shown = open(record).read() if os.path.exists(record) else ""
        check("--warning" in shown and "data folder is not found" in shown, "in a warning box")


def main():
    binary = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "build", "browedit3"))
    missing_data_folder(binary)
    with tempfile.TemporaryDirectory(prefix="browedit-e2e-") as work:
        os.symlink(os.path.join(REPO, "data"), os.path.join(work, "data"))
        grfs = [g for g in os.environ.get("BROWEDIT_TEST_GRF", "").split(":") if g]
        # A temporary RO folder, so saving never writes into a real one; the GRFs are read
        # from where they are. The editor's path form: backslashes, folders ending in one.
        ro = os.path.join(work, "ro")
        os.makedirs(os.path.join(ro, "data"))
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
                   "map.close", "map.save", "objects.add_model", "objects.add_light", "objects.add_sound",
                   "objects.add_effect", "objects.move", "objects.rotate", "objects.scale", "objects.set",
                   "objects.delete", "edit.undo", "edit.redo", "edit.history", "sounds.find",
                   "editor.quit", "cinematic.get", "cinematic.set", "cinematic.frame", "cinematic.check",
                   "cinematic.record", "cinematic.status", "cinematic.cancel", "view.look_from", "view.screenshots",
                   "view.select", "view.stats", "map.resize", "effects.find", "effects.used", "effects.preview",
                   "models.reload", "ground.heights_get"} <= set(names),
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

            edit_objects(editor, ro)
            ground_and_light(editor, ro, grfs)
            previews(editor, grfs)
            model_front(editor, ro)
            ground_detail(editor, grfs)
            copy_between_maps(editor)
            water_and_fog(editor)
            cinematic(editor, work)
            checking_pictures(editor)
            resize(editor)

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
                place_model(editor, ro)

            editor.call("map.new", name="e2e_quit", width=10, height=10)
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
            shots = os.environ.get("BROWEDIT_E2E_SHOTS")
            if failures and shots:
                import shutil
                shutil.copytree(os.path.join(work, "ro", "data"), os.path.join(shots, "ro_data"), dirs_exist_ok=True)
            if failures:
                print("\n--- editor output ---")
                print(open(os.path.join(work, "editor.log"), errors="replace").read()[-6000:])

    if failures:
        print(f"\n{len(failures)} failed")
        sys.exit(1)
    print("\nall passed")


if __name__ == "__main__":
    main()
