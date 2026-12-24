#!/usr/bin/env python3
"""Reference reader for muni.bin / spots.bin.

Prints, for a latitude and longitude, the municipality with its JCC / JCG
number, the POTA park and SOTA summit you are probably at, and the nearest
spots with bearing and distance. The C / C++ core in step 2 must give the
same answers as this script.

  python3 tools/data/lookup.py --data out/ 35.6812 139.7671
"""

import argparse
import bisect
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imdk_format as F  # noqa: E402


class MuniData:
    MAGIC = F.MUNI_MAGIC

    def __init__(self, blob):
        self.b = blob
        h = F.MUNI_HEADER.unpack_from(blob, 0)
        (magic, ver, _, self.muni_count, self.ring_count,
         self.lat0, self.lon0, self.cell, self.rows, self.cols,
         self.off_muni, self.off_rings, self.off_grid, self.off_list,
         self.off_coords, self.off_strings) = h
        if magic != self.MAGIC or ver != F.FORMAT_VERSION:
            raise ValueError("not a data file of a supported version")
        self._ring_cache = {}

    def muni(self, i):
        code, p, n, num, kind = F.MUNI_RECORD.unpack_from(self.b, self.off_muni + i * F.MUNI_RECORD.size)
        s = self.off_strings
        return {"code": code, "pref": F.read_cstr(self.b, s, p), "name": F.read_cstr(self.b, s, n),
                "number": F.read_cstr(self.b, s, num), "kind": F.KIND_NAMES[kind]}

    def ring(self, i):
        return F.RING_RECORD.unpack_from(self.b, self.off_rings + i * F.RING_RECORD.size)

    def ring_points(self, i):
        pts = self._ring_cache.get(i)
        if pts is None:
            _, _, _, _, _, off, n = self.ring(i)
            pts = F.decode_ring(self.b, self.off_coords + off, n)
            self._ring_cache[i] = pts
        return pts

    def _cell(self, r, c):
        if not (0 <= r < self.rows and 0 <= c < self.cols):
            return []
        k = r * self.cols + c
        start, end = (int.from_bytes(self.b[self.off_grid + 4 * j:self.off_grid + 4 * j + 4], "little")
                      for j in (k, k + 1))
        return [int.from_bytes(self.b[self.off_list + 4 * j:self.off_list + 4 * j + 4], "little")
                for j in range(start, end)]

    def cell_rings(self, lat, lon, around=0):
        """Rings listed in the grid cell of the point, or also in the cells
        `around` steps away (used for snapping near the edge of a cell)."""
        r = (lat - self.lat0) // self.cell
        c = (lon - self.lon0) // self.cell
        out = set()
        for dr in range(-around, around + 1):
            for dc in range(-around, around + 1):
                out.update(self._cell(r + dr, c + dc))
        return sorted(out)

    @staticmethod
    def _crossings(pts, lat, lon):
        inside = False
        n = len(pts)
        j = n - 1
        for i in range(n):
            yi, xi = pts[i]
            yj, xj = pts[j]
            if (yi > lat) != (yj > lat):
                x = xi + (lat - yi) * (xj - xi) / (yj - yi)
                if lon < x:
                    inside = not inside
            j = i
        return inside

    @staticmethod
    def _seg_dist_m(lat, lon, a, b):
        # Local equirectangular projection around the query point, in metres.
        k = math.cos(math.radians(F.from_micro(lat)))
        m = math.pi * F.EARTH_RADIUS_M / 180 / 1_000_000
        ax, ay = (a[1] - lon) * k * m, (a[0] - lat) * m
        bx, by = (b[1] - lon) * k * m, (b[0] - lat) * m
        dx, dy = bx - ax, by - ay
        L = dx * dx + dy * dy
        t = 0.0 if L == 0 else max(0.0, min(1.0, -(ax * dx + ay * dy) / L))
        return math.hypot(ax + t * dx, ay + t * dy)

    def locate(self, lat_deg, lon_deg, snap_m=300.0):
        """Return (muni dict, exact). Off-shore points within snap_m of a
        border snap to the nearest municipality (exact=False)."""
        lat, lon = F.to_micro(lat_deg), F.to_micro(lon_deg)
        cand = self.cell_rings(lat, lon)
        parity = {}
        for ri in cand:
            mi, a, b, c, d, _, _ = self.ring(ri)
            if a <= lat <= c and b <= lon <= d:
                if self._crossings(self.ring_points(ri), lat, lon):
                    parity[mi] = not parity.get(mi, False)
        hits = [mi for mi, v in parity.items() if v]
        if hits:
            return self.muni(min(hits)), True
        best, best_m = snap_m, None
        # The snap distance is far smaller than a cell, so neighbours suffice.
        for ri in self.cell_rings(lat, lon, around=1):
            pts = self.ring_points(ri)
            mi = self.ring(ri)[0]
            for i in range(len(pts)):
                d = self._seg_dist_m(lat, lon, pts[i - 1], pts[i])
                if d < best:
                    best, best_m = d, mi
        if best_m is None:
            return None, False
        return self.muni(best_m), False


