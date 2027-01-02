"""Private request and publisher lifecycle. No systemd or real sensor needed."""
import fcntl
import importlib.util
import os
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

SOURCE = Path(__file__).resolve().parents[1] / 'tools/odyssey/tracking.py'
SPEC = importlib.util.spec_from_file_location('tracking', SOURCE)
tracking = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(tracking)


class TrackerService(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.marker = self.root / 'firefly-tracking/request'
        self.marker.parent.mkdir()
        self.page = self.root / 'hypxr-eyes'

    def test_consume(self):
        self.assertFalse(tracking.consume(self.marker))
        self.marker.touch()
        old = time.time() - 30
        os.utime(self.marker, (old, old))
        self.assertFalse(tracking.consume(self.marker))
        self.assertFalse(self.marker.exists())
        self.marker.touch()
        self.assertTrue(tracking.consume(self.marker))
        self.assertFalse(self.marker.exists())
        self.marker.write_text('keep')
        self.assertFalse(tracking.consume(self.marker))
        self.assertEqual(self.marker.read_text(), 'keep')
        self.marker.unlink()
        self.marker.symlink_to(self.root / 'absent')
        self.assertFalse(tracking.consume(self.marker))
        self.assertTrue(self.marker.is_symlink())

    def test_owner(self):
        self.assertTrue(tracking.available(self.page))
        self.page.touch(mode=0o600)
        with self.page.open('r+') as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            self.assertFalse(tracking.available(self.page))
        self.assertTrue(tracking.available(self.page))
        self.page.chmod(0o644)
        self.assertFalse(tracking.available(self.page))
        self.page.unlink()
        self.page.symlink_to(self.root / 'absent')
        self.assertFalse(tracking.available(self.page))

    def test_lease(self):
        launcher = self.root / 'publisher'
        launcher.write_text("""#!/bin/sh
set -eu
test "$*" = '--source leia'
trap 'echo stopped >> "$0.events"; exit 0' TERM
echo started >> "$0.events"
while :; do sleep 0.05; done
""")
        launcher.chmod(0o700)
        events = self.root / 'publisher.events'
        tracking.serve(self.root, launcher)
        self.assertFalse(events.exists())
        self.marker.touch()
        with patch.object(tracking, 'TIMEOUT', .75):
            tracking.serve(self.root, launcher)
        self.assertEqual(events.read_text().splitlines(), ['started', 'stopped'])


if __name__ == '__main__':
    unittest.main()
