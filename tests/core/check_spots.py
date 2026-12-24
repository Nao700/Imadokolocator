"""Compares the lists converted by the core with those of tools/data/build_data.py.

  python3 tests/core/check_spots.py path/to/imdk_spots [--pota all_parks_ext.csv] [--sota summitslist.csv]
"""

import argparse
import datetime
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FIX = os.path.join(HERE, "..", "fixtures")
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "data"))

import build_data  # noqa: E402
import lookup  # noqa: E402

DAY = datetime.date(2026, 12, 21)
# Quotes, commas and line breaks inside the texts, and lines to be left out.
ODD_POTA = '''"reference","name","active","entityId","locationDesc","latitude","longitude","grid"\r
"JP-9001","Park ""A"", north","1","339","JP-13","35.1","139.1","PM95"\r
"JP-9002","Two\nlines","1","339","JP-13","35.1","139.05","PM95"\r
"JP-9003","closed","0","339","JP-13","35.1","139.1","PM95"\r
"JP-9004","no place","1","339","JP-13","","","PM95"\r
"US-0001","far away","1","291","US-ME","44.31","-68.2034","FN54vh"\r
"JP-9005","日本語 ","1","339","JP-13","35.0000005","139.1","PM95"'''


def read(path):
    with open(path, "rb") as f:
        return f.read()


def spots(blob):
    data = lookup.SpotData(blob)
    return [data.spot(i) for i in range(data.count)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--pota", default=os.path.join(FIX, "pota_sample.csv"))
    ap.add_argument("--sota", default=os.path.join(FIX, "sota_sample.csv"))
    args = ap.parse_args()

    def run(*a):
        return subprocess.run([args.exe, *a], stderr=subprocess.DEVNULL).returncode

    with tempfile.TemporaryDirectory() as tmp:
        def path(name):
            return os.path.join(tmp, name)

        with open(path("odd.csv"), "w", encoding="utf-8", newline="") as f:
            f.write(ODD_POTA)
        lists = {
            "odd": ("pota", path("odd.csv"), build_data.read_pota(path("odd.csv"), build_data.JAPAN_BBOX)),
            "pota": ("pota", args.pota, build_data.read_pota(args.pota, build_data.JAPAN_BBOX)),
            "sota": ("sota", args.sota, build_data.read_sota(args.sota, build_data.JAPAN_BBOX, DAY)),
        }
        python = {}
        for name, (kind, csv, rows) in lists.items():
            assert run(kind, csv, path(name), DAY.strftime("%Y%m%d")) == 0, name
            python[name] = build_data.build_spots(rows)[0]
            assert read(path(name)) == python[name], f"{name}: not the same as from Python"
        assert len(spots(python["odd"])) == 3

        # Not a list, such as the page of a hotel's network, or one that was cut off early.
        with open(path("bad.csv"), "w") as f:
            f.write("<html>\n<p>Please log in</p>\n</html>\n")
        assert run("pota", path("bad.csv"), path("x"), "20261221") == 1
        assert run("sota", args.pota, path("x"), "20261221") == 1

        def key(s):
            return (s["lat"], s["lon"], s["ref"])

        def merged(base, pota, sota):
            assert run("merge", *(path(p) if p else "-" for p in (base, pota, sota)), path("all")) == 0
            got = spots(read(path("all")))
            assert [key(s)[:2] for s in got] == sorted(key(s)[:2] for s in got)
            return sorted(got, key=key)

        def want(*names):
            return sorted((s for n in names for s in spots(python[n])), key=key)

        assert merged("sota", "pota", None) == want("sota", "pota")
        assert merged(None, "pota", "sota") == want("sota", "pota")
        assert merged("sota", None, None) == want("sota")
        assert merged("sota", "bad.csv", None) == want("sota")
        merged("sota", "odd", None)
        os.replace(path("all"), path("base"))
        assert merged("base", "pota", None) == want("sota", "pota"), "the downloaded list replaces the other"
        print("the lists agree:", {n: len(spots(b)) for n, b in python.items()})


if __name__ == "__main__":
    main()
