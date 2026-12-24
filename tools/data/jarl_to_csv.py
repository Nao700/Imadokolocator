#!/usr/bin/env python3
"""Turn JARL's JCC / JCG / ward text lists into data/jcc_jcg.csv.

The lists are published on the JARL JCC・JCG page
(https://www.jarl.org/Japanese/A_Shiryo/A-2_jcc-jcg/jcc.htm) as Shift_JIS
text files: jcc-list.txt, jcg-list.txt and ku-list.txt.

  python3 tools/data/jarl_to_csv.py --jcc raw/jarl/jcc-list.txt \
      --jcg raw/jarl/jcg-list.txt --ku raw/jarl/ku-list.txt --out data/jcc_jcg.csv

Entries marked with * (no longer existing) are left out.
"""

import argparse
import csv
import re
import sys

# JARL's own prefecture order: the first two digits of every number.
JARL_PREF = {
    "01": "北海道", "02": "青森県", "03": "岩手県", "04": "秋田県", "05": "山形県",
    "06": "宮城県", "07": "福島県", "08": "新潟県", "09": "長野県", "10": "東京都",
    "11": "神奈川県", "12": "千葉県", "13": "埼玉県", "14": "茨城県", "15": "栃木県",
    "16": "群馬県", "17": "山梨県", "18": "静岡県", "19": "岐阜県", "20": "愛知県",
    "21": "三重県", "22": "京都府", "23": "滋賀県", "24": "奈良県", "25": "大阪府",
    "26": "和歌山県", "27": "兵庫県", "28": "富山県", "29": "福井県", "30": "石川県",
    "31": "岡山県", "32": "島根県", "33": "山口県", "34": "鳥取県", "35": "広島県",
    "36": "香川県", "37": "徳島県", "38": "愛媛県", "39": "高知県", "40": "福岡県",
    "41": "佐賀県", "42": "長崎県", "43": "熊本県", "44": "大分県", "45": "宮崎県",
    "46": "鹿児島県", "47": "沖縄県",
}

ENTRY = re.compile(r"^(\*)?\s*(\d{4,6})\s+(.*)$")


def read_lines(path):
    with open(path, "rb") as f:
        raw = f.read()
    for enc in ("utf-8", "cp932"):
        try:
            text = raw.decode(enc)
            break
        except UnicodeDecodeError:
            continue
    else:
        sys.exit(f"{path}: neither UTF-8 nor Shift_JIS")
    return text.replace("\u3000", " ").splitlines()


def kanji_of(rest):
    """The kanji name is the last token with non-ASCII text, before any date."""
    toks = [t for t in rest.split() if '"' not in t]
    names = [t for t in toks if any(ord(ch) > 127 for ch in t)]
    return names[-1] if names else ""


def strip_note(name):
    # 虻田(後志) -> 虻田. Both ASCII and full-width brackets appear.
    return re.sub(r"[(（].*?[)）]", "", name)


def parse_jcc(path):
    rows = []
    for line in read_lines(path):
        m = ENTRY.match(line)
        if not m or m.group(1):
            continue
        number, kanji = m.group(2), strip_note(kanji_of(m.group(3)))
        if not kanji:
            continue
        pref = JARL_PREF.get(number[:2])
        # Tokyo's 23 special wards are counted as cities with 6-digit numbers.
        suffix = "区" if len(number) == 6 else "市"
        rows.append((pref, kanji + suffix, number, "JCC"))
    return rows


def parse_jcg(path):
    """JCG rows. Where JARL lists the towns of a gun (Hokkaido guns that share a
    name, Tokyo's 支庁), a row per town is written as well."""
    entries = []  # [pref, gun_name, number, [towns]]
    current = None
    for line in read_lines(path):
        m = ENTRY.match(line)
        if m:
            current = None
            if m.group(1):
                continue  # extinct, and so are the towns listed under it
            number, kanji = m.group(2), kanji_of(m.group(3))
            if not kanji or "欠番" in kanji:
                continue
            current = [JARL_PREF.get(number[:2]), strip_note(kanji), number, []]
            entries.append(current)
        elif current is not None and line.startswith(" ") and line.strip():
            town = kanji_of(line)
            if town and town[-1] in "町村":
                current[3].append(town)
    rows = []
    seen = {}
    for pref, gun, number, towns in entries:
        seen[(pref, gun)] = seen.get((pref, gun), 0) + 1
    for pref, gun, number, towns in entries:
        if gun.endswith("支庁"):
            # Tokyo islands: N03 has no gun for these towns.
            rows += [(pref, t, number, "JCG") for t in towns]
            continue
        if seen[(pref, gun)] == 1:
            rows.append((pref, gun + "郡", number, "JCG"))
        rows += [(pref, f"{gun}郡{t}", number, "JCG") for t in towns]
    return rows


def parse_ku(path):
    rows = []
    city = None
    header = re.compile(r"^\s*(\S+市)\s*[(（](\d{4})[)）]")
    for line in read_lines(path):
        h = header.match(line)
        if h:
            city = h.group(1)
            continue
        m = ENTRY.match(line)
        if not m or m.group(1) or not city:
            continue
        number, kanji = m.group(2), kanji_of(m.group(3))
        if len(number) != 6 or not kanji:
            continue
        rows.append((JARL_PREF.get(number[:2]), f"{city}{kanji}区", number, "JCC"))
    return rows


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jcc", required=True, help="jcc-list.txt")
    ap.add_argument("--jcg", required=True, help="jcg-list.txt")
    ap.add_argument("--ku", help="ku-list.txt (wards of designated cities)")
    ap.add_argument("--out", required=True, help="CSV to write")
    args = ap.parse_args(argv)

    rows = parse_jcc(args.jcc) + parse_jcg(args.jcg) + (parse_ku(args.ku) if args.ku else [])
    rows = [r for r in rows if r[0]]
    with open(args.out, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["pref", "name", "number", "kind"])
        w.writerows(rows)
    kinds = {}
    for r in rows:
        kinds[r[3]] = kinds.get(r[3], 0) + 1
    print(f"{args.out}: {len(rows)} rows {kinds}")


if __name__ == "__main__":
    main()
