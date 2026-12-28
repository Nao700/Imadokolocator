"""Plays a made-up recording through the screens of the Cardputer version.

    python3 tests/cardputer/check_ui.py build/ui_shots out

`out` is made from tests/fixtures. The screens are saved in shots/ as PNG.
"""
import struct
import subprocess
import sys
import zlib
from pathlib import Path

EXPECTED = "テスト県みなと市 9901, 1 parks, 0 summits, 3 around, "
PAGES = {"no-card", "waiting", "place", "around", "around-end", "around-detail", "alerts", "alert-detail", "receiver", "receiver-old", "alerts-old",
         "help", "help-end", "place-light", "place-last"}


def sentence(body):
    total = 0
    for c in body.encode():
        total ^= c
    return f"${body}*{total:02X}\r\n"


def recording():
    for second in range(20):
        lat, lon = 35.049 + second * 0.0001, 139.02
        at = f"{int(lat):02d}{lat % 1 * 60:07.4f},N,{int(lon):03d}{lon % 1 * 60:07.4f},E"
        yield sentence(f"GNGGA,0200{second:02d}.00,{at},1,09,0.9,12.0,M,38.5,M,,")
        yield sentence(f"GNRMC,0200{second:02d}.00,A,{at},,,251226,,,A")


def png(path, target):
    magic, size, _, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    assert magic == b"P6" and (width, height) == (240, 135) and len(pixels) == width * height * 3
    rows = b"".join(b"\0" + pixels[y * width * 3 : (y + 1) * width * 3] for y in range(height))
    chunk = lambda kind, d: struct.pack(">I", len(d)) + kind + d + struct.pack(">I", zlib.crc32(kind + d))  # noqa: E731
    target.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                       + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    return pixels


def main(program, data):
    shots = Path("shots")
    shots.mkdir(exist_ok=True)
    nmea = shots / "recording.nmea"
    nmea.write_text("".join(recording()), encoding="ascii", newline="")
    out = subprocess.run([program, data, nmea, shots], check=True, stdout=subprocess.PIPE, encoding="utf-8").stdout
    print(out, end="")
    assert out.startswith(EXPECTED), f"expected {EXPECTED}"
    pages = {p.stem: png(p, p.with_suffix(".png")) for p in shots.glob("*.ppm")}
    assert set(pages) >= PAGES, f"missing: {PAGES - set(pages)}"
    for name, pixels in pages.items():
        assert len(set(zip(*[iter(pixels)] * 3))) >= 3, f"{name} is empty"
    assert len({pages[n] for n in ("waiting", "place", "around", "alerts", "receiver", "receiver-old", "alerts-old", "help")}) == 8
    # The number of the park is green while the position is current.
    count = lambda name: sum(1 for p in zip(*[iter(pages[name])] * 3) if p[1] > 180 and p[0] < 120 and p[2] < 160)  # noqa: E731
    assert count("place") > 300, "the park is not shown"
    for p in shots.glob("*.ppm"):
        p.unlink()
    print("all screens are fine")


if __name__ == "__main__":
    main(*sys.argv[1:])
