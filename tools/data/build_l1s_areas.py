"""Writes core/src/l1s_areas.cpp: which forecast regions of QZSS L1S messages
each municipality is in, and where the volcanoes are.

  python3 tools/data/build_l1s_areas.py --muni out/muni.bin --geo DIR [--check]

DIR holds geo_eew.js, geo_weather.js, geo_tsunami.js, geo_marine.js and
geo_meta.js of QZ Crisis Watch: the forecast regions of the Japan Meteorological Agency
(予報区等GISデータ) with the region codes of the messages. Needs shapely.
--check lists municipalities that do not fit in one region.
"""

import argparse
import collections
import json
import os
import sys

import shapely
from shapely import STRtree
from shapely.geometry import Polygon, shape

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lookup  # noqa: E402

OUT = os.path.join(HERE, "..", "..", "core", "src", "l1s_areas.cpp")
COAST_DEG = 0.004   # the simplified coastlines differ by up to about 400 m
SEA_DEG = 0.05  # the sea regions end about 5 km off some coasts
COAST_LENGTH = 0.02  # a shorter shared coast (2 km) is the neighbour's


def load(geo, name):
    with open(os.path.join(geo, f"geo_{name}.js"), encoding="utf-8") as f:
        text = f.read()
    return json.loads(text[text.index("]=") + 2:text.rindex(";")])


def regions(geo, name):
    """Code -> geometry."""
    out = collections.defaultdict(list)
    for f in load(geo, name)["features"]:
        out[int(f["properties"]["c"])].append(shapely.make_valid(shape(f["geometry"])))
    return {code: shapely.union_all(parts) for code, parts in out.items()}


def municipalities(path):
    """Code -> (name, outline)."""
    with open(path, "rb") as f:
        data = lookup.MuniData(f.read())
    rings = collections.defaultdict(list)
    for i in range(data.ring_count):
        rings[data.ring(i)[0]].append(i)
    out = {}
    for m, ids in rings.items():
        polygons = []
        for i in ids:
            pts = [(x / 1e6, y / 1e6) for y, x in data.ring_points(i)]
            if len(pts) >= 3:
                p = Polygon(pts)
                polygons.append(shapely.make_valid(p.simplify(0.0005) if len(pts) > 20 else p))
        polygons.sort(key=lambda p: -p.area)
        # Hundreds of rocks make no difference; the largest rings hold the area and the coast.
        area = shapely.symmetric_difference_all(polygons[:60])
        rec = data.muni(m)
        out[rec["code"]] = (rec["pref"] + rec["name"], area)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--muni", required=True)
    ap.add_argument("--geo", required=True)
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()

    munis = municipalities(args.muni)
    meta = load(args.geo, "meta")
    composite = meta["composite"]
    sets = {}
    rows = []
    found = {code: [] for code in munis}

    for kind, name in (("Eew", "eew"), ("Weather", "weather")):
        # Shares of an area do not need the detail of the coast.
        shapes = {c: shapely.make_valid(g.simplify(0.002)) for c, g in regions(args.geo, name).items()}
        codes, tree = list(shapes), STRtree(list(shapes.values()))
        for code, (label, full) in munis.items():
            area = shapely.make_valid(full.simplify(0.001))
            if not area.area:
                area = full
            share = {}
            for i in tree.query(area):
                near = shapely.clip_by_rect(shapes[codes[i]], *area.bounds)
                part = shapely.make_valid(near).intersection(area).area / area.area
                if part > 0.02:
                    share[codes[i]] = part
            if not share:  # small islands are missing from the simplified regions
                i = tree.nearest(area.representative_point())
                share[codes[i]] = 0
            hits = [c for c, part in share.items() if part >= max(share.values()) * 0.2]
            if args.check and (max(share.values()) < 0.9 or len(hits) < len(share)):
                print(kind, code, label, {c: round(p, 2) for c, p in share.items()}, hits)
            if name == "weather":
                hits += [int(c) for c, members in composite["weather"].items() if any(str(h) in members for h in hits)]
            found[code] += [(kind, c) for c in sorted(hits)]

    seas = {c: shapely.make_valid(g.simplify(0.002)) for c, g in regions(args.geo, "marine").items()}
    sea_codes, sea_tree = list(seas), STRtree(list(seas.values()))
    shapes = regions(args.geo, "tsunami")
    codes, tree = list(shapes), STRtree(list(shapes.values()))
    for code, (label, area) in munis.items():
        zone = area.buffer(COAST_DEG, quad_segs=2)
        length = {codes[i]: shapely.clip_by_rect(shapes[codes[i]], *zone.bounds).intersection(zone).length
                  for i in tree.query(zone)}
        length = {c: v for c, v in length.items() if v > 0}
        if not length:
            continue
        hits = [c for c, v in length.items() if v >= COAST_LENGTH or v == max(length.values())]
        if args.check and len(length) > 1:
            print("Tsunami", code, label, {c: round(v, 3) for c, v in length.items()}, hits)
        hits += [int(c) for c, members in composite["tsunami"].items() if any(str(h) in members for h in hits)]
        found[code] += [("Tsunami", c) for c in sorted(hits)]
        area = area.simplify(0.002)
        reach = max(SEA_DEG, seas[sea_codes[sea_tree.nearest(area)]].distance(area) + 0.001)
        found[code] += [("Marine", c) for c in sorted(sea_codes[i] for i in sea_tree.query(area, "dwithin", reach))]

    flat = []
    for code in sorted(found):
        key = tuple(found[code])
        if key not in sets:
            sets[key] = (len(flat), len(key))
            flat += key
        rows.append((code, *sets[key]))

    out = ["// Generated by tools/data/build_l1s_areas.py. Do not edit.", "//",
           "// Made from the forecast regions (予報区等GISデータ) of the Japan Meteorological",
           "// Agency and the municipalities of 国土数値情報; see THIRD_PARTY_NOTICES.md.",
           '#include "l1s_areas.h"', "", "#include <iterator>", "", "namespace imdk::l1s {", "",
           "const RegionCode kRegionCodes[] = {"]
    out += [f"    {{AreaKind::{kind}, {c}}}," for kind, c in flat]
    out += ["};", "", "const MuniRegions kMuniRegions[] = {"]
    out += [f"    {{{code}, {first}, {count}}}," for code, first, count in rows]
    out += ["};", "const size_t kMuniRegionCount = std::size(kMuniRegions);", "",
            "const Volcano kVolcanoes[] = {"]
    out += [f"    {{{c}, {float(lat)}f, {float(lon)}f}}," for c, (lat, lon) in sorted(meta["volcano"].items(), key=lambda v: int(v[0]))]
    out += ["};", "const size_t kVolcanoCount = std::size(kVolcanoes);", "", "}  // namespace imdk::l1s", ""]
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    print(f"{len(rows)} municipalities, {len(sets)} different sets, {len(flat)} codes")
    missing = [c for c in found if not any(k == "Weather" for k, _ in found[c])]
    print("without a weather region:", missing)


if __name__ == "__main__":
    main()
