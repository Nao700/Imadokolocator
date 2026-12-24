"""Compares the C++ L1S decoder with azarashi, on random but well-formed messages.

  python3 tests/core/l1s_reference.py AZARASHI_DIR path/to/imdk_l1s [--count N] [--write FILE]

AZARASHI_DIR: see tools/data/build_l1s_tables.py. --write stores the messages
and the expected texts for tests/core/check_l1s.py, which needs no azarashi.
"""

import argparse
import datetime
import importlib
import os
import random
import subprocess
import sys
import warnings

NOW = datetime.datetime(2026, 12, 22, 12, 0, tzinfo=datetime.timezone.utc)
SOURCE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "core", "src", "l1s.cpp")


class Message:
    def __init__(self, kind):
        self.v = 0
        self.set(0, 8, random.choice((0x53, 0x9A, 0xC6)))
        self.set(8, 6, kind)

    def set(self, at, bits, value):
        assert 0 <= value < 1 << bits
        mask = (1 << bits) - 1 << 250 - at - bits
        self.v = self.v & ~mask | value << 250 - at - bits

    def nmea(self):
        crc = 0
        for i in range(226):
            crc = crc << 1 ^ (0x864CFB if (crc >> 23 ^ self.v >> 249 - i) & 1 else 0)
            crc &= 0xFFFFFF
        self.set(226, 24, crc)
        body = f"QZQSM,{random.choice((55, 56, 57, 61))},{self.v << 2:063X}"
        total = 0
        for c in body:
            total ^= ord(c)
        return f"${body}*{total:02X}"


def table(name, attribute=None):
    return getattr(importlib.import_module("azarashi.definitions.qzss.dcr." + name), attribute or name)


def code(t, bits):
    """Usually a code that has a name, sometimes any other."""
    if random.random() < 0.85:
        return random.choice([k for k in t if k < 1 << bits])
    return random.randrange(1 << bits)


def day_time(m, at, day):
    m.set(at, 5, min(31, max(1, day + random.randrange(-1, 2))) if random.random() < 0.7 else random.randrange(32))
    m.set(at + 5, 5, random.randrange(24) if random.random() < 0.9 else random.randrange(32))
    m.set(at + 10, 6, random.randrange(60) if random.random() < 0.9 else random.randrange(64))


def place(m, at):
    for bits, limit in ((1, 2), (7, 90), (6, 60), (6, 60), (1, 2), (8, 180), (6, 60), (6, 60)):
        m.set(at, bits, random.randrange(limit if random.random() < 0.97 else 1 << bits))
        at += bits


def head(category):
    m = Message(43)
    m.set(14, 3, random.choice((1, 2, 3, 7)) if random.random() < 0.95 else random.randrange(8))
    m.set(17, 4, category)
    m.set(21, 4, random.randrange(1, 13))
    day = random.randrange(1, 32)
    m.set(25, 5, day)
    m.set(30, 5, random.randrange(24))
    m.set(35, 6, random.randrange(60))
    m.set(41, 2, random.choice((0, 0, 0, 1, 2, 3)))
    m.set(214, 6, 1)
    return m, day


def notices(m):
    t = table("notification_on_disaster_prevention")
    for i in range(random.randrange(4)):
        m.set(53 + 9 * i, 9, code(t, 9))


