#!/usr/bin/env python3
"""Rebuild a screen from a CVK_UI_TRACE file: each quad gets the part of its texture (CVK_DUMP_TEX png, found by
address) its UVs name, at the position its vertices and ubo stage 0 #1 give. Writes <trace>.png (1280x720) and
<trace>.quads.txt (one line per quad: draw, texture address, screen rect, uv rect)."""
import glob
import os
import re
import sys
import tempfile

from PIL import Image

W, H = 1280, 720


def parse(path):
    draws, cur = [], None
    for line in open(path):
        if line.startswith("draw "):
            cur = {"n": int(line.split()[1].rstrip(":")), "tex": None, "pos": [], "uv": [], "m": None, "col": (1, 1, 1, 1)}
            draws.append(cur)
        elif cur is None:
            continue
        elif "tex[0] =" in line:
            cur["tex"] = line.split()[2]
        elif "all attr 0:" in line:
            cur["pos"] = [tuple(map(float, p.split(","))) for p in line.split(":", 1)[1].split()]
        elif "all attr 5:" in line:
            cur["uv"] = [tuple(map(float, p.split(","))) for p in line.split(":", 1)[1].split()]
        elif "ubo stage 0 #1:" in line:
            cur["m"] = list(map(float, line.split(":", 1)[1].split("|")[0].split()))
        elif re.search(r"attr 14 fmt \S+ v\d+:", line) and cur["col"] == (1, 1, 1, 1):
            cur["col"] = tuple(map(float, line.split(":", 1)[1].split("|")[0].split()))
    return draws


def main(trace, dump_dir):
    pngs = {}
    for f in glob.glob(dump_dir + "/*.png"):
        parts = f.rsplit("/", 1)[1].split("_")
        if len(parts) >= 4:
            pngs.setdefault(parts[1], f)
    cache, canvas, out = {}, Image.new("RGBA", (W, H), (40, 40, 60, 255)), []
    for d in parse(trace):
        if not d["tex"] or not d["m"] or len(d["pos"]) < 4 or len(d["uv"]) < 4 or d["tex"] not in pngs:
            continue
        if d["tex"] not in cache:
            cache[d["tex"]] = Image.open(pngs[d["tex"]]).convert("RGBA")
        img, m = cache[d["tex"]], d["m"]
        for q in range(0, min(len(d["pos"]), len(d["uv"])) - 3, 4):
            ps = [(m[0] * x + m[1] * y + m[3], m[4] * x + m[5] * y + m[7]) for x, y in d["pos"][q:q + 4]]
            us = d["uv"][q:q + 4]
            x0, x1 = min(p[0] for p in ps), max(p[0] for p in ps)
            y0, y1 = min(p[1] for p in ps), max(p[1] for p in ps)
            u0, u1 = min(u[0] for u in us), max(u[0] for u in us)
            v0, v1 = min(u[1] for u in us), max(u[1] for u in us)
            out.append(f"draw {d['n']} tex {d['tex']} screen {x0:.0f},{y0:.0f}-{x1:.0f},{y1:.0f} "
                       f"uv {u0 * img.width:.0f},{v0 * img.height:.0f}-{u1 * img.width:.0f},{v1 * img.height:.0f}")
            w, h = int(x1 - x0), int(y1 - y0)
            if w < 1 or h < 1 or w > W * 2 or h > H * 2 or u1 <= u0 or v1 <= v0:
                continue
            crop = img.crop((int(u0 * img.width), int(v0 * img.height), max(int(u1 * img.width), int(u0 * img.width) + 1),
                             max(int(v1 * img.height), int(v0 * img.height) + 1))).resize((w, h))
            col = [max(0.0, min(1.0, c)) for c in d["col"]]
            chans = [ch.point(lambda v, k=col[i]: int(v * k)) for i, ch in enumerate(crop.split())]
            crop = Image.merge("RGBA", chans)
            canvas.alpha_composite(crop, (int(x0), int(y0)))
    canvas.save(trace + ".png")
    open(trace + ".quads.txt", "w").write("\n".join(out) + "\n")
    print(trace + ".png", len(out), "quads")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else os.path.join(tempfile.gettempdir(), "cereza_dump"))
