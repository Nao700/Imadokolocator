"""Makes the ZIP of the Windows version from a build and the data files.

    python3 tools/release/pack_windows.py --exe build-win/apps/windows/imadoko.exe \
        --data out/ --out dist/

Only the files listed here go in, so nothing else (keys, settings, raw data) can.
POTA has not said that its list may be passed on, so a spots.bin with parks is
refused: the app downloads that list itself. --private allows it, for own use, and
says so in the text for the user and in the file name.
"""
import argparse
import re
import struct
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = ("muni.bin", "spots.bin", "parks.bin")
README = "はじめにお読みください.txt"
MINGW = Path("/usr/share/doc/mingw-w64-common/copyright")
PRIVATE = """
【配布しないでください】
data フォルダーには、再配布の許可を確認できていない POTA の公園リストが含まれます。
この ZIP をほかの人に渡さないでください。
"""


def version() -> str:
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    return re.search(r"project\(\w+ VERSION (\d+\.\d+\.\d+)", text)[1]


def has_parks(spots: bytes) -> bool:
    count, records = struct.unpack_from("<II", spots, 12)
    return any(spots[records + 24 * i + 8] == 1 for i in range(count))


def pack(exe: Path, data: Path, out: Path, private: bool) -> Path:
    v = version()
    program = exe.read_bytes()
    if v.encode("utf-16-le") not in program:
        raise SystemExit(f"{exe} is not version {v}: build it again")
    readme = (ROOT / "apps/windows" / README).read_text(encoding="utf-8").replace("@VERSION@", v)
    if private:
        readme += PRIVATE
    if not private and has_parks((data / "spots.bin").read_bytes()):
        raise SystemExit("spots.bin has the list of POTA: make it without --pota")
    files = {
        "imadoko.exe": program,
        README: readme.replace("\n", "\r\n").encode("utf-8-sig"),
        "THIRD_PARTY_NOTICES.md": (ROOT / "THIRD_PARTY_NOTICES.md").read_bytes(),
        "ishizuchi.nmea": (ROOT / "samples/ishizuchi.nmea").read_bytes(),
        "l1s_drill.nmea": (ROOT / "samples/l1s_drill.nmea").read_bytes(),
    }
    if (ROOT / "LICENSE").exists():
        files["LICENSE"] = (ROOT / "LICENSE").read_bytes()
    if b"Mingw-w64" in program:  # its runtime is inside the program
        files["licenses/mingw-w64.txt"] = MINGW.read_bytes()
    for name in DATA:
        files[f"data/{name}"] = (data / name).read_bytes()
    out.mkdir(parents=True, exist_ok=True)
    target = out / f"imadoko-windows-v{v}{'-private' if private else ''}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, content in files.items():
            z.writestr(f"imadoko-locator/{name}", content)
    return target


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--exe", type=Path, required=True)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--out", type=Path, default=Path("dist"))
    p.add_argument("--private", action="store_true", help="not for others: the data may have the list of POTA")
    a = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    print(pack(a.exe, a.data, a.out, a.private))
