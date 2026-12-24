#!/usr/bin/env python3
"""Build the offline data files for imadoko-locator.

Inputs (see docs/data-sources.md):
  --n03   国土数値情報 行政区域データ (N03), GeoJSON or Shapefile (.shp, needs pyshp)
  --numbers  JCC / JCG number of each municipality (default data/muni_numbers.csv)
  --jcc   a table by name instead, CSV with columns pref,name,number[,kind]
  --pota  POTA park list (all_parks_ext.csv)
  --sota  SOTA summit list (summitslist.csv)
  --a10   国土数値情報 自然公園地域データ (A10), 2010 edition, ZIPs per prefecture (needs pyshp)

Outputs in --out:
  muni.bin   municipality polygons with names and JCC / JCG numbers
  spots.bin  POTA parks and SOTA summits as points
  parks.bin  areas of the natural parks among the POTA parks

Only the standard library is needed, except pyshp for Shapefile and A10 input.
"""

import argparse
import csv
import datetime
import io
import json
import os
import struct
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imdk_format as F  # noqa: E402

# Rough bounding box of Japan, used as the default filter for spots.
JAPAN_BBOX = (20.0, 122.0, 46.5, 154.5)  # min_lat, min_lon, max_lat, max_lon


# ---------------------------------------------------------------- N03 input

def _rings_from_geometry(geom):
    """Yield every ring (outer and holes) of a GeoJSON geometry as [(lon, lat)]."""
    if geom is None:
        return
    t = geom.get("type")
    if t == "Polygon":
        yield from geom["coordinates"]
    elif t == "MultiPolygon":
        for poly in geom["coordinates"]:
            yield from poly
    elif t == "GeometryCollection":
        for g in geom.get("geometries", []):
            yield from _rings_from_geometry(g)


def read_n03_geojson(path):
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    yield from _features(data)


def read_n03_zip(path):
    """The per-prefecture N03 ZIP from the download site holds a .geojson."""
    with zipfile.ZipFile(path) as z:
        names = [n for n in z.namelist() if n.lower().endswith(".geojson")]
        if not names:
            sys.exit(f"{path}: no .geojson inside the ZIP")
        for n in names:
            with z.open(n) as f:
                data = json.load(io.TextIOWrapper(f, encoding="utf-8"))
            yield from _features(data)


def read_n03(path, encoding):
    low = path.lower()
    if low.endswith(".shp"):
        return read_n03_shapefile(path, encoding)
    if low.endswith(".zip"):
        return read_n03_zip(path)
    return read_n03_geojson(path)


def _features(data):
    for feat in data.get("features", []):
        props = feat.get("properties") or {}
        rings = list(_rings_from_geometry(feat.get("geometry")))
        yield props, rings


def read_n03_shapefile(path, encoding):
    try:
        import shapefile  # pyshp
    except ImportError:
        sys.exit("Shapefile input needs pyshp: pip install pyshp "
                 "(or convert N03 to GeoJSON first)")
    with shapefile.Reader(path, encoding=encoding) as r:
        names = [fld[0] for fld in r.fields[1:]]
        for sr in r.iterShapeRecords():
            props = dict(zip(names, sr.record))
            pts = sr.shape.points
            parts = list(sr.shape.parts) + [len(pts)]
            rings = [pts[parts[i]:parts[i + 1]] for i in range(len(parts) - 1)]
            yield props, rings


def _clean(v):
    if v is None:
        return ""
    v = str(v).strip()
    return "" if v.lower() in ("none", "null") else v


def n03_names(props):
    """Return (pref, parts, code). parts are the name pieces below the prefecture.

    N03_001 都道府県名, N03_002 北海道の振興局名 (not part of the address),
    N03_003 郡・政令指定都市名, N03_004 市区町村名, N03_005 政令指定都市の区名
    (present in newer editions), N03_007 全国地方公共団体コード.
    """
    pref = _clean(props.get("N03_001"))
    parts = []
    for key in ("N03_003", "N03_004", "N03_005"):
        v = _clean(props.get(key))
        if v and (not parts or parts[-1] != v):
            parts.append(v)
    code = _clean(props.get("N03_007"))
    return pref, parts, code


# ---------------------------------------------------------------- JCC / JCG

