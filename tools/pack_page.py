#!/usr/bin/env python3
"""Gzip the Afterburner web page into data/index.html.gz (the sender serves it from LittleFS).
Usage: python tools/pack_page.py path/to/index.html"""
import gzip, os, sys

if len(sys.argv) != 2:
    sys.exit(__doc__)
src = sys.argv[1]
out_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data")
os.makedirs(out_dir, exist_ok=True)
dst = os.path.join(out_dir, "index.html.gz")
raw = open(src, "rb").read()
with open(dst, "wb") as f:
    f.write(gzip.compress(raw, 9, mtime=0))
print("%s: %d -> %d bytes (%s)" % (os.path.basename(src), len(raw), os.path.getsize(dst), dst))
if os.path.getsize(dst) > 1_300_000:
    print("WARNING: bigger than ~1.3 MB; it will not fit the default.csv data partition")
