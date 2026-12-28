"""Makes the ZIP of the Cardputer version from a build and the data files.

    pio run -d apps/cardputer
    python3 tools/release/pack_cardputer.py --data out/ --out dist/

Only the files listed here go in. A spots.bin with the parks of POTA is refused,
as in pack_windows.py: that list may not be passed on.
"""
import argparse
import re
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pack_windows import DATA, README, ROOT, has_parks  # noqa: E402

APP = ROOT / "apps/cardputer"
BUILT = APP / ".pio/build/cardputer/firmware.factory.bin"


def version() -> str:
    return re.search(r"APP_VERSION='\"([\d.]+)\"'", (APP / "platformio.ini").read_text(encoding="utf-8"))[1]


def pack(firmware: Path, data: Path, out: Path) -> Path:
    v = version()
    program = firmware.read_bytes()
    if v.encode() + b"\0" not in program:
        raise SystemExit(f"{firmware} is not version {v}: build it again")
    if program[0] != 0xE9 or program[0x10000] != 0xE9:
        raise SystemExit(f"{firmware} is not a whole image with the boot loader: use firmware.factory.bin")
    if has_parks((data / "spots.bin").read_bytes()):
        raise SystemExit("spots.bin has the list of POTA: make it without --pota")
    readme = (APP / README).read_text(encoding="utf-8").replace("@VERSION@", v)
    files = {
        f"imadoko-cardputer-v{v}.bin": program,
        README: readme.replace("\n", "\r\n").encode("utf-8-sig"),
        "LICENSE": (ROOT / "LICENSE").read_bytes(),
        "THIRD_PARTY_NOTICES.md": (ROOT / "THIRD_PARTY_NOTICES.md").read_bytes(),
    }
    for f in sorted((APP / "licenses").glob("*.txt")):
        files[f"licenses/{f.name}"] = f.read_bytes()
    for name in DATA:
        files[f"SDカード/imadoko/{name}"] = (data / name).read_bytes()
    for name in ("ishizuchi.nmea", "l1s_drill.nmea"):
        files[f"SDカード/imadoko/{name}"] = (ROOT / "samples" / name).read_bytes()
    out.mkdir(parents=True, exist_ok=True)
    target = out / f"imadoko-cardputer-v{v}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, content in files.items():
            z.writestr(f"imadoko-cardputer/{name}", content)
    return target


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--firmware", type=Path, default=BUILT)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--out", type=Path, default=Path("dist"))
    a = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    print(pack(a.firmware, a.data, a.out))
