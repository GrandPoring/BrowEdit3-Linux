#!/usr/bin/env python3
"""Compares two effect captures (browedit_effects_capture): one of RagEffects.dll, one of
the editor's own effects (--native), from the same camera.

For each frame both dumped and each texture drawn, it prints how many triangles each drew,
with which blending, and how much their screen boxes overlap (1.0: the same box). A low
overlap or a different count is where a definition in data/effects/native.json is off.

    compare.py dll.json native.json
Exit status 1 if any texture's overlap is under --min (default 0.5).
"""
import argparse
import json
import sys
from collections import defaultdict


def load(path):
    with open(path, encoding="utf-8") as f:
        capture = json.load(f)
    names = {}
    for t in capture.get("textures", []):
        names[t["id"]] = t.get("path", "sprite").replace("\\", "/").split("/")[-1].lower() if t.get("kind") == "file" else "sprite"
    frames = {}
    for dump in capture.get("dumps", []):
        drawn = defaultdict(lambda: {"triangles": 0, "blend": set(), "box": None})
        for queue in dump["queues"]:
            vertices = queue.get("vertices", [])
            i = 0
            for command in queue["commands"]:
                n = command["vertices"]
                quad = command.get("primitive") == 5
                entry = drawn[names.get(command["texture"], str(command["texture"]))]
                entry["triangles"] += 2 if quad else max(1, n // 3)
                entry["blend"].add((command["src"], command["dst"]))
                for v in vertices[i:i + n]:
                    x, y = v[0], v[1]
                    b = entry["box"]
                    entry["box"] = [x, y, x, y] if b is None else [min(b[0], x), min(b[1], y), max(b[2], x), max(b[3], y)]
                i += n
        frames[dump["frame"]] = drawn
    return capture, frames


def overlap(a, b):
    if a is None or b is None:
        return 0.0
    w = min(a[2], b[2]) - max(a[0], b[0])
    h = min(a[3], b[3]) - max(a[1], b[1])
    if w <= 0 or h <= 0:
        return 0.0
    inter = w * h
    area = lambda r: max(1e-6, (r[2] - r[0]) * (r[3] - r[1]))
    return inter / (area(a) + area(b) - inter)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("dll")
    parser.add_argument("native")
    parser.add_argument("--min", type=float, default=0.5)
    args = parser.parse_args()
    dll, dll_frames = load(args.dll)
    nat, nat_frames = load(args.native)
    print(f"effect {dll.get('effect')}: default lifetime {dll.get('defaultLifetime')} (DLL) / {nat.get('defaultLifetime')} (native)")
    worst = 1.0
    for frame in sorted(set(dll_frames) & set(nat_frames)):
        a, b = dll_frames[frame], nat_frames[frame]
        for name in sorted(set(a) | set(b)):
            da, db = a.get(name), b.get(name)
            score = overlap(da and da["box"], db and db["box"])
            worst = min(worst, score)
            fmt = lambda e: "-" if e is None else f"{e['triangles']:4} tris {sorted(e['blend'])}"
            print(f"  frame {frame:5} {name:28} DLL {fmt(da):28} native {fmt(db):28} overlap {score:.2f}")
    if not set(dll_frames) & set(nat_frames):
        print("no frame dumped by both")
        return 1
    return 0 if worst >= args.min else 1


if __name__ == "__main__":
    sys.exit(main())
