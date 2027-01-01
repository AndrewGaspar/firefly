"""Offline checks for generation telemetry in Quiver SDK snapshots."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class LabSdk(unittest.TestCase):
    def check(self, request="4x requested, stereo pairs", rates=(35, 105, 4, "on"),
              *, flags=("--mfg", "4"), error=None, views=None):
        values = {"generation": ("text", request), "presented": ("gauge", 0 if request == "Off" else 4)}
        if rates is not None:
            values.update(base_fps=("gauge", rates[0]), generated_fps=("gauge", rates[1]),
                          fg_ratio=("gauge", rates[2]), fg_active=("state", rates[3]))
        version = "0.7.0" if rates is None else "0.7.1"
        stereo = "mono"
        if views is not None:
            version = "0.8.0"
            if "--cameras" in flags or "--depth" in flags:
                stereo = "hsbs"
            output = "Half SBS, cameras" if "--cameras" in flags else "Half SBS, depth" if "--depth" in flags else "Mono"
            values.update(base_views=("gauge", views), output=("text", output), eyes=("text", "Pair 17 complete"))
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / "quiver-mod.toml").write_text(f'id="jackson"\nversion="{version}"\n')
            (path / "quiver-options.toml").write_text('surface="jackson"\n[option]\n' + "".join(
                f'[metric.{key}]\nkind="{kind}"\n' for key, (kind, _) in values.items()))
            metrics = [dict(id="jackson." + key, kind=kind, value=value)
                       for key, (kind, value) in values.items()]
            snapshot = path / "sdk.json"
            snapshot.write_text(json.dumps([dict(surface="jackson", version=version, sdk="fixture",
                                                 refused=0, options=[], metrics=metrics, stereo=stereo)]))
            run = subprocess.run([sys.executable, Path(__file__).with_name("lab-sdk"), path, snapshot,
                                  *flags], text=True, capture_output=True)
            if error is None:
                self.assertEqual(run.returncode, 0, run.stderr)
            else:
                self.assertNotEqual(run.returncode, 0)
                self.assertIn(error, run.stderr)

    def test_direct(self):
        self.check()
        self.check("4x requested, mono", (30, 87, 3.9, "on"))
        self.check(rates=(30, 60, 4, "on"), error="disagrees")
        self.check(rates=(30, 60, 3, "on"), error="observed 3")
        self.check(rates=(30, 90, 4, "off"), error="fg_active")
        self.check(rates=(None,) * 4, error="base FPS")

    def test_off(self):
        self.check("Off", (60, 0, 1, "off"), flags=("--mfg", "1"))
        self.check("Off", (60, 1, 1.017, "on"), flags=("--mfg", "1"), error="observed")
        self.check("Off", (0, 0, 1, "off"), flags=("--rates",), error="base FPS")

    def test_base_views(self):
        for flags, expected in [(("--cameras",), 2), (("--depth",), 1), (("--layout", "mono"), 1)]:
            self.check(flags=flags, views=expected)
            self.check(flags=flags, views=3 - expected, error="base_views")

    def test_unavailable(self):
        self.check("4x requested, in-game", (None,) * 4)
        self.check("Game setting", (None,) * 4, flags=("--rates",), error="base FPS")
        self.check(rates=None)  # A 0.7.0 manifest has no rate metrics.
        self.check(rates=None, flags=("--rates",), error="does not declare")


if __name__ == "__main__":
    unittest.main()
