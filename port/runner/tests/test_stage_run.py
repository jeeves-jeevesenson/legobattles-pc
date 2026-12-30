"""Exercise desktop save and settings isolation with synthetic files only."""

import hashlib
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "linux"))
from stage_run import stage


class StagingTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.binary = self.root / "LegoBattles"
        self.binary.write_bytes(b"fake runner")
        self.binary.chmod(0o700)
        (self.root / "game.toml").write_text("[game]")
        (self.root / "version.txt").write_text("test\n")
        (self.root / "settings.json").write_text("{}")
        (self.root / "auth.json").write_text("{}")
        self.save = self.root / "backup.sav"
        self.save.write_bytes(bytes(512))
        self.save.chmod(0o400)
        self.out = self.root / "private"

    def test_independent_writes(self):
        receipt = stage(self.root, self.out, self.save, os.getpid())
        self.assertEqual(receipt["base_version"], "test")
        self.assertEqual(receipt["LegoBattles_sha256"], hashlib.sha256(b"fake runner").hexdigest())
        self.assertNotEqual(receipt["running_sha256"], receipt["LegoBattles_sha256"])
        self.assertFalse((self.out / "LegoBattles").samefile(self.binary))
        self.assertFalse((self.out / "settings.json").exists())
        self.assertFalse((self.out / "auth.json").exists())
        self.assertFalse(self.out.stat().st_mode & 0o077)
        copy = self.out / "saves" / "LEGO Battles.sav"
        self.assertEqual(copy.read_bytes(), self.save.read_bytes())
        copy.write_bytes(b"test")
        self.assertEqual(self.save.read_bytes(), bytes(512))
        self.assertNotIn(str(self.root), (self.out / "run.json").read_text())

    def test_refuse_existing_destination_and_symlink(self):
        self.out.mkdir()
        link = self.root / "link"
        link.symlink_to(self.out)
        for path in (self.out, link):
            with self.assertRaises(FileExistsError):
                stage(self.root, path, self.save)
        self.assertFalse(list(self.out.iterdir()))

    def test_invalid_snapshot(self):
        with self.assertRaises(ValueError):
            stage(self.root, self.out, self.binary)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
