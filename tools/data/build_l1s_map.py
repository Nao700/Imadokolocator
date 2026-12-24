"""Writes data/l1s_map.bin: the outlines for showing the areas of QZSS L1S
messages on a map. The format is described in docs/data-format.md.

  python3 tools/data/build_l1s_map.py --geo DIR

DIR holds the geo_*.js files of QZ Crisis Watch, as for build_l1s_areas.py.
Needs shapely 2.1.
"""

import argparse
import collections
import os
import struct
import sys

import shapely
from shapely.geometry import shape

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from build_l1s_areas import load  # noqa: E402

OUT = os.path.join(HERE, "..", "..", "data", "l1s_map.bin")
MAGIC = b"IMDKLMAP"
VERSION = 1
HEADER = struct.Struct("<8sHHIIIII")  # magic, version, reserved, shapes, rings, off_shapes, off_rings, off_coords
SHAPE = struct.Struct("<BBHIII")      # kind, closed, reserved, code, first ring, rings
RING = struct.Struct("<iiiiII")       # min lat, min lon, max lat, max lon, offset, points; millidegrees

# The numbers are those of imdk::AreaKind; 0 is the land of the other countries.
LAND, PREFECTURE, CITY, EEW, WEATHER, TSUNAMI, MARINE = 0, 1, 3, 4, 5, 6, 7
# Tolerances in degrees; 0.003 is about 300 m.
LAYERS = [(PREFECTURE, "pref", 0.003), (CITY, "city", 0.003), (EEW, "eew", 0.004), (WEATHER, "weather", 0.004),
          (TSUNAMI, "tsunami", 0.004), (MARINE, "marine", 0.004)]
WORLD = (95, -5, 180, 65)  # as far as typhoons and distant earthquakes are of interest


def varint(v):
    v = v << 1 if v >= 0 else (-v << 1) - 1
    out = bytearray()
    while v > 127:
        out.append(v & 127 | 128)
        v >>= 7
    out.append(v)
    return bytes(out)


def rings(g):
    """The outlines of polygons, or the lines."""
    for part in shapely.get_parts(g):
        if part.geom_type == "Polygon":
            yield from (r.coords for r in (part.exterior, *part.interiors))
        elif part.geom_type == "LineString":
            yield part.coords


def polygons(g):
    """Valid, and without the lines and points that repairing can leave."""
    parts = shapely.get_parts(shapely.make_valid(g))
    flat = [q for p in parts for q in shapely.get_parts(p) if q.geom_type == "Polygon"]
    return shapely.multipolygons(flat)


class Writer:
    def __init__(self):
        self.shapes, self.rings, self.coords = [], [], bytearray()
        self.known = {}

    def ring(self, points, closed):
        points = [(round(y * 1000), round(x * 1000)) for x, y in points]
        points = [p for i, p in enumerate(points) if i == 0 or p != points[i - 1]]
        if closed and points[0] == points[-1]:
            points.pop()
        if len(points) < (3 if closed else 2):
            return None
        key = tuple(points)
        if key not in self.known:  # combined regions share the outlines of their parts
            lats, lons = [p[0] for p in points], [p[1] for p in points]
            self.known[key] = RING.pack(min(lats), min(lons), max(lats), max(lons), len(self.coords), len(points))
            last = (0, 0)
            for p in points:
                self.coords += varint(p[0] - last[0]) + varint(p[1] - last[1])
                last = p
        return self.known[key]

    def add(self, kind, code, geometries, closed):
        found = [r for g in geometries for r in (self.ring(p, closed) for p in rings(g)) if r]
        if found:
            self.shapes.append((kind, closed, code, len(self.rings), len(found)))
            self.rings += found
        else:
            print("nothing left of", kind, code)

    def save(self, path):
        self.shapes.sort(key=lambda s: (s[0], s[2]))
        off_shapes = HEADER.size
        off_rings = off_shapes + SHAPE.size * len(self.shapes)
        off_coords = off_rings + RING.size * len(self.rings)
        with open(path, "wb") as f:
            f.write(HEADER.pack(MAGIC, VERSION, 0, len(self.shapes), len(self.rings), off_shapes, off_rings, off_coords))
            for kind, closed, code, first, count in self.shapes:
                f.write(SHAPE.pack(kind, closed, 0, code, first, count))
            f.write(b"".join(self.rings) + self.coords)
        print(f"{len(self.shapes)} shapes, {len(self.rings)} rings, {off_coords + len(self.coords)} bytes")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--geo", required=True)
    args = ap.parse_args()
    out = Writer()
    composite = load(args.geo, "meta")["composite"]

    for kind, name, tolerance in LAYERS:
        parts = collections.defaultdict(list)
        for f in load(args.geo, name)["features"]:
            code = int(f["properties"]["c"])
            parts[code // 100 if kind == CITY else code].append(shape(f["geometry"]))
        codes = [c for c in parts for _ in parts[c]]
        flat = [g for c in parts for g in parts[c]]
        if kind == TSUNAMI:
            slim = [g.simplify(tolerance) for g in flat]
        else:
            slim = []
            # Simplifying them together keeps neighbours in contact. The combined
            # regions lie over their parts and are done on their own.
            combined = (lambda c: kind == EEW and c >= 57 or kind == MARINE and c % 100 == 0)
            for group in (False, True):
                ids = [i for i, c in enumerate(codes) if combined(c) == group]
                if ids:
                    done = shapely.coverage_simplify([polygons(flat[i]) for i in ids], tolerance)
                    slim += [(i, g) for i, g in zip(ids, done)]
            slim = [g for _, g in sorted(slim, key=lambda v: v[0])]
        shapes = collections.defaultdict(list)
        for code, g in zip(codes, slim):
            shapes[code].append(g)
        for code, members in composite.get(name, {}).items():
            if int(code) not in shapes:
                shapes[int(code)] = [g for m in members for g in shapes[int(m)]]
        for code, geometries in shapes.items():
            out.add(kind, code, geometries, kind != TSUNAMI)
        if kind == PREFECTURE:
            japan = shapely.union_all(slim)

    shapely.prepare(japan)
    land = [shapely.make_valid(shape(f["geometry"])) for f in load(args.geo, "land")["features"]]
    land = [shapely.clip_by_rect(g, *WORLD) for g in land]
    # Coarse copies of the Japanese islands would show behind the good ones.
    land = [g.simplify(0.02) for g in land if g.area > 0.002 and not japan.intersects(g.representative_point())
            and g.intersection(japan).area < 0.3 * g.area]
    out.add(LAND, 0, land, True)
    out.save(OUT)


if __name__ == "__main__":
    main()
