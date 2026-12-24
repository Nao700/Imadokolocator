"""Shared definitions for the imadoko-locator offline data files.

See docs/data-format.md for the full description. All integers are
little-endian. Coordinates are stored in micro-degrees (1e-6 degree).
"""

import math
import struct

MUNI_MAGIC = b"IMDKMUNI"
SPOT_MAGIC = b"IMDKSPOT"
PARK_MAGIC = b"IMDKPARK"  # same layout as muni.bin
FORMAT_VERSION = 1

# magic, version, reserved, muni_count, ring_count,
# grid_lat0, grid_lon0, cell_size, grid_rows, grid_cols,
# off_muni, off_rings, off_grid, off_gridlist, off_coords, off_strings
MUNI_HEADER = struct.Struct("<8sHHIIiiIIIIIIIII")
# code, pref_off, name_off, number_off, kind, pad[3]
MUNI_RECORD = struct.Struct("<IIIIB3x")
# muni_index, min_lat, min_lon, max_lat, max_lon, coord_off, point_count
RING_RECORD = struct.Struct("<IiiiiII")

# magic, version, reserved, count, off_records, off_strings
SPOT_HEADER = struct.Struct("<8sHHIII")
# lat, lon, type, points, alt_m, ref_off, name_off, area_off
SPOT_RECORD = struct.Struct("<iiBBhIII")

KIND_NONE = 0
KIND_JCC = 1
KIND_JCG = 2
KIND_NAMES = {KIND_NONE: "", KIND_JCC: "JCC", KIND_JCG: "JCG"}

PARK_CHANGED = 1  # the area has changed since the data was made

SPOT_POTA = 1
SPOT_SOTA = 2
SPOT_TYPE_NAMES = {SPOT_POTA: "POTA", SPOT_SOTA: "SOTA"}

ALT_UNKNOWN = -32768

EARTH_RADIUS_M = 6371008.8


def to_micro(deg):
    return int(round(deg * 1_000_000))


def from_micro(v):
    return v / 1_000_000


def zigzag(n):
    return (n << 1) ^ (n >> 63)


def unzigzag(n):
    return (n >> 1) ^ -(n & 1)


def write_varint(out, n):
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return


def read_varint(buf, pos):
    result = 0
    shift = 0
    while True:
        b = buf[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        if not b & 0x80:
            return result, pos
        shift += 7


def encode_ring(points):
    """points: list of (lat_micro, lon_micro). Returns delta/varint bytes."""
    out = bytearray()
    plat = plon = 0
    for lat, lon in points:
        write_varint(out, zigzag(lat - plat))
        write_varint(out, zigzag(lon - plon))
        plat, plon = lat, lon
    return bytes(out)


def decode_ring(buf, pos, count):
    pts = []
    lat = lon = 0
    for _ in range(count):
        d, pos = read_varint(buf, pos)
        lat += unzigzag(d)
        d, pos = read_varint(buf, pos)
        lon += unzigzag(d)
        pts.append((lat, lon))
    return pts


class StringTable:
    """Null-terminated UTF-8 strings. Offset 0 is always the empty string."""

    def __init__(self):
        self.blob = bytearray(b"\0")
        self.index = {"": 0}

    def add(self, s):
        s = s or ""
        off = self.index.get(s)
        if off is None:
            off = len(self.blob)
            self.blob += s.encode("utf-8") + b"\0"
            self.index[s] = off
        return off


def read_cstr(buf, base, off):
    start = base + off
    end = buf.index(b"\0", start)
    return buf[start:end].decode("utf-8")


def distance_m(lat1, lon1, lat2, lon2):
    """Great-circle distance in metres (haversine)."""
    p1 = math.radians(lat1)
    p2 = math.radians(lat2)
    dp = p2 - p1
    dl = math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * EARTH_RADIUS_M * math.asin(min(1.0, math.sqrt(a)))


def bearing_deg(lat1, lon1, lat2, lon2):
    """Initial great-circle bearing from point 1 to point 2, 0-360 (north = 0)."""
    p1 = math.radians(lat1)
    p2 = math.radians(lat2)
    dl = math.radians(lon2 - lon1)
    x = math.sin(dl) * math.cos(p2)
    y = math.cos(p1) * math.sin(p2) - math.sin(p1) * math.cos(p2) * math.cos(dl)
    return (math.degrees(math.atan2(x, y)) + 360.0) % 360.0


COMPASS_16 = ["N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
              "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"]


def compass_point(deg):
    return COMPASS_16[int((deg + 11.25) // 22.5) % 16]