def load_jcc_table(path):
    """Map (pref, name) -> (number, kind)."""
    table = {}
    with open(path, encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            pref = (row.get("pref") or "").strip()
            name = (row.get("name") or "").strip()
            number = (row.get("number") or "").strip()
            if not (pref and name and number):
                continue
            kind_s = (row.get("kind") or "").strip().upper()
            if kind_s == "JCG" or (not kind_s and name.endswith("郡")):
                kind = F.KIND_JCG
            else:
                kind = F.KIND_JCC
            table[(pref, name)] = (number, kind)
    return table


def load_numbers(path):
    """data/muni_numbers.csv: code -> (number, kind). A JCG number has five digits."""
    with open(path, encoding="utf-8-sig", newline="") as f:
        return {row["code"]: (row["number"], F.KIND_JCG if len(row["number"]) == 5 else F.KIND_JCC)
                for row in csv.DictReader(f)}


def lookup_number(table, pref, parts):
    """Most specific match first: 札幌市中央区 -> 札幌市, 西多摩郡奥多摩町 -> 西多摩郡."""
    candidates = ["".join(parts[:k]) for k in range(len(parts), 0, -1)]
    candidates += list(reversed(parts))
    for name in candidates:
        hit = table.get((pref, name))
        if hit:
            return hit
    return "", F.KIND_NONE


# ---------------------------------------------------------------- geometry

def _perp_dist2(p, a, b):
    (py, px), (ay, ax), (by, bx) = p, a, b
    dx, dy = bx - ax, by - ay
    if dx == 0 and dy == 0:
        return (px - ax) ** 2 + (py - ay) ** 2
    t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)
    t = max(0.0, min(1.0, t))
    qx, qy = ax + t * dx, ay + t * dy
    return (px - qx) ** 2 + (py - qy) ** 2


def douglas_peucker(pts, tol):
    """Iterative Douglas-Peucker on an open polyline (keeps both ends)."""
    if len(pts) < 3 or tol <= 0:
        return list(pts)
    tol2 = tol * tol
    keep = [False] * len(pts)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        s, e = stack.pop()
        best, idx = -1.0, -1
        for i in range(s + 1, e):
            d = _perp_dist2(pts[i], pts[s], pts[e])
            if d > best:
                best, idx = d, i
        if idx >= 0 and best > tol2:
            keep[idx] = True
            stack.append((s, idx))
            stack.append((idx, e))
    return [p for p, k in zip(pts, keep) if k]


def simplify_ring(ring_lonlat, tol_micro):
    """Quantize to micro-degrees (lat, lon), drop duplicates and simplify.

    The ring is split at its first point and at the point farthest from it, so
    the result never collapses below a triangle. Returns [] for empty rings.
    """
    pts = []
    for c in ring_lonlat:
        p = (F.to_micro(c[1]), F.to_micro(c[0]))
        if not pts or pts[-1] != p:
            pts.append(p)
    if len(pts) > 1 and pts[0] == pts[-1]:
        pts.pop()
    if len(pts) < 3:
        return []
    a = pts[0]
    far = max(range(len(pts)), key=lambda i: (pts[i][0] - a[0]) ** 2 + (pts[i][1] - a[1]) ** 2)
    first = douglas_peucker(pts[:far + 1], tol_micro)
    second = douglas_peucker(pts[far:] + [pts[0]], tol_micro)
    out = first + second[1:-1]
    if len(out) < 3:
        # Keep a triangle so tiny islands still exist.
        mid = max(range(len(pts)), key=lambda i: _perp_dist2(pts[i], a, pts[far]))
        out = sorted({0, far, mid})
        out = [pts[i] for i in out]
        if len(set(out)) < 3:
            return []
    return out


# ---------------------------------------------------------------- muni.bin

def build_muni(features, find_number, tol_deg, cell_deg, pref_filter):
    """find_number(code, pref, parts) gives the JCC / JCG number and its kind."""
    munis = []        # dicts
    muni_index = {}   # key -> index
    rings = []        # (muni_idx, points)
    unmatched = set()

    for props, raw_rings in features:
        pref, parts, code = n03_names(props)
        if pref_filter and pref not in pref_filter:
            continue
        name = "".join(parts) if parts else "所属未定地"
        key = code or (pref + name)
        idx = muni_index.get(key)
        if idx is None:
            number, kind = find_number(code, pref, parts) if parts else ("", F.KIND_NONE)
            if parts and not number and name != "所属未定地":
                unmatched.add(pref + name)
            idx = len(munis)
            muni_index[key] = idx
            munis.append({
                "code": int(code) if code.isdigit() else 0,
                "pref": pref, "name": name, "number": number, "kind": kind,
            })
        for r in raw_rings:
            pts = simplify_ring(r, F.to_micro(tol_deg))
            if pts:
                rings.append((idx, pts))

    if not rings:
        sys.exit("No polygons were read from the N03 input.")
    blob, stats = pack_polygons(F.MUNI_MAGIC, munis, rings, cell_deg)
    stats = {"municipalities": len(munis), **stats, "no_number": len(unmatched)}
    return blob, stats, sorted(unmatched)


