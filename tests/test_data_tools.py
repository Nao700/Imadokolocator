import datetime
import math
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FIX = os.path.join(HERE, "fixtures")
sys.path.insert(0, os.path.join(HERE, "..", "tools", "data"))

import build_data  # noqa: E402
import jarl_to_csv  # noqa: E402
import imdk_format as F  # noqa: E402
import lookup  # noqa: E402


class FormatTest(unittest.TestCase):
    def test_ring_roundtrip(self):
        pts = [(35_000_000, 139_000_000), (35_000_123, 138_999_000), (-1, 2), (0, 0)]
        self.assertEqual(F.decode_ring(F.encode_ring(pts), 0, len(pts)), pts)

    def test_distance_and_bearing(self):
        # One degree of latitude is about 111.2 km, due north.
        self.assertAlmostEqual(F.distance_m(35, 139, 36, 139) / 1000, 111.2, delta=0.2)
        self.assertAlmostEqual(F.bearing_deg(35, 139, 36, 139), 0.0, places=6)
        self.assertAlmostEqual(F.bearing_deg(35, 139, 35, 140), 89.7, delta=0.3)
        self.assertEqual(F.compass_point(350), "N")
        self.assertEqual(F.compass_point(225), "SW")

    def test_simplify_keeps_shape(self):
        # A square with many points on each side simplifies to its 4 corners.
        ring = [[139 + i / 1000, 35.0] for i in range(100)] + [[139.1, 35 + i / 1000] for i in range(100)]
        ring += [[139.1 - i / 1000, 35.1] for i in range(100)] + [[139.0, 35.1 - i / 1000] for i in range(100)]
        out = build_data.simplify_ring(ring, F.to_micro(0.0002))
        self.assertEqual(len(out), 4)

    def test_tiny_island_survives(self):
        ring = [[139.0, 35.0], [139.00001, 35.0], [139.00001, 35.00001], [139.0, 35.0]]
        self.assertEqual(len(build_data.simplify_ring(ring, F.to_micro(0.001))), 3)


class BuildAndLookupTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        build_data.main([
            "--n03", os.path.join(FIX, "n03_sample.geojson"),
            "--jcc", os.path.join(FIX, "jcc_sample.csv"),
            "--pota", os.path.join(FIX, "pota_sample.csv"),
            "--sota", os.path.join(FIX, "sota_sample.csv"),
            "--a10", os.path.join(FIX, "a10_sample.geojson"),
            "--park-map", os.path.join(FIX, "parks_sample.csv"),
            "--out", cls.tmp.name, "--today", "2026-12-21",
        ])
        with open(os.path.join(cls.tmp.name, "parks.bin"), "rb") as f:
            cls.parks = lookup.ParkData(f.read())
        with open(os.path.join(cls.tmp.name, "muni.bin"), "rb") as f:
            cls.muni = lookup.MuniData(f.read())
        with open(os.path.join(cls.tmp.name, "spots.bin"), "rb") as f:
            cls.spots = lookup.SpotData(f.read())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def where(self, lat, lon):
        m, exact = self.muni.locate(lat, lon)
        return (m["name"], m["kind"], m["number"], exact) if m else None

    def test_city_is_jcc(self):
        self.assertEqual(self.where(35.02, 139.02), ("みなと市", "JCC", "9901", True))

    def test_enclave_inside_hole(self):
        self.assertEqual(self.where(35.05, 139.05), ("山の郡飛地村", "JCG", "99001", True))

    def test_town_in_gun_is_jcg_including_island(self):
        self.assertEqual(self.where(35.05, 139.15), ("山の郡谷川町", "JCG", "99001", True))
        self.assertEqual(self.where(34.905, 139.255), ("山の郡谷川町", "JCG", "99001", True))

    def test_ward_and_fallback_to_city(self):
        self.assertEqual(self.where(35.15, 139.05), ("おおきな市中央区", "JCC", "990201", True))
        self.assertEqual(self.where(35.15, 139.15), ("おおきな市北区", "JCC", "9902", True))

    def test_near_coast_snaps_far_sea_is_none(self):
        name, _, _, exact = self.where(34.999, 139.05)  # about 110 m off the coast
        self.assertEqual(name, "みなと市")
        self.assertFalse(exact)
        self.assertIsNone(self.where(34.5, 139.5))

    def test_number_table(self):
        table = build_data.load_numbers(os.path.join(HERE, "..", "data", "muni_numbers.csv"))
        self.assertGreater(len(table), 1850)
        self.assertEqual(table["01101"], ("010101", F.KIND_JCC))   # a ward
        self.assertEqual(table["47382"], ("47005", F.KIND_JCG))
        prefectures = {}
        for code, (number, kind) in table.items():
            self.assertRegex(number, r"^(\d{4}|\d{6})$" if kind == F.KIND_JCC else r"^\d{5}$")
            prefectures.setdefault(code[:2], set()).add(number[:2])
        self.assertEqual(len(prefectures), 47)
        self.assertEqual({len(v) for v in prefectures.values()}, {1})
        cities = [n for n, kind in table.values() if kind == F.KIND_JCC]
        self.assertEqual(len(cities), len(set(cities)))

    def test_spots_filtered(self):
        refs = sorted(self.spots.spot(i)["ref"] for i in range(self.spots.count))
        # Inactive park, park outside Japan and retired summit are dropped.
        self.assertEqual(refs, ["JA/ZZ-001", "JP-9001", "JP-9002"])

    def test_nearby_bearing_distance(self):
        near = self.spots.nearby(35.05, 139.02, 20_000)
        self.assertEqual(near[0]["ref"], "JP-9001")
        self.assertLess(near[0]["distance_m"], 1)
        summit = next(s for s in near if s["type"] == "SOTA")
        self.assertEqual(summit["alt"], 1200)
        self.assertEqual(summit["points"], 6)
        expect = F.distance_m(35.05, 139.02, 35.09, 139.18)
        self.assertAlmostEqual(summit["distance_m"], expect, delta=1)
        self.assertTrue(60 < summit["bearing"] < 80)  # east-north-east

    def parks_at(self, lat, lon):
        return [(s["ref"], s.get("inside", False)) for s in lookup.pota_here(self.spots, self.parks, lat, lon)]

    def test_inside_park_far_from_its_point(self):
        self.assertEqual(self.parks_at(35.10, 139.005), [("JP-9001", True)])
        self.assertEqual(self.parks_at(35.11, 139.07), [("JP-9001", True), ("JP-9002", True)])

    def test_hole_and_edge_of_park(self):
        self.assertEqual(self.parks_at(35.07, 139.04), [])
        self.assertEqual(self.parks_at(35.0195, 139.05), [("JP-9001", False)])  # 56 m outside
        self.assertEqual(self.parks_at(35.018, 139.05), [])

    def test_split_and_inactive_parks(self):
        # JP-9003 has an area but is not an active POTA park in the sample.
        self.assertEqual(self.parks.refs(), {"JP-9001", "JP-9002"})
        self.assertEqual(self.parks_at(35.12, 139.33), [])

    def test_distance_to_the_edge_of_a_park(self):
        near = lookup.around(self.spots, self.parks, 35.00, 139.04, 20_000)
        park = next(s for s in near if s["ref"] == "JP-9001")
        self.assertAlmostEqual(park["distance_m"], 2224, delta=5)
        self.assertAlmostEqual(park["bearing"], 0, delta=0.1)
        self.assertEqual(sum(s["ref"] == "JP-9001" for s in near), 1)

    def test_retired_summit_kept_when_still_valid(self):
        spots = list(build_data.read_sota(os.path.join(FIX, "sota_sample.csv"), None, datetime.date(2015, 1, 1)))
        self.assertEqual(len(spots), 2)


class JarlToCsvTest(unittest.TestCase):
    def test_lists(self):
        jcc = jarl_to_csv.parse_jcc(os.path.join(FIX, "jcc_list_sample.txt"))
        self.assertEqual(jcc, [("北海道", "札幌市", "0101", "JCC"),
                               ("東京都", "千代田区", "100101", "JCC"),
                               ("東京都", "八王子市", "1002", "JCC")])
        # This file is Shift_JIS, as JARL publishes it.
        jcg = jarl_to_csv.parse_jcg(os.path.join(FIX, "jcg_list_sample.txt"))
        self.assertEqual(jcg, [("北海道", "虻田郡喜茂別町", "01006", "JCG"),
                               ("北海道", "虻田郡豊浦町", "01007", "JCG"),
                               ("東京都", "西多摩郡", "10002", "JCG"),
                               ("東京都", "大島町", "10004", "JCG")])
        ku = jarl_to_csv.parse_ku(os.path.join(FIX, "ku_list_sample.txt"))
        self.assertEqual(ku, [("北海道", "札幌市中央区", "010101", "JCC")])

    def test_shared_gun_name_matches_by_town(self):
        table = {("北海道", "虻田郡豊浦町"): ("01007", F.KIND_JCG),
                 ("北海道", "虻田郡喜茂別町"): ("01006", F.KIND_JCG)}
        self.assertEqual(build_data.lookup_number(table, "北海道", ["虻田郡", "豊浦町"]),
                         ("01007", F.KIND_JCG))


if __name__ == "__main__":
    unittest.main()