def jma(category):
    m, day = head(category)
    lg = table("local_government")
    if category == 1:
        m.set(47, 3, random.randrange(8))
        m.set(50, 3, random.randrange(8))
        notices(m)
        day_time(m, 80, day)
        m.set(96, 9, random.choice((10, 501, 511, random.randrange(512))))
        m.set(105, 7, random.choice((10, 101, 127, random.randrange(128))))
        m.set(112, 10, code(table("epicenter_and_hypocenter"), 10))
        m.set(122, 4, random.randrange(16))
        m.set(126, 4, random.randrange(16))
        for _ in range(random.randrange(9)):
            m.set(130 + random.randrange(80), 1, 1)
    elif category == 2:
        notices(m)
        day_time(m, 80, day)
        m.set(96, 9, random.randrange(512))
        m.set(105, 7, random.choice((101, 126, 127, random.randrange(128))))
        m.set(112, 10, code(table("epicenter_and_hypocenter"), 10))
        place(m, 122)
    elif category == 3:
        day_time(m, 53, day)
        for i in range(random.randrange(17)):
            m.set(69 + 9 * i, 3, random.randrange(8))
            m.set(72 + 9 * i, 6, code(table("prefecture"), 6))
    elif category == 5:
        notices(m)
        m.set(80, 4, random.randrange(16))
        for i in range(random.randrange(6)):
            at = 84 + 26 * i
            m.set(at, 12, random.choice((0xFFF, 0x7FF, 30 << 6 | 62, random.randrange(4096),
                                         random.randrange(24) << 6 | random.randrange(60))))
            m.set(at + 12, 4, random.randrange(16))
            m.set(at + 16, 10, code(table("tsunami_forecast_region"), 10))
    elif category == 6:
        m.set(53, 3, random.randrange(8))
        for i in range(random.randrange(6)):
            at = 56 + 28 * i
            m.set(at, 12, random.choice((0xFFF, random.randrange(4096), random.randrange(24) << 6 | random.randrange(60))))
            m.set(at + 12, 9, code(table("northwest_pacific_tsunami_height", "northwest_pacific_tsunami_height_en"), 9))
            m.set(at + 21, 7, code(table("coastal_region", "coastal_region_en"), 7))
    elif category == 8:
        m.set(50, 3, random.randrange(8))
        day_time(m, 53, day)
        m.set(69, 7, code(table("volcanic_warning_code"), 7))
        m.set(76, 12, code(table("volcano_name"), 12))
        for i in range(random.randrange(6)):
            m.set(88 + 23 * i, 23, code(lg, 23))
    elif category == 9:
        day_time(m, 53, day)
        m.set(69, 2, random.randrange(4))
        m.set(71, 12, code(table("volcano_name"), 12))
        for i in range(random.randrange(5)):
            m.set(83 + 29 * i, 3, random.randrange(8))
            m.set(86 + 29 * i, 3, random.randrange(8))
            m.set(89 + 29 * i, 23, code(lg, 23))
    elif category == 10:
        m.set(53, 3, random.randrange(8))
        for i in range(random.randrange(7)):
            m.set(56 + 24 * i, 5, code(table("weather_related_disaster_sub_category"), 5))
            m.set(61 + 24 * i, 19, code(table("weather_forecast_region"), 19))
    elif category == 11:
        for i in range(random.randrange(4)):
            m.set(53 + 44 * i, 4, random.randrange(16))
            m.set(57 + 44 * i, 40, code(table("flood_forecast_region"), 40))
    elif category == 12:
        day_time(m, 53, day)
        m.set(69, 3, random.randrange(8))
        m.set(80, 7, random.randrange(128))
        m.set(87, 7, random.randrange(128))
        m.set(94, 4, random.randrange(16))
        m.set(98, 4, random.randrange(16))
        place(m, 102)
        m.set(143, 11, random.choice((random.randrange(900, 1020), random.randrange(2048))))
        m.set(154, 7, random.randrange(128))
        m.set(161, 7, random.randrange(128))
    elif category == 14:
        for i in range(random.randrange(9)):
            m.set(53 + 19 * i, 5, code(table("marine_warning_code"), 5))
            m.set(58 + 19 * i, 14, code(table("marine_forecast_region"), 14))
    return [m]


def nankai():
    """One announcement in several pages, out of order and partly repeated."""
    first, _ = head(4)
    first.set(53, 4, random.randrange(16))
    text = ("南海トラフ地震の想定震源域では、大規模地震の発生の可能性が平常時に比べて相対的に高まっています。"
            [: random.randrange(5, 50)]).encode()
    pages = [text[i:i + 18].ljust(18, b"\0") for i in range(0, len(text), 18)]
    out = []
    for i, page in enumerate(pages):
        m = Message(43)
        m.v = first.v
        for k, c in enumerate(page):
            m.set(57 + 8 * k, 8, c)
        m.set(201, 6, i + 1)
        m.set(207, 6, len(pages))
        out.append(m)
    out += random.sample(out, random.randrange(len(out)))
    random.shuffle(out)
    return out


def dcx():
    ex1 = importlib.import_module("azarashi.definitions.qzss.dcx.ex1_target_area_code").ex1_target_area_code_ja
    a11 = importlib.import_module("azarashi.definitions.camf.a11_japanese_library").a11_japanese_library_ja
    m = Message(44)
    provider = random.choice((1, 1, 2, 3, 4))
    m.set(15, 9, random.randrange(512))
    m.set(24, 2, random.randrange(4))
    m.set(26, 9, 111)
    m.set(35, 5, provider)
    m.set(40, 7, random.randrange(1, 114))
    m.set(47, 2, random.randrange(4))
    m.set(49, 1, random.randrange(2))
    m.set(50, 14, random.choice((0, random.randrange(1, 10081), random.randrange(1 << 14))))
    m.set(64, 2, random.randrange(4))
    m.set(66, 1, 1)
    m.set(70, 10, code(a11, 10))
    if provider != 1 or random.random() < 0.5:
        if random.random() < 0.7 or provider == 1:
            for at, bits in ((80, 16), (96, 17), (113, 5), (118, 5), (123, 6)):
                m.set(at, bits, random.randrange(1 << bits))
    m.set(129, 2, 0)
    if provider in (2, 3):
        if random.random() < 0.5:
            m.set(146, 1, 1)
            for i in range(random.randrange(5)):
                m.set(147 + 16 * i, 16, code(ex1, 16))
        else:
            for _ in range(random.randrange(1, 9)):
                m.set(147 + random.randrange(47), 1, 1)
    else:
        m.set(146, 16, code(ex1, 16))
    m.set(214, 6, 1)
    return [m]