def pack_polygons(magic, munis, rings, cell_deg):
    """The file layout shared by muni.bin and parks.bin."""
    cell = F.to_micro(cell_deg)
    min_lat = min(p[0] for _, pts in rings for p in pts)
    min_lon = min(p[1] for _, pts in rings for p in pts)
    max_lat = max(p[0] for _, pts in rings for p in pts)
    max_lon = max(p[1] for _, pts in rings for p in pts)
    lat0 = (min_lat // cell) * cell
    lon0 = (min_lon // cell) * cell
    rows = (max_lat - lat0) // cell + 1
    cols = (max_lon - lon0) // cell + 1

    strings = F.StringTable()
    muni_bytes = bytearray()
    for m in munis:
        muni_bytes += F.MUNI_RECORD.pack(
            m["code"], strings.add(m["pref"]), strings.add(m["name"]),
            strings.add(m["number"]), m["kind"])

    ring_bytes = bytearray()
    coord_bytes = bytearray()
    cells = [[] for _ in range(rows * cols)]
    for ri, (mi, pts) in enumerate(rings):
        lats = [p[0] for p in pts]
        lons = [p[1] for p in pts]
        bb = (min(lats), min(lons), max(lats), max(lons))
        ring_bytes += F.RING_RECORD.pack(mi, *bb, len(coord_bytes), len(pts))
        coord_bytes += F.encode_ring(pts)
        r0, r1 = (bb[0] - lat0) // cell, (bb[2] - lat0) // cell
        c0, c1 = (bb[1] - lon0) // cell, (bb[3] - lon0) // cell
        for r in range(r0, r1 + 1):
            for c in range(c0, c1 + 1):
                cells[r * cols + c].append(ri)

    grid_bytes = bytearray()
    list_bytes = bytearray()
    n = 0
    for lst in cells:
        grid_bytes += struct.pack("<I", n)
        for ri in lst:
            list_bytes += struct.pack("<I", ri)
        n += len(lst)
    grid_bytes += struct.pack("<I", n)

    off_muni = F.MUNI_HEADER.size
    off_rings = off_muni + len(muni_bytes)
    off_grid = off_rings + len(ring_bytes)
    off_list = off_grid + len(grid_bytes)
    off_coords = off_list + len(list_bytes)
    off_strings = off_coords + len(coord_bytes)
    header = F.MUNI_HEADER.pack(
        magic, F.FORMAT_VERSION, 0, len(munis), len(rings),
        lat0, lon0, cell, rows, cols,
        off_muni, off_rings, off_grid, off_list, off_coords, off_strings)
    blob = header + muni_bytes + ring_bytes + grid_bytes + list_bytes + coord_bytes + strings.blob
    stats = {
        "rings": len(rings), "points": sum(len(p) for _, p in rings), "grid": f"{rows}x{cols}",
    }
    return bytes(blob), stats


# ---------------------------------------------------------------- parks.bin

def read_a10(path):
    """Yield (park code, category, rings) of the outer polygons in the A10 2010 edition.

    A10_003 自然公園区分, A10_005 自然公園名称コード, A10_006 要素区分 (1 = outer, 2 = zones).
    """
    if path.lower().endswith(".geojson"):
        with open(path, encoding="utf-8") as f:
            feats = list(_features(json.load(f)))
    else:
        try:
            import shapefile  # pyshp
        except ImportError:
            sys.exit("A10 input needs pyshp: pip install pyshp")
        feats = []
        with zipfile.ZipFile(path) as z:
            for n in z.namelist():
                if not n.lower().endswith(".shp"):
                    continue
                part = {e: io.BytesIO(z.read(n[:-4] + "." + e)) for e in ("shp", "shx", "dbf")}
                with shapefile.Reader(encoding="cp932", **part) as r:
                    if "A10_006" not in [f[0] for f in r.fields]:
                        sys.exit(f"{path}: not the 2010 edition of A10")
                    for sr in r.iterShapeRecords():
                        pts, parts = sr.shape.points, list(sr.shape.parts) + [len(sr.shape.points)]
                        feats.append((sr.record.as_dict(),
                                      [pts[a:b] for a, b in zip(parts, parts[1:])]))
    for props, rings in feats:
        if str(props.get("A10_006")) == "1":
            yield str(props["A10_005"]), int(props["A10_003"]), rings


def load_park_map(path):
    """data/parks.csv: code -> [(ref, name, changed, box or None)]."""
    out = {}
    with open(path, encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            box = tuple(float(v) for v in row["box"].split()) if row["box"] else None
            out.setdefault(row["code"], []).append((row["ref"], row["name"], row["changed"] == "1", box))
    return out


def build_parks(features, park_map, active_refs, tol_deg, cell_deg):
    """active_refs: only parks in this set are written (None: all)."""
    parks, index, rings = [], {}, []
    for code, category, raw_rings in features:
        for raw in raw_rings:
            pts = simplify_ring(raw, F.to_micro(tol_deg))
            if not pts:
                continue
            # A park split after 2010 takes the rings whose middle is in its box.
            lat = F.from_micro(min(p[0] for p in pts) + max(p[0] for p in pts)) / 2
            lon = F.from_micro(min(p[1] for p in pts) + max(p[1] for p in pts)) / 2
            for ref, name, changed, box in park_map.get(code, []):
                if active_refs is not None and ref not in active_refs:
                    continue
                if not _in_bbox(lat, lon, box):
                    continue
                if ref not in index:
                    index[ref] = len(parks)
                    parks.append({"code": F.PARK_CHANGED if changed else 0, "pref": "", "name": name,
                                  "number": ref, "kind": category})
                rings.append((index[ref], pts))
    if not rings:
        sys.exit("No park areas were read from the A10 input.")
    blob, stats = pack_polygons(F.PARK_MAGIC, parks, rings, cell_deg)
    return blob, {"parks": len(parks), **stats}


# ---------------------------------------------------------------- spots.bin

def _in_bbox(lat, lon, bbox):
    return bbox is None or (bbox[0] <= lat <= bbox[2] and bbox[1] <= lon <= bbox[3])


def _float(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def read_pota(path, bbox):
    with open(path, encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            row = {(k or "").strip().lower(): (v or "").strip() for k, v in row.items()}
            if row.get("active", "1") not in ("1", "true", "True"):
                continue
            lat, lon = _float(row.get("latitude")), _float(row.get("longitude"))
            ref = row.get("reference", "")
            if lat is None or lon is None or not ref or not _in_bbox(lat, lon, bbox):
                continue
            yield {"type": F.SPOT_POTA, "lat": lat, "lon": lon, "ref": ref,
                   "name": row.get("name", ""), "area": row.get("locationdesc", ""),
                   "alt": F.ALT_UNKNOWN, "points": 0}


def _parse_ddmmyyyy(s):
    try:
        return datetime.datetime.strptime(s.strip(), "%d/%m/%Y").date()
    except ValueError:
        return None


def read_sota(path, bbox, today):
    with open(path, encoding="utf-8-sig", newline="") as f:
        text = f.read()
    lines = text.splitlines()
    # The file starts with a title line such as "SOTA Summits List (Date=...)".
    start = next((i for i, l in enumerate(lines) if "SummitCode" in l), None)
    if start is None:
        sys.exit("SOTA list: header line with SummitCode not found")
    for row in csv.DictReader(io.StringIO("\n".join(lines[start:]))):
        lat, lon = _float(row.get("Latitude")), _float(row.get("Longitude"))
        ref = (row.get("SummitCode") or "").strip()
        if lat is None or lon is None or not ref or not _in_bbox(lat, lon, bbox):
            continue
        vf = _parse_ddmmyyyy(row.get("ValidFrom") or "")
        vt = _parse_ddmmyyyy(row.get("ValidTo") or "")
        if (vf and vf > today) or (vt and vt < today):
            continue
        alt = _float(row.get("AltM"))
        pts = _float(row.get("Points"))
        yield {"type": F.SPOT_SOTA, "lat": lat, "lon": lon, "ref": ref,
               "name": (row.get("SummitName") or "").strip(),
               "area": (row.get("RegionName") or "").strip(),
               "alt": int(alt) if alt is not None else F.ALT_UNKNOWN,
               "points": int(pts) if pts is not None else 0}


def build_spots(spots):
    spots = sorted(spots, key=lambda s: (F.to_micro(s["lat"]), F.to_micro(s["lon"])))
    strings = F.StringTable()
    rec = bytearray()
    for s in spots:
        alt = max(-32767, min(32767, s["alt"])) if s["alt"] != F.ALT_UNKNOWN else F.ALT_UNKNOWN
        rec += F.SPOT_RECORD.pack(
            F.to_micro(s["lat"]), F.to_micro(s["lon"]), s["type"],
            max(0, min(255, s["points"])), alt,
            strings.add(s["ref"]), strings.add(s["name"]), strings.add(s["area"]))
    off_rec = F.SPOT_HEADER.size
    off_str = off_rec + len(rec)
    header = F.SPOT_HEADER.pack(F.SPOT_MAGIC, F.FORMAT_VERSION, 0, len(spots), off_rec, off_str)
    counts = {
        "pota": sum(1 for s in spots if s["type"] == F.SPOT_POTA),
        "sota": sum(1 for s in spots if s["type"] == F.SPOT_SOTA),
    }
    return bytes(header + rec + strings.blob), counts


# ---------------------------------------------------------------- main

def parse_bbox(s):
    if s.lower() == "all":
        return None
    if s.lower() == "japan":
        return JAPAN_BBOX
    v = [float(x) for x in s.split(",")]
    if len(v) != 4:
        raise argparse.ArgumentTypeError("bbox must be min_lat,min_lon,max_lat,max_lon")
    return tuple(v)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n03", nargs="+",
                    help="N03 files: per-prefecture ZIPs as downloaded, .geojson or .shp (several allowed)")
    ap.add_argument("--n03-encoding", default="cp932", help="Shapefile attribute encoding (default cp932)")
    data_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data")
    ap.add_argument("--numbers", default=os.path.join(data_dir, "muni_numbers.csv"),
                    help="JCC / JCG number of each municipality code (default data/muni_numbers.csv)")
    ap.add_argument("--jcc", help="use this JCC / JCG CSV by name instead (pref,name,number[,kind])")
    ap.add_argument("--pota", help="POTA all_parks_ext.csv")
    ap.add_argument("--sota", help="SOTA summitslist.csv")
    ap.add_argument("--a10", nargs="+", help="A10 natural parks, 2010 edition: per-prefecture ZIPs or .geojson")
    ap.add_argument("--park-map", default=os.path.join(data_dir, "parks.csv"),
                    help="POTA reference of each A10 park (default data/parks.csv)")
    ap.add_argument("--out", required=True, help="output folder")
    ap.add_argument("--tolerance", type=float, default=0.0002,
                    help="polygon simplification in degrees (default 0.0002 = about 20 m)")
    ap.add_argument("--cell", type=float, default=0.1, help="grid cell size in degrees (default 0.1)")
    ap.add_argument("--pref", action="append", default=[],
                    help="only include this prefecture (repeatable), e.g. --pref 東京都")
    ap.add_argument("--spot-bbox", type=parse_bbox, default=JAPAN_BBOX,
                    help="spots filter: 'japan' (default), 'all' or min_lat,min_lon,max_lat,max_lon")
    ap.add_argument("--today", help="date used to drop retired SOTA summits (YYYY-MM-DD)")
    args = ap.parse_args(argv)

    if not (args.n03 or args.pota or args.sota or args.a10):
        ap.error("give at least one of --n03, --pota, --sota, --a10")
    os.makedirs(args.out, exist_ok=True)

    if args.n03:
        if args.jcc:
            table = load_jcc_table(args.jcc)

            def find_number(code, pref, parts):
                return lookup_number(table, pref, parts)
        else:
            numbers = load_numbers(args.numbers)

            def find_number(code, pref, parts):
                return numbers.get(code, ("", F.KIND_NONE))
        feats = (ft for path in args.n03 for ft in read_n03(path, args.n03_encoding))
        blob, stats, unmatched = build_muni(feats, find_number, args.tolerance, args.cell, set(args.pref))
        with open(os.path.join(args.out, "muni.bin"), "wb") as f:
            f.write(blob)
        print(f"muni.bin: {len(blob):,} bytes {stats}")
        if unmatched:
            path = os.path.join(args.out, "unmatched_jcc.txt")
            with open(path, "w", encoding="utf-8") as f:
                f.write("\n".join(unmatched) + "\n")
            print(f"  {len(unmatched)} municipalities without a JCC / JCG number, listed in {path}")

    if args.pota or args.sota:
        today = (datetime.date.fromisoformat(args.today) if args.today else datetime.date.today())
        spots = []
        if args.pota:
            spots += read_pota(args.pota, args.spot_bbox)
        if args.sota:
            spots += read_sota(args.sota, args.spot_bbox, today)
        blob, counts = build_spots(spots)
        with open(os.path.join(args.out, "spots.bin"), "wb") as f:
            f.write(blob)
        print(f"spots.bin: {len(blob):,} bytes {counts}")

    if args.a10:
        active = {s["ref"] for s in read_pota(args.pota, None)} if args.pota else None
        feats = (ft for path in args.a10 for ft in read_a10(path))
        blob, stats = build_parks(feats, load_park_map(args.park_map), active, args.tolerance, args.cell)
        with open(os.path.join(args.out, "parks.bin"), "wb") as f:
            f.write(blob)
        print(f"parks.bin: {len(blob):,} bytes {stats}")


if __name__ == "__main__":
    main()
