#!/usr/bin/env python3
"""Ambil hanya firmware yang memang diminta modul driver dari linux-firmware.

    pick-firmware.py REPO TAG GIT_URL LIST DEST

REPO    : direktori clone linux-firmware (sparse, dibuat bila belum ada)
LIST    : berkas berisi nama firmware (hasil `modinfo -F firmware`), satu per baris
DEST    : direktori tujuan (isi menjadi /lib/firmware)

Link yang didefinisikan di WHENCE ("Link: a -> b") ikut diselesaikan, dan
berkas lisensi untuk setiap folder vendor yang dipakai ikut disalin.
"""
import fnmatch
import os
import posixpath
import re
import shutil
import subprocess
import sys

repo, tag, url, listfile, dest = sys.argv[1:6]
SKIP_PREFIX = ("nvidia/",)      # GSP NVIDIA sangat besar; nouveau dipakai hanya untuk GPU lama


def git(*a, **kw):
    return subprocess.run(["git", "-C", repo, *a], check=True, text=True,
                          stdout=subprocess.PIPE, **kw).stdout


stamp = os.path.join(repo, ".senja-tag")
if not (os.path.isdir(os.path.join(repo, ".git")) and open(stamp).read().strip() == tag
        if os.path.exists(stamp) else False):
    shutil.rmtree(repo, ignore_errors=True)
    subprocess.run(["git", "clone", "-q", "--depth", "1", "--branch", tag,
                    "--filter=blob:none", "--no-checkout", url, repo], check=True)
    open(stamp, "w").write(tag + "\n")

files = set(git("ls-tree", "-r", "--name-only", "HEAD").split("\n")) - {""}
git("sparse-checkout", "set", "--no-cone", "/WHENCE")
git("checkout", "-q", "HEAD")
links = {}
for line in open(os.path.join(repo, "WHENCE"), encoding="utf-8", errors="replace"):
    m = re.match(r"^Link:\s*(\S+)\s*->\s*(\S+)", line)
    if m:
        links[m.group(1)] = posixpath.normpath(posixpath.join(posixpath.dirname(m.group(1)), m.group(2)))

wanted = sorted({l.strip() for l in open(listfile) if l.strip()})
pick = {}            # nama di /lib/firmware -> path nyata di repo
missing = []
for name in wanted:
    if name.startswith(SKIP_PREFIX):
        continue
    names = [name]
    if any(c in name for c in "*?["):
        names = sorted(n for n in set(files) | set(links) if fnmatch.fnmatch(n, name))
    for n in names:
        real, hops = n, 0
        while real in links and hops < 8:
            real, hops = links[real], hops + 1
        if real in files:
            pick[n] = real
        else:
            missing.append(n)

vendors = sorted({n.split("/")[0] for n in pick})
lic = sorted(f for f in files if "/" not in f and re.match(r"LICEN[CS]E", f)
             and any(v.lower() in f.lower() for v in vendors))
git("sparse-checkout", "set", "--no-cone", "/WHENCE", *("/" + p for p in sorted(set(pick.values()) | set(lic))))
git("checkout", "-q", "HEAD")

shutil.rmtree(dest, ignore_errors=True)
os.makedirs(dest)
total = 0
for n, real in pick.items():
    d = os.path.join(dest, n)
    os.makedirs(os.path.dirname(d), exist_ok=True)
    shutil.copyfile(os.path.join(repo, real), d)
    total += os.path.getsize(d)
for f in lic + ["WHENCE"]:
    shutil.copyfile(os.path.join(repo, f), os.path.join(dest, f))

print(f"  firmware: {len(pick)} berkas, {total / 1048576:.1f} MB "
      f"({', '.join(vendors)}); tidak ada di {tag}: {len(missing)}")
for v in vendors:
    s = sum(os.path.getsize(os.path.join(dest, n)) for n in pick if n.startswith(v + "/"))
    print(f"    {v:10s} {s / 1048576:6.1f} MB")