class ParkData(MuniData):
    """parks.bin: the areas of natural parks. Same layout as muni.bin."""
    MAGIC = F.PARK_MAGIC

    def record(self, i):
        flags, _, name, ref, _ = F.MUNI_RECORD.unpack_from(self.b, self.off_muni + i * F.MUNI_RECORD.size)
        return {"ref": F.read_cstr(self.b, self.off_strings, ref), "changed": bool(flags & F.PARK_CHANGED),
                "name": F.read_cstr(self.b, self.off_strings, name)}

    def refs(self):
        return {self.record(i)["ref"] for i in range(self.muni_count)}

    def changed_refs(self):
        return {r["ref"] for r in map(self.record, range(self.muni_count)) if r["changed"]}

    def nearby(self, lat_deg, lon_deg, radius_m):
        """Parks whose area is within radius_m. distance_m is 0 inside, else to
        the nearest point of the edge, which gives lat, lon and bearing."""
        lat, lon = F.to_micro(lat_deg), F.to_micro(lon_deg)
        k = math.cos(math.radians(lat_deg))
        m = math.pi * F.EARTH_RADIUS_M / 180 / 1_000_000
        pad_lat = radius_m * 10
        pad_lon = pad_lat / max(k, 0.01)
        found = {}  # park -> [inside, distance, dx, dy]
        for ri in range(self.ring_count):
            pi, a, b, c, d, _, _ = self.ring(ri)
            if lat < a - pad_lat or lat > c + pad_lat or lon < b - pad_lon or lon > d + pad_lon:
                continue
            pts = self.ring_points(ri)
            f = found.setdefault(pi, [False, math.inf, 0.0, 0.0])
            if self._crossings(pts, lat, lon):
                f[0] = not f[0]
            for i in range(len(pts)):
                p, q = pts[i - 1], pts[i]
                ax, ay = (p[1] - lon) * k * m, (p[0] - lat) * m
                dx, dy = (q[1] - lon) * k * m - ax, (q[0] - lat) * m - ay
                L = dx * dx + dy * dy
                t = 0.0 if L == 0 else max(0.0, min(1.0, -(ax * dx + ay * dy) / L))
                x, y = ax + t * dx, ay + t * dy
                dist = math.hypot(x, y)
                if dist < f[1]:
                    f[1:] = dist, x, y
        out = []
        for pi, (inside, dist, x, y) in sorted(found.items()):
            if not inside and dist > radius_m:
                continue
            s = {"type": "POTA", "points": 0, "alt": None, "area": "", "has_area": True, "inside": inside,
                 **self.record(pi)}
            s["lat"] = lat_deg if inside else lat_deg + y / m / 1_000_000
            s["lon"] = lon_deg if inside else lon_deg + x / m / k / 1_000_000
            s["distance_m"] = 0.0 if inside else dist
            s["bearing"] = 0.0 if inside else F.bearing_deg(lat_deg, lon_deg, s["lat"], s["lon"])
            out.append(s)
        return out


class SpotData:
    def __init__(self, blob):
        self.b = blob
        magic, ver, _, self.count, self.off_rec, self.off_str = F.SPOT_HEADER.unpack_from(blob, 0)
        if magic != F.SPOT_MAGIC or ver != F.FORMAT_VERSION:
            raise ValueError("not a spots.bin of a supported version")
        self.lats = [F.SPOT_RECORD.unpack_from(blob, self.off_rec + i * F.SPOT_RECORD.size)[0]
                     for i in range(self.count)]

    def spot(self, i):
        lat, lon, t, pts, alt, ref, name, area = F.SPOT_RECORD.unpack_from(
            self.b, self.off_rec + i * F.SPOT_RECORD.size)
        s = self.off_str
        return {"type": F.SPOT_TYPE_NAMES.get(t, "?"), "lat": F.from_micro(lat), "lon": F.from_micro(lon),
                "points": pts, "alt": None if alt == F.ALT_UNKNOWN else alt,
                "ref": F.read_cstr(self.b, s, ref), "name": F.read_cstr(self.b, s, name),
                "area": F.read_cstr(self.b, s, area)}

    def nearby(self, lat, lon, radius_m, types=None):
        """Spots within radius_m, nearest first, with distance and bearing."""
        dlat = F.to_micro(radius_m / 111_000.0)
        q = F.to_micro(lat)
        lo = bisect.bisect_left(self.lats, q - dlat)
        hi = bisect.bisect_right(self.lats, q + dlat)
        out = []
        for i in range(lo, hi):
            s = self.spot(i)
            if types and s["type"] not in types:
                continue
            d = F.distance_m(lat, lon, s["lat"], s["lon"])
            if d <= radius_m:
                s["distance_m"] = d
                s["bearing"] = F.bearing_deg(lat, lon, s["lat"], s["lon"])
                out.append(s)
        out.sort(key=lambda s: s["distance_m"])
        return out


