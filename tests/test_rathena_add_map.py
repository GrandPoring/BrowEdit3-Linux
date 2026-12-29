#!/usr/bin/env python3
"""Tests tools/rathena-add-map on a made-up rAthena folder and map.

    python3 tests/test_rathena_add_map.py
"""
import os
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "tools", "rathena-add-map")
failures = 0


def check(condition, what):
    global failures
    print(("ok    " if condition else "FAIL  ") + what)
    if not condition:
        failures += 1


def run(*args):
    return subprocess.run([sys.executable, SCRIPT, *args], capture_output=True, text=True)


def gat(width, height, cell):
    """A .gat: cell(x, y) gives (height, type); heights are down positive."""
    out = b"GRAT\x01\x02" + struct.pack("<ii", width, height)
    for y in range(height):
        for x in range(width):
            h, kind = cell(x, y)
            out += struct.pack("<ffffI", h, h, h, h, kind)
    return out


def rsw(water_level):
    """Just enough of a version 0x201 .rsw for the water level (offset 166)."""
    out = bytearray(b"GRSW\x02\x01" + b"\0" * 200)
    struct.pack_into("<f", out, 166, water_level)
    return bytes(out)


def read_cache(path):
    data = open(path, "rb").read()
    size, count = struct.unpack_from("<IH", data, 0)
    maps, offset = {}, 8
    for _ in range(count):
        name, w, h, length = struct.unpack_from("<12shhi", data, offset)
        offset += 20
        maps[name.split(b"\0")[0].decode()] = (w, h, zlib.decompress(data[offset:offset + length]))
        offset += length
    return size, maps


with tempfile.TemporaryDirectory() as work:
    athena = os.path.join(work, "rathena")
    os.makedirs(os.path.join(athena, "db", "import"))
    os.makedirs(os.path.join(athena, "conf", "import"))
    with open(os.path.join(athena, "db", "map_index.txt"), "w") as f:
        f.write("// maps\nalb_ship 1\nalberta\nprontera\n")
    data = os.path.join(work, "ro", "data")
    os.makedirs(data)
    # 4 x 2 cells: a blocked one, and the right half 5 below the water level (down positive).
    open(os.path.join(data, "tmap.gat"), "wb").write(gat(4, 2, lambda x, y: (10.0 if x >= 2 else 0.0, 1 if (x, y) == (0, 0) else 0)))
    open(os.path.join(data, "tmap.rsw"), "wb").write(rsw(5.0))
    open(os.path.join(data, "tmap.gnd"), "wb").write(b"GRGN fake")

    before = run(athena, "tmap", "--data", data, "--dry-run")
    check(before.returncode == 0 and "would change" in before.stdout, "--dry-run says what would change")
    check(not os.path.exists(os.path.join(athena, "db", "import", "map_cache.dat")), "--dry-run changes nothing")

    grf = os.path.join(work, "ro", "tmap.grf")
    done = run(athena, "tmap", "--data", data, "--grf", grf)
    check(done.returncode == 0, "adds a map: " + done.stderr.strip())
    index = open(os.path.join(athena, "db", "import", "map_index.txt")).read()
    check(index == "tmap\t4\n", "the map index gets the next number after the main file's")
    conf = open(os.path.join(athena, "conf", "import", "map_conf.txt")).read()
    check(conf == "map: tmap\n", "the map list gets the map")
    size, maps = read_cache(os.path.join(athena, "db", "import", "map_cache.dat"))
    check(size == os.path.getsize(os.path.join(athena, "db", "import", "map_cache.dat")), "the cache's size field is its size")
    check("tmap" in maps and maps["tmap"][:2] == (4, 2), "the cache has the map, 4 x 2")
    check(maps["tmap"][2] == bytes([1, 0, 3, 3, 0, 0, 3, 3]), "cells: blocked stays, walkable under water becomes 3")
    head = open(grf, "rb").read(46)
    check(head.startswith(b"Master of Magic") and struct.unpack_from("<I", head, 42)[0] == 0x200, "a GRF 0x200 for the client")

    again = run(athena, "tmap", "--data", data)
    check(again.returncode == 0 and "refreshed" in again.stdout, "running again refreshes the cache")
    check(open(os.path.join(athena, "db", "import", "map_index.txt")).read() == index, "running again adds no second index line")
    check(open(os.path.join(athena, "conf", "import", "map_conf.txt")).read() == conf, "running again adds no second map line")
    check(len(read_cache(os.path.join(athena, "db", "import", "map_cache.dat"))[1]) == 1, "running again keeps one cache entry")

    open(os.path.join(data, "second.gat"), "wb").write(gat(2, 2, lambda x, y: (0.0, 0)))
    second = run(athena, "second", "--data", data, "--id", "1500")
    check(second.returncode == 0 and "second\t1500" in open(os.path.join(athena, "db", "import", "map_index.txt")).read(),
          "a map without .rsw, with its own number")
    check(set(read_cache(os.path.join(athena, "db", "import", "map_cache.dat"))[1]) == {"tmap", "second"}, "the cache keeps both maps")

    check(run(athena, "prontera", "--data", data, "--id", "9").returncode != 0, "a number never changes")
    check(run(athena, "tmap2", "--data", data, "--id", "4").returncode != 0, "a taken number is refused")
    check(run(athena, "a_name_too_long", "--data", data).returncode != 0, "a name over 11 characters is refused")
    check(run(athena, "missing", "--data", data).returncode != 0, "a map that wasn't saved is refused")
    check(run(work, "tmap", "--data", data).returncode != 0, "a folder that isn't rAthena is refused")

print("\nall passed" if failures == 0 else "\n%d failed" % failures)
sys.exit(1 if failures else 0)
