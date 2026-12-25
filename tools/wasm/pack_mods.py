"""Packs mods and an art pack for the browser version: pack_mods.py <out folder> [--mod <label> <page> <mod folder>]... [--art <folder>]

<out>/packs.json lists them; each pack is one file: the length of its index (4 bytes), the index ([path, size], ...), the files.
<page> is the page whose game core the mod plays on, "" or "mod/". Game cores, logs and compiled Python stay out; the mod's
UserSettings go in as UserSettings.packed, what the page fills its own, stored ones from (tools/wasm/mods.js)."""
import json
import os
import struct
import sys

SKIP_ENDINGS = (".dll", ".dylib", ".so", ".chm", ".pyc")
SKIP_TOP = {"Autolog", "UserSettings.from-download", "UserSettings.packed"}


def files_of(folder):
    for at, dirs, names in os.walk(folder):
        dirs.sort()
        if at == folder:
            dirs[:] = [d for d in dirs if d not in SKIP_TOP]
        for name in sorted(names):
            if not name.lower().endswith(SKIP_ENDINGS) and not name.startswith("."):
                path = os.path.join(at, name)
                inside = os.path.relpath(path, folder).replace(os.sep, "/")
                if inside.startswith("UserSettings/"):
                    inside = "UserSettings.packed/" + inside[len("UserSettings/"):]
                yield inside, path


def linked(mark):
    return b"".join(line for line in mark.splitlines(True) if not line.startswith(b"file")) + b"file = linked\n"


def pack(out, name, folder):
    if not os.path.isdir(folder):
        sys.exit("not there: " + folder)
    files = [(inside, open(path, "rb").read()) for inside, path in files_of(folder)]
    # The mark of the mod's game core (tools/core-mark.cmake), for multiplayer: the page has a core of the same sources linked in.
    files = [(inside, linked(data) if inside == "Assets/CvGameCoreDLL.mark" else data) for inside, data in files]
    index = json.dumps([[inside, len(data)] for inside, data in files]).encode()
    with open(os.path.join(out, name), "wb") as f:
        f.write(struct.pack("<I", len(index)) + index)
        for _, data in files:
            f.write(data)
    print("%s: %d files, %.1f MB" % (name, len(files), sum(len(d) for _, d in files) / 1e6))
    return name


out, args = sys.argv[1], sys.argv[2:]
os.makedirs(out, exist_ok=True)
listed = {"mods": [], "art": None}
while args:
    kind = args.pop(0)
    if kind == "--mod":
        label, page, folder = args.pop(0), args.pop(0), args.pop(0).rstrip("/")
        name = os.path.basename(folder)
        listed["mods"].append({"name": name, "label": label, "page": page, "pack": pack(out, "mod-%d.pack" % len(listed["mods"]), folder)})
    elif kind == "--art":
        listed["art"] = pack(out, "art.pack", args.pop(0).rstrip("/"))
    else:
        sys.exit("not known: " + kind)
with open(os.path.join(out, "packs.json"), "w") as f:
    json.dump(listed, f)
