#!/usr/bin/env python3
"""Pack the Fallout Classic build into release parts, leaving out the player's own games.

usage: pack.py BUILD OUT_DIR VERSION

BUILD is "<build>/Fallout Classic". Every file goes into a part except the ones listed in
from_your_games.json beside this script (the files the installer takes from the player's own
Fallout and Fallout 2), backups and logs. Parts are zip files of at most 1.9 GB (GitHub's
limit per release file is 2 GiB): already-compressed archives (.dat, .zip, .acm, .mve, .ogg)
are stored, the rest deflated. Writes OUT_DIR/fallout-classic-VERSION-partNN.zip,
OUT_DIR/payload.json (name, size and sha256 of each part) and the manifest beside them.
"""
import hashlib
import json
import os
import shutil
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
LIMIT = 1900 * 1000 * 1000
STORED = {".dat", ".zip", ".acm", ".mve", ".ogg", ".png", ".7z", ".exe"}
SKIP_DIRS = {"backup"}
SKIP_SUFFIXES = (".log",)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    build, out, version = sys.argv[1:]
    manifest = json.load(open(os.path.join(HERE, "from_your_games.json")))
    excluded = {e["target"] for e in manifest["entries"]}

    files = []
    empty = []
    for root, dirs, names in os.walk(build):
        dirs[:] = sorted(d for d in dirs if d.lower() not in SKIP_DIRS)
        # A folder the games expect but that holds nothing (Nevada's and Olympus's SAVEGAME,
        # MAPS, PROTO): a zip only keeps it as its own entry.
        if not dirs and not names and root != build:
            empty.append(os.path.relpath(root, build).replace(os.sep, "/") + "/")
        for name in sorted(names):
            path = os.path.join(root, name)
            rel = os.path.relpath(path, build).replace(os.sep, "/")
            if rel in excluded or name.lower().endswith(SKIP_SUFFIXES):
                continue
            files.append((rel, os.path.getsize(path)))

    os.makedirs(out, exist_ok=True)
    parts, current, size = [], [], 0
    for rel, n in files:
        if current and size + n > LIMIT:
            parts.append(current)
            current, size = [], 0
        current.append(rel)
        size += n
    parts.append(current)
    parts[-1].extend(empty)

    listing = []
    for index, part in enumerate(parts, 1):
        name = "fallout-classic-%s-part%02d.zip" % (version, index)
        path = os.path.join(out, name)
        with zipfile.ZipFile(path, "w", allowZip64=True) as z:
            for rel in part:
                if rel.endswith("/"):
                    z.writestr(rel, b"")
                    continue
                ext = os.path.splitext(rel)[1].lower()
                z.write(os.path.join(build, rel), rel,
                        zipfile.ZIP_STORED if ext in STORED else zipfile.ZIP_DEFLATED)
        listing.append({"name": name, "size": os.path.getsize(path), "sha256": sha256(path), "files": len(part)})
        print("%s: %d files, %.0f MB" % (name, len(part), os.path.getsize(path) / 1e6), flush=True)

    json.dump({"version": version, "parts": listing}, open(os.path.join(out, "payload.json"), "w"), indent=1)
    shutil.copy(os.path.join(HERE, "from_your_games.json"), out)
    print("%d files in %d parts; %d files come from the player's games" % (len(files), len(parts), len(excluded)))


if __name__ == "__main__":
    main()
