"""Opt-in Windows render check. Set DIVA_PROBE_EXE to an exe next to the mounted ROM."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


@unittest.skipUnless(os.environ.get("DIVA_PROBE_EXE"), "requires a PV probe build and ROM")
class PerformerColorTest(unittest.TestCase):
    def test_envy_cat_walk_lead_and_double(self):
        exe = Path(os.environ["DIVA_PROBE_EXE"]).resolve()
        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "frame.ppm"
            info = subprocess.STARTUPINFO()
            info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            info.wShowWindow = subprocess.SW_HIDE
            subprocess.run(
                [str(exe), "--pv3d-probe", "724", "76", str(image), "MIK", "1"],
                cwd=exe.parent, env=dict(os.environ, PV_QUALITY="1"),
                startupinfo=info, check=True, timeout=180,
            )
            fmt, dimensions, levels, pixels = image.read_bytes().split(b"\n", 3)
        self.assertEqual((fmt, levels), (b"P6", b"255"))
        w, h = map(int, dimensions.split())
        self.assertEqual(len(pixels), w * h * 3)

        def brightness(x, y):
            # Sample small regions inside the two performers at the 16:9 probe aspect.
            cx, cy = round(w * x), round(h * y)
            values = [pixels[3 * (j*w+i) + c] for j in range(cy-8, cy+8)
                      for i in range(cx-8, cx+8) for c in range(3)]
            return sum(values) / len(values)

        self.assertGreater(brightness(.23, .382), 110, "lead was rendered as a silhouette")
        self.assertLess(brightness(.755, .576), 45, "double lost its silhouette")


if __name__ == "__main__":
    unittest.main()
