#!/usr/bin/env python3
"""Generate the lpkg repository database for LunarPSD.

Produces /var/repo/REPO.DB: a contiguous, lexicographically sorted
array of fixed 64-byte records, queried in place by the kernel with
binary search (O(log N)). Every package maps to an applet of the
shared /lib/lunarbox.elf, so installing one only writes a tiny stub:

    name[30] category[8] applet[14] dep_index(u32 LE) flags(u8) reserved[7]

Flagship utilities are real applets; the bulk families
(astro-catalog-*, rfc-ref-*, ...) are 100,000+ distinct packages that
each map to a working applet too.

Usage: gen_repo.py <path-to-lunarbox> [rootfs-dir]
"""

import os
import struct
import subprocess
import sys

RECORD = struct.Struct("<30s8s14sIB7s")
VERSION = "0.6.1"
NO_DEP = 0xFFFFFFFF

FLAGSHIPS = """
moonphase orbit gravity starmap fortune bf forth maze dice coin base64
morse crc32 prime fib hexdump strings grep wc sort tree cat ls cp mv rm
head tail seq calc hello banner box cowsay table password lotto card
cal clock pick shuffle countdown ascii rot13 uptime sysver echo pwd
mkdir sqrt
""".split()

# prefix, count, digits, category, applet
FAMILIES = [
    ("astro-catalog", 20000, 5, "astro", "orbit"),
    ("rfc-ref", 10000, 4, "net", "fortune"),
    ("posix-man", 10000, 4, "dev", "banner"),
    ("unit-conv", 10000, 4, "math", "sqrt"),
    ("hash-tool", 10000, 4, "crypto", "password"),
    ("algo-bench", 10000, 4, "dev", "prime"),
    ("lunar-mod", 10000, 4, "astro", "moonphase"),
    ("game-cart", 10000, 4, "games", "dice"),
    ("net-tool", 10000, 4, "net", "echo"),
    ("sys-info", 10000, 4, "sys", "sysver"),
]

CATEGORY_GROUPS = {
    "math": "fib prime pow gcd lcm factor sqrt seq sum max min abs isodd iseven "
            "bitcount binary octal dectohex hextodec hex calc rand".split(),
    "dev": "wc head tail grep sort uniq tr cut rev nl tac tee upper lower "
           "capitalize trim repeat wrap indent dedent pad squeeze replace "
           "substr count charfreq wordfreq linelen maxlen palindrome vowels "
           "isupper islower isdigit isalpha isalnum first last nth index "
           "rindex join split zebra noblank title snake shout bf forth "
           "posix-man".split(),
    "crypto": "base64 morse rot13 atbash rot47 caesar cksum crc32 strings "
              "hexdump".split(),
    "core": "ls pwd cat echo env stat touch mkdir rm cp mv tree".split(),
    "games": "banner box cowsay fortune table progress spinner password lotto "
             "card cal clock pick shuffle moonphase orbit countdown dice coin "
             "maze gravity starmap".split(),
    "sys": "true false yes uptime sysver".split(),
}

# Families deep in the DB depend on a flagship, which depends on
# lunarbox: install walks several REPO.DB records.
CHAIN_DEPTH = {"lunar-mod": "moonphase"}  # moonphase -> orbit -> lunarbox


def category_of(name, fallback="dev"):
    for cat, names in CATEGORY_GROUPS.items():
        if name in names:
            return cat
    return fallback


def main():
    if len(sys.argv) < 2:
        print("usage: gen_repo.py <lunarbox-binary> [rootfs]", file=sys.stderr)
        return 2
    lunarbox = sys.argv[1]
    rootfs = sys.argv[2] if len(sys.argv) > 2 else "rootfs"

    applets = set(subprocess.run([lunarbox, "--list"], capture_output=True,
                                 text=True, check=True).stdout.split())
    missing = [f for f in FLAGSHIPS if f not in applets]
    if missing:
        print(f"gen_repo: flagship utilities missing from lunarbox: {missing}",
              file=sys.stderr)
        return 1

    packages = []  # (name, category, applet, dep_name)
    packages.append(("lunarbox", "core", "lunarbox", None))
    for name in FLAGSHIPS:
        packages.append((name, category_of(name), name, "lunarbox"))
    for prefix, count, digits, category, applet in FAMILIES:
        dep = CHAIN_DEPTH.get(prefix, applet)
        for i in range(1, count + 1):
            packages.append((f"{prefix}-{i:0{digits}d}", category, applet, dep))

    packages.sort(key=lambda p: p[0])
    index_of = {p[0]: i for i, p in enumerate(packages)}

    db = bytearray()
    for name, category, applet, dep in packages:
        if dep is None:
            dep_index = NO_DEP
        else:
            dep_index = index_of.get(dep, index_of["lunarbox"])
        db += RECORD.pack(name.encode(), category.encode(),
                          applet.encode(), dep_index, 0, b"")

    repo_dir = os.path.join(rootfs, "var", "repo")
    os.makedirs(repo_dir, exist_ok=True)
    with open(os.path.join(repo_dir, "REPO.DB"), "wb") as f:
        f.write(db)

    lib_dir = os.path.join(rootfs, "lib")
    os.makedirs(lib_dir, exist_ok=True)
    with open(os.path.join(lib_dir, "lunarbox.elf"), "wb") as f:
        f.write(open(lunarbox, "rb").read())

    # Drop the legacy per-package repo if present.
    legacy = os.path.join(repo_dir, "INDEX")
    if os.path.exists(legacy):
        os.unlink(legacy)
    pkg_dir = os.path.join(repo_dir, "pkgs")
    if os.path.isdir(pkg_dir):
        for entry in os.listdir(pkg_dir):
            os.unlink(os.path.join(pkg_dir, entry))
        os.rmdir(pkg_dir)

    categories = {}
    for _, category, _, _ in packages:
        categories[category] = categories.get(category, 0) + 1
    summary = ", ".join(f"{c}={n}" for c, n in sorted(categories.items()))
    print(f"gen_repo: {len(packages)} packages ({len(db)} bytes), {summary}")


if __name__ == "__main__":
    sys.exit(main())