def pota_here(spots, parks, lat, lon, point_m=500.0, edge_m=100.0):
    """Parks you are probably at: by area where it is known, else by the
    reference point. Areas that have changed count by either."""
    out = parks.nearby(lat, lon, edge_m) if parks else []
    refs = {s["ref"] for s in out}
    fixed = parks.refs() - parks.changed_refs() if parks else set()
    out += [s for s in spots.nearby(lat, lon, point_m, {"POTA"}) if s["ref"] not in refs | fixed]
    return sorted(out, key=lambda s: s["distance_m"])


def around(spots, parks, lat, lon, radius_m):
    """Spots by point, and parks with a known area by the distance to it."""
    out = parks.nearby(lat, lon, radius_m) if parks else []
    refs = parks.refs() if parks else set()
    out += [s for s in spots.nearby(lat, lon, radius_m) if s["ref"] not in refs]
    return sorted(out, key=lambda s: s["distance_m"])


def _fmt_dist(m):
    return f"{m:.0f} m" if m < 1000 else f"{m / 1000:.1f} km"


def _fmt_place(s):
    if s.get("inside"):
        return "区域内"
    return ("区域の端まで " if s.get("has_area") else "") + _fmt_dist(s["distance_m"])


def main(argv=None):
    ap = argparse.ArgumentParser(description="Look up a position in the offline data")
    ap.add_argument("--data", required=True, help="folder with muni.bin / spots.bin")
    ap.add_argument("--radius", type=float, default=20.0, help="nearby spots radius in km (default 20)")
    ap.add_argument("--max", type=int, default=10, help="nearby spots to list (default 10)")
    ap.add_argument("--pota-m", type=float, default=500.0,
                    help="treat the nearest park within this many metres as 'here' (default 500)")
    ap.add_argument("--sota-m", type=float, default=200.0,
                    help="treat the nearest summit within this many metres as 'here' (default 200)")
    ap.add_argument("lat", type=float)
    ap.add_argument("lon", type=float)
    args = ap.parse_args(argv)

    muni_path = os.path.join(args.data, "muni.bin")
    if os.path.exists(muni_path):
        with open(muni_path, "rb") as f:
            md = MuniData(f.read())
        m, exact = md.locate(args.lat, args.lon)
        if m:
            num = f"{m['kind']} {m['number']}" if m["number"] else "JCC/JCG なし"
            note = "" if exact else "（境界付近の推定）"
            print(f"市区町村: {m['pref']}{m['name']}  {num}{note}")
        else:
            print("市区町村: 該当なし")

    spot_path = os.path.join(args.data, "spots.bin")
    if os.path.exists(spot_path):
        with open(spot_path, "rb") as f:
            sd = SpotData(f.read())
        pd = None
        park_path = os.path.join(args.data, "parks.bin")
        if os.path.exists(park_path):
            with open(park_path, "rb") as f:
                pd = ParkData(f.read())
        here = pota_here(sd, pd, args.lat, args.lon, args.pota_m)
        print("POTA: " + (" / ".join(f"{s['ref']} {s['name']}（{_fmt_place(s)}）" for s in here) or "なし"))
        here = sd.nearby(args.lat, args.lon, args.sota_m, {"SOTA"})[:1]
        print("SOTA: " + (" / ".join(f"{s['ref']} {s['name']}（{_fmt_place(s)}）" for s in here) or "なし"))
        print(f"周辺 {args.radius:g} km 以内:")
        for s in around(sd, pd, args.lat, args.lon, args.radius * 1000)[:args.max]:
            alt = f" {s['alt']}m" if s["alt"] is not None else ""
            way = "" if s.get("inside") else f"{F.compass_point(s['bearing']):>3} {s['bearing']:5.1f}°  "
            print(f"  {s['type']} {s['ref']:<12} {s['name']}{alt}  {way}{_fmt_place(s)}")


if __name__ == "__main__":
    main()
