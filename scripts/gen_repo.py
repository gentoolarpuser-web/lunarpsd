#!/usr/bin/env python3
"""Generate the lpkg repository for LunarPSD.

Every applet of the lunarbox multicall binary becomes one installable
.lpkg package (a POSIX ustar tar with PKGINFO, bin/<applet> and
share/doc/<applet>.txt), plus the `lunarbox` runtime package and a
`lunar-extras` meta package. The package list is derived from the
binary itself (`lunarbox --list`), so it always matches the toolset.

Usage: gen_repo.py <path-to-lunarbox> [rootfs-dir]
"""

import io
import os
import subprocess
import sys
import tarfile

VERSION = "0.6.0"
MTIME = 1735689600  # deterministic archives

CATEGORY_GROUPS = {
    "math": "fib prime pow gcd lcm factor sqrt seq sum max min abs isodd iseven "
            "bitcount binary octal dectohex hextodec hex calc rand".split(),
    "text": "wc head tail grep sort uniq tr cut rev nl tac tee upper lower "
            "capitalize trim repeat wrap indent dedent pad squeeze replace "
            "substr count charfreq wordfreq linelen maxlen palindrome vowels "
            "isupper islower isdigit isalpha isalnum first last nth index "
            "rindex join split zebra noblank title snake shout".split(),
    "encoding": "base64 morse rot13 atbash rot47 caesar cksum strings hexdump".split(),
    "filesystem": "ls pwd cat echo env stat touch mkdir rm cp mv".split(),
    "fun": "banner box cowsay fortune table progress spinner password lotto "
           "card cal clock pick shuffle moonphase orbit countdown dice coin".split(),
    "system": "true false yes uptime sysver".split(),
}

DESCRIPTIONS = {
    "hello": "Print a greeting from a Linux binary",
    "calc": "Evaluate an integer expression (dec/hex, + - * / %, parens)",
    "fib": "Print the first N Fibonacci numbers",
    "prime": "List primes up to N",
    "hex": "Convert between decimal and hexadecimal",
    "ascii": "Show the printable ASCII table",
    "banner": "Render text as a blocky 3x5 banner",
    "sysver": "Print the LunarPSD system configuration",
    "uptime": "Print seconds since boot via sysinfo",
    "echo": "Print arguments",
    "cat": "Print files (or stdin)",
    "ls": "List a directory",
    "wc": "Count lines, words and bytes",
    "head": "Print the first lines",
    "tail": "Print the last lines",
    "grep": "Print lines matching a pattern",
    "sort": "Sort lines",
    "uniq": "Collapse repeated adjacent lines",
    "tr": "Translate or delete characters",
    "cut": "Select columns or fields",
    "rev": "Reverse input",
    "yes": "Repeat a line forever",
    "true": "Do nothing, succeed",
    "false": "Do nothing, fail",
    "pwd": "Print the working directory",
    "env": "Print the environment",
    "stat": "Show file size and type",
    "touch": "Create an empty file",
    "mkdir": "Create a directory",
    "rm": "Remove files",
    "cp": "Copy files",
    "mv": "Move files",
    "hexdump": "Hex + ASCII dump",
    "strings": "Extract printable strings",
    "cksum": "Print a CRC32 checksum",
    "rot13": "ROT13-encode input",
    "base64": "Base64-encode input",
    "morse": "Encode text as Morse",
    "dice": "Roll dice",
    "coin": "Flip a coin",
    "moonphase": "Show the moon phase",
    "orbit": "Draw an orbit diagram",
    "countdown": "Count down to liftoff",
}

DEPS = {
    "lunarbox": [],
    "lunar-extras": ["banner", "moonphase", "cowsay"],
    "moonphase": ["orbit"],
    "sysver": ["uptime"],
}


def category_of(name):
    for cat, names in CATEGORY_GROUPS.items():
        if name in names:
            return cat
    return "misc"


def add_bytes(tar, name, data, mode):
    info = tarfile.TarInfo(name)
    info.size = len(data)
    info.mode = mode
    info.mtime = MTIME
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    tar.addfile(info, io.BytesIO(data))


def pkginfo(name, category, description, depends):
    lines = [
        f"name = {name}",
        f"version = {VERSION}",
        f"category = {category}",
        f"description = {description}",
        f"depends = {','.join(depends) if depends else 'none'}",
        "",
    ]
    return "\n".join(lines).encode()


def build_package(pkg_dir, name, category, description, depends, files):
    """files: list of (path-in-package, bytes, mode)."""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        add_bytes(tar, "PKGINFO", pkginfo(name, category, description, depends), 0o644)
        for path, data, mode in files:
            add_bytes(tar, path, data, mode)
    with open(os.path.join(pkg_dir, name + ".lpkg"), "wb") as f:
        f.write(buf.getvalue())
    return len(buf.getvalue())


def main():
    if len(sys.argv) < 2:
        print("usage: gen_repo.py <lunarbox-binary> [rootfs]", file=sys.stderr)
        return 2
    lunarbox = sys.argv[1]
    rootfs = sys.argv[2] if len(sys.argv) > 2 else "rootfs"
    repo = os.path.join(rootfs, "var", "repo")
    pkg_dir = os.path.join(repo, "pkgs")
    os.makedirs(pkg_dir, exist_ok=True)
    for stale in os.listdir(pkg_dir):
        if stale.endswith(".lpkg"):
            os.unlink(os.path.join(pkg_dir, stale))

    names = subprocess.run([lunarbox, "--list"], capture_output=True,
                           text=True, check=True).stdout.split()
    if len(names) < 100:
        print(f"gen_repo: only {len(names)} applets found", file=sys.stderr)
        return 1

    binary = open(lunarbox, "rb").read()
    index = []
    total = 0

    for name in names:
        category = category_of(name)
        description = DESCRIPTIONS.get(name, f"{name} - lunarbox applet")
        depends = DEPS.get(name, ["lunarbox"])
        doc = (f"{name} ({category})\n"
               f"Part of the LunarPSD lunarbox toolset.\n"
               f"Run `{name} --help`-style usage by calling {name} with no args.\n").encode()
        total += build_package(pkg_dir, name, category, description, depends, [
            (f"bin/{name}", binary, 0o755),
            (f"share/doc/{name}.txt", doc, 0o644),
        ])
        index.append((name, category, depends, description))

    # The runtime itself + a meta package that pulls in several tools.
    total += build_package(pkg_dir, "lunarbox", "base",
                           "Multicall userland runtime (all applets)", [], [
        ("bin/lunarbox", binary, 0o755),
        ("share/doc/lunarbox.txt",
         b"lunarbox is the LunarPSD multicall userland.\n"
         b"Invoke applets via argv[0] or `lunarbox <applet>`.\n", 0o644),
    ])
    index.append(("lunarbox", "base", [], "Multicall userland runtime"))
    total += build_package(pkg_dir, "lunar-extras", "meta",
                           "Meta package: banner, moonphase, cowsay",
                           DEPS["lunar-extras"], [])
    index.append(("lunar-extras", "meta", DEPS["lunar-extras"],
                  "Meta package: banner, moonphase, cowsay"))

    with open(os.path.join(repo, "INDEX"), "w") as f:
        for name, category, depends, description in index:
            f.write(f"{name}|{VERSION}|{category}|"
                    f"{','.join(depends) if depends else '-'}|{description}\n")

    print(f"gen_repo: {len(index)} packages, {total} bytes of .lpkg archives")


if __name__ == "__main__":
    sys.exit(main())
