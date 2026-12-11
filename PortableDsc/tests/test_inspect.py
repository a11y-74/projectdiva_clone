import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from dsc_inspect import command_table, inspect


class DscTest(unittest.TestCase):
    def test_table_matches_source(self):
        self.assertEqual(len(command_table()), 107)
        self.assertEqual(command_table()[6], ("Target", "7", "TARGET"))

    def test_chart_timing(self):
        table = command_table()
        ids = {name: index for index, (name, _, _) in enumerate(table)}
        words = [0x14050921, ids["Time"], 200000, ids["BarTimeSet"], 120, 3,
                 ids["Target"], 1, 250, 500, 1000, 20, 30, 40,
                 ids["TargetFlyingTime"], 500,
                 ids["Target"], 2, 0, 0, 0, 0, 0, 0]
        # Test vector only; no bundled game chart.
        data = struct.pack("<" + "I" * len(words), *words)
        _, commands, notes = inspect(data)
        self.assertEqual(commands, 5)
        self.assertEqual(len(notes), 2)
        self.assertEqual(notes[0][:2], (2.0, 4.0))
        self.assertEqual(notes[1][:2], (2.0, 2.5))
        with self.assertRaisesRegex(ValueError, "Truncated"):
            inspect(data[:-4])
        with self.assertRaisesRegex(ValueError, "whole 32-bit"):
            inspect(data[:-1])
        with self.assertRaisesRegex(ValueError, "Unknown"):
            inspect(struct.pack("<II", 0x14050921, 9999))

    def test_user_chart(self):
        chart = Path(__file__).resolve().parents[2] / "AndroidPort/app/src/main/assets/pv_096_extreme.dsc"
        version, commands, notes = inspect(chart.read_bytes())
        self.assertEqual((version, commands, len(notes)), (0x14050921, 2218, 1099))
        self.assertEqual(notes[0][2], (0, 60000, 84000, -170000, 220000, 500, 0))
        self.assertAlmostEqual(notes[0][1], 4.6693)


if __name__ == "__main__":
    unittest.main()
