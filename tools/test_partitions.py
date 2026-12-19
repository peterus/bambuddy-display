"""Checks partitions_esp32_4MB.csv: python3 -m unittest discover -s tools -p 'test_*.py'"""

import os
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLASH_SIZE = 4 * 1024 * 1024
SECTOR = 4096
APP_ALIGN = 0x10000


def read_table():
    rows = []
    with open(os.path.join(ROOT, "partitions_esp32_4MB.csv"), encoding="ascii") as f:
        for line in f:
            cols = [c.strip() for c in line.split("#")[0].split(",")]
            if len(cols) >= 5 and cols[0]:
                rows.append({"name": cols[0], "type": cols[1], "subtype": cols[2],
                             "offset": int(cols[3], 0), "size": int(cols[4], 0)})
    return rows


class PartitionTableTest(unittest.TestCase):
    def test_layout(self):
        rows = read_table()
        names = [r["name"] for r in rows]
        # Labels the firmware looks up (src/platform/esp32/esp32_flash.cpp).
        for name in ["nvs", "otadata", "app0", "app1", "pocket_cfg", "pocket_log"]:
            self.assertIn(name, names)
        end = 0x9000  # bootloader + partition table come first
        for r in sorted(rows, key=lambda r: r["offset"]):
            self.assertGreaterEqual(r["offset"], end, f"{r['name']} overlaps its predecessor")
            self.assertEqual(r["offset"] % SECTOR, 0, r["name"])
            self.assertEqual(r["size"] % SECTOR, 0, r["name"])
            if r["type"] == "app":
                self.assertEqual(r["offset"] % APP_ALIGN, 0, f"{r['name']} must be 64 KB aligned")
            end = r["offset"] + r["size"]
        self.assertLessEqual(end, FLASH_SIZE)

    def test_two_ota_slots_and_data(self):
        rows = {r["name"]: r for r in read_table()}
        self.assertEqual(rows["app0"]["subtype"], "ota_0")
        self.assertEqual(rows["app1"]["subtype"], "ota_1")
        self.assertEqual(rows["app0"]["size"], rows["app1"]["size"])
        self.assertEqual(rows["otadata"]["subtype"], "ota")
        # Settings: 2 logs x 2 sectors (src/app/app.h kFlashLogSectors);
        # the power log needs at least 2 sectors (platform/power_log.h).
        self.assertGreaterEqual(rows["pocket_cfg"]["size"], 4 * SECTOR)
        self.assertGreaterEqual(rows["pocket_log"]["size"], 2 * SECTOR)
        for name in ["pocket_cfg", "pocket_log"]:
            self.assertEqual(rows[name]["type"], "data")


if __name__ == "__main__":
    unittest.main()
