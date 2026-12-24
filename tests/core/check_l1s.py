"""Checks the C++ L1S decoder against tests/fixtures/l1s_reference.txt.

  python3 tests/core/check_l1s.py path/to/imdk_l1s

The file is written by l1s_reference.py --write.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import l1s_reference  # noqa: E402

FIXTURE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fixtures", "l1s_reference.txt")


def main():
    with open(FIXTURE, encoding="utf-8") as f:
        records = [r.split("\n", 1) for r in f.read().split("\n\x1e\n")[:-1]]
    want = [None if text == "-" else text for _, text in records]
    got = l1s_reference.run(sys.argv[1], [line for line, _ in records])
    bad = [i for i, (w, g) in enumerate(zip(want, got)) if w != g]
    for i in bad[:5]:
        print(f"{records[i][0]}\n--- expected\n{want[i]}\n--- c++\n{got[i]}\n")
    if bad or len(got) != len(want):
        sys.exit(f"{len(bad)} of {len(want)} messages differ ({len(got)} answers)")
    print(f"{len(want)} messages agree")


if __name__ == "__main__":
    main()