def ja_time(t):
    t += datetime.timedelta(hours=9)
    return f"{t.month}月{t.day}日{t.hour}時{t.minute}分"


def hazard_names():
    """The Japanese hazard names exist only in the C++ source."""
    with open(SOURCE, encoding="utf-8") as f:
        text = f.read()
    text = text[text.index("kHazards[] = {"):]
    return text[text.index("{") + 1:text.index("};")].replace('"', "").replace("\n", " ").split(",")


def dcx_text(r):
    """What the C++ side writes, from the values azarashi decoded."""
    c = r.camf
    lines = [{1: "Lアラート", 2: "Jアラート（消防庁）", 3: "Jアラート（関係省庁）", 4: "地方公共団体"}[c.a3] + "(" +
             {"Test": "試験", "Alert": "警報", "Update": "続報", "All Clear": "解除"}[r.a1_message_type] + ")"]
    if c.a1 == 0:
        lines.append("*** これは試験です ***")
    lines.append("種別: " + hazard_names()[c.a4].strip())
    lines.append("深刻度: " + {"Un": "不明", "Mo": "中程度（生命・財産への危険の可能性）", "Se": "重大（生命・財産への大きな危険）",
                            "Ex": "極めて重大（生命・財産への非常に大きな危険）"}[r.a5_severity[:2]])
    if r.a6a7_hazard_onset_datetime:
        lines.append("発生時刻: " + ja_time(r.a6a7_hazard_onset_datetime))
    if c.a8:
        lines.append("継続見込み: " + {"D": "6時間未満", "6": "6時間以上12時間未満", "1": "12時間以上24時間未満"}[r.a8_hazard_duration[0]])
    lines.append("指示: " + r.a11_japanese_library_ja)
    areas = r.ex9_target_area_list_ja if r.ex9_target_area_list_ja is not None else \
        [r.ex1_target_area_ja] if r.ex1_target_area_ja and c.ex1 else []
    if areas:
        lines.append("対象地域: " + "、".join(areas))
    if not r.ignore_a12_to_a16 and any((c.a12, c.a13, c.a14, c.a15, c.a16)):
        lat, lon = -90 + 180 / 0xFFFF * c.a12, -180 + 360 / 0x1FFFF * c.a13
        assert abs(lat - r.a12_ellipse_centre_latitude) < 1e-5 and abs(lon - r.a13_ellipse_centre_longitude) < 1e-5
        lines.append(f"対象範囲: {'南緯' if lat < 0 else '北緯'}{abs(lat):.3f}度 {'西経' if lon < 0 else '東経'}{abs(lon):.3f}度を中心に "
                     f"長半径{r.a14_ellipse_semi_major_axis:.1f}km 短半径{r.a15_ellipse_semi_minor_axis:.1f}km")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("azarashi")
    ap.add_argument("exe")
    ap.add_argument("--count", type=int, default=2000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--write")
    args = ap.parse_args()
    sys.path.insert(0, args.azarashi)
    warnings.simplefilter("ignore")
    random.seed(args.seed)
    l1s = importlib.import_module("azarashi.decoders.nmea")
    error = importlib.import_module("azarashi.exceptions").AzarashiInvalidMessageError

    messages = []
    kinds = [1, 2, 3, 5, 6, 8, 9, 10, 11, 12, 14, "nankai", "dcx", "dcx", "dcx"]
    for i in range(args.count):
        kind = kinds[i % len(kinds)]
        messages += nankai() if kind == "nankai" else dcx() if kind == "dcx" else jma(kind)
    lines, want = [], []
    for m in messages:
        line = m.nmea()
        lines.append(line)
        try:
            report = l1s.Decoder(line, timestamp=NOW).decode()
            want.append(dcx_text(report) if type(report).__module__.endswith("dcx") else str(report))
        except error:
            want.append(None)

    got = run(args.exe, lines)
    bad = [(li, w, g) for li, w, g in zip(lines, want, got) if w != g]
    for li, w, g in bad[:5]:
        print(f"{li}\n--- azarashi\n{w}\n--- c++\n{g}\n")
    if bad or len(got) != len(want):
        sys.exit(f"{len(bad)} of {len(want)} messages differ ({len(got)} answers)")
    print(f"{len(want)} messages agree ({sum(w is None for w in want)} rejected by both)")
    if args.write:
        with open(args.write, "w", encoding="utf-8", newline="\n") as f:
            for li, w in zip(lines, want):
                f.write(li + "\n" + (w or "-") + "\n\x1e\n")


def run(exe, lines):
    """The text of each message, None where there is none."""
    out = subprocess.run([exe, "--now", NOW.strftime("%Y-%m-%d"), "--records"], check=True, stdout=subprocess.PIPE,
                         input="".join(li + "\r\n" for li in lines).encode()).stdout.decode("utf-8")
    return [None if r == "-" else r for r in out.split("\n\x1e\n")[:-1]]


if __name__ == "__main__":
    main()
