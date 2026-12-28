"""Packs mods and an art pack for the browser version: pack_mods.py <out folder> [--mod|--mod-alone <label> <page> <mod folder>]... [--add-on <its .json> <folder>]... [--art <folder>]

<out>/packs.json lists them; each pack is one file: the length of its index (4 bytes), the index ([path, size], ...), the files.
<page> is the page whose game core the mod plays on, "", "mod/" or "mod2/". --mod-alone: not for multiplayer, and without add-ons. Game cores, logs and compiled Python stay out; the mod's
UserSettings go in as UserSettings.packed, what the page fills its own, stored ones from (tools/wasm/mods.js).

An add-on (tools/wasm/addons/*.json, after the mods) is files laid over a mod with BUG as a game starts, and its lines in BUG's init.xml:
only one that adds files, for two that replace the same one could not be had at once."""
import json
import os
import re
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


def write(out, name, files):
    index = json.dumps([[inside, len(data)] for inside, data in files]).encode()
    with open(os.path.join(out, name), "wb") as f:
        f.write(struct.pack("<I", len(index)) + index)
        for _, data in files:
            f.write(data)
    print("%s: %d files, %.1f MB" % (name, len(files), sum(len(d) for _, d in files) / 1e6))
    return name


def pack(out, name, folder):
    if not os.path.isdir(folder):
        sys.exit("not there: " + folder)
    files = [(inside, open(path, "rb").read()) for inside, path in files_of(folder)]
    # The mark of the mod's game core (tools/core-mark.cmake), for multiplayer: the page has a core of the same sources linked in.
    files = [(inside, linked(data) if inside == "Assets/CvGameCoreDLL.mark" else data) for inside, data in files]
    return write(out, name, files)


# Where an add-on's lines go in BUG's init.xml (tools/wasm/mods.js puts them there).
MARKS = (b"<!-- Options Screen -->", b'<tab module="BugSystemOptionsTab"/>')


def takes_add_ons(folder):
    init = os.path.join(folder, "Assets/Config/init.xml")
    if not os.path.exists(init):
        return False
    text = open(init, "rb").read()
    if any(text.count(mark) != 1 for mark in MARKS):
        sys.exit("no place for add-ons in " + init)
    return True


def pack_add_on(out, name, about, folder, taken):
    assets = next((a for a in (os.path.join(folder, "Assets"), os.path.join(folder, "CustomAssets")) if os.path.isdir(a)), None)
    licence = next((l for l in (os.path.join(folder, n) for n in ("LICENSE", "LICENSE.txt")) if os.path.exists(l)), None)
    if not assets or not licence:
        sys.exit("no Assets or no LICENSE: " + folder)
    files = [("Assets/" + re.sub("^python/", "Python/", inside), open(path, "rb").read()) for inside, path in files_of(assets)]
    for inside, _ in files:
        if taken.setdefault(inside.lower(), about["name"]) != about["name"]:
            sys.exit("%s: %s is there already, from %s" % (about["name"], inside, taken[inside.lower()]))
    if "assets/config/%s.xml" % about["load"].lower() not in taken:
        sys.exit("%s: no Config/%s.xml" % (about["name"], about["load"]))
    return write(out, name, files + [("LICENSE %s.txt" % about["name"], open(licence, "rb").read())])


out, args = sys.argv[1], sys.argv[2:]
os.makedirs(out, exist_ok=True)
listed = {"mods": [], "addOns": [], "art": None}
taken = {} # (a file, its name in small letters: whose it is)
while args:
    kind = args.pop(0)
    if kind in ("--mod", "--mod-alone"):
        alone = kind == "--mod-alone"
        label, page, folder = args.pop(0), args.pop(0), args.pop(0).rstrip("/")
        name = os.path.basename(folder)
        listed["mods"].append({"name": name, "label": label, "page": page, "addOns": not alone and takes_add_ons(folder), **({"alone": True} if alone else {}),
            "pack": pack(out, "mod-%d.pack" % len(listed["mods"]), folder)})
        if listed["mods"][-1]["addOns"]:
            taken.update((inside.lower(), name) for inside, _ in files_of(folder))
    elif kind == "--add-on":
        with open(args.pop(0), encoding="utf-8") as f:
            about = json.load(f)
        about["pack"] = pack_add_on(out, "add-on-%d.pack" % len(listed["addOns"]), about, args.pop(0).rstrip("/"), taken)
        listed["addOns"].append(about)
    elif kind == "--art":
        listed["art"] = pack(out, "art.pack", args.pop(0).rstrip("/"))
    else:
        sys.exit("not known: " + kind)
with open(os.path.join(out, "packs.json"), "w") as f:
    json.dump(listed, f)
