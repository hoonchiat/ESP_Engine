#!/usr/bin/env python3
# gzip_asset.py <in> <out> - compress one web asset for embedding (same input, same bytes).
import gzip, sys

with open(sys.argv[1], "rb") as f, open(sys.argv[2], "wb") as o:
    o.write(gzip.compress(f.read(), 9, mtime=0))
