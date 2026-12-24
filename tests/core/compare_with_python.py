"""Checks that the C++ core gives the same answers as tools/data/lookup.py.

  python3 tests/core/compare_with_python.py path/to/imdk_lookup [--data DIR] [--points N]

Without --data, the data files are built from tests/fixtures.
"""

import argparse
import contextlib
import io
import os
import random
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FIX = os.path.join(HERE, "..", "fixtures")
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "data"))

import build_data  # noqa: E402
import lookup  # noqa: E402


def sample_points(data, n, rng):
    """Random positions, most of them close to polygon corners and spots."""
    with open(os.path.join(data, "muni.bin"), "rb") as f:
        md = lookup.MuniData(f.read())
    with open(os.path.join(data, "spots.bin"), "rb") as f:
        sd = lookup.SpotData(f.read())
    with open(os.path.join(data, "parks.bin"), "rb") as f:
        areas = [md, lookup.ParkData(f.read())]
    pts = []
    for i in range(n):
        if i % 3 == 0:
            s = sd.spot(rng.randrange(sd.count))
            base, spread = (s["lat"], s["lon"]), 0.005
        else:
            polygons = areas[i // 3 % 2]
            v = rng.choice(polygons.ring_points(rng.randrange(polygons.ring_count)))
            base, spread = (v[0] / 1e6, v[1] / 1e6), 0.004 if i % 3 == 1 else 0.1
        pts.append(tuple(round(b + rng.uniform(-spread, spread), 6) for b in base))
    return pts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--data")
    ap.add_argument("--points", type=int, default=300)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        data = args.data
        if not data:
            data = tmp
            with contextlib.redirect_stdout(io.StringIO()):
                build_data.main(["--n03", os.path.join(FIX, "n03_sample.geojson"),
                                 "--jcc", os.path.join(FIX, "jcc_sample.csv"),
                                 "--pota", os.path.join(FIX, "pota_sample.csv"),
                                 "--sota", os.path.join(FIX, "sota_sample.csv"),
                                 "--a10", os.path.join(FIX, "a10_sample.geojson"),
                                 "--park-map", os.path.join(FIX, "parks_sample.csv"),
                                 "--out", tmp, "--today", "2026-12-21"])
        pts = sample_points(data, args.points, random.Random(args.seed))
        got = subprocess.run([args.exe, "--data", data, "--batch"], check=True, stdout=subprocess.PIPE,
                             input="".join(f"{a} {b}\n" for a, b in pts).encode()).stdout.decode("utf-8")
        want = io.StringIO()
        with contextlib.redirect_stdout(want):
            for a, b in pts:
                lookup.main(["--data", data, "--", str(a), str(b)])

    got, want = got.splitlines(), want.getvalue().splitlines()
    bad = [(i, w, g) for i, (w, g) in enumerate(zip(want, got)) if w != g]
    for i, w, g in bad[:10]:
        print(f"line {i}:\n  python: {w}\n  c++:    {g}")
    if bad or len(got) != len(want):
        sys.exit(f"{len(bad)} lines differ ({len(want)} python lines, {len(got)} c++ lines)")
    exact = sum("市区町村" in l and "推定" not in l and "該当なし" not in l for l in want)
    snapped = sum("境界付近の推定" in l for l in want)
    parks = sum(l.startswith("POTA:") and "区域内" in l for l in want)
    print(f"{len(pts)} positions agree ({exact} inside, {snapped} near a border, {parks} in a park, {len(want)} lines)")


if __name__ == "__main__":
    main()
