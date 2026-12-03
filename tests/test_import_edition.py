"""Exercise edition discovery and layout validation without proprietary data."""
import hashlib
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
from zipfile import ZipFile

SPEC = importlib.util.spec_from_file_location(
    "import_edition", Path(__file__).resolve().parents[1] / "tools/import_edition.py")
imp = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(imp)


def image():
    data = bytearray(0xa00)
    data[0x1c:0x20] = imp.MAGIC
    struct.pack_into(">3I", data, 0x420, 0x500, 0x800, 12)
    struct.pack_into(">I", data, 0x500, 0x100)
    struct.pack_into(">I", data, 0x548, 0x80004000)
    struct.pack_into(">I", data, 0x590, 4)
    struct.pack_into(">I", data, 0x5e0, 0x80004000)
    struct.pack_into(">I", data, 0x600, 0x4e800020)
    struct.pack_into(">3I", data, 0x800, 0x01000000, 0, 1)
    return data


class ImportTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.profiles = self.root / "profiles"

    def test_direct_folder_zip_share_profile_and_preserve_save(self):
        folder = self.root / "package"
        folder.mkdir()
        disc = folder / "game.gcm"
        data = image()
        disc.write_bytes(data)
        profile = imp.prepare_disc(disc, self.profiles)
        self.assertEqual(profile.name, "import-" + hashlib.sha256(data).hexdigest()[:24])
        self.assertEqual((profile / "game.iso").read_bytes(), data)
        self.assertEqual((profile / "main.dol").stat().st_size, 0x104)
        save = profile / "save-test.txt"
        save.write_text("existing save")
        self.assertEqual(imp.prepare_disc(folder, self.profiles), profile)
        archive = self.root / "build.zip"
        with ZipFile(archive, "w") as z:
            z.writestr("nested/deeper/renamed.ISO", data)
            z.writestr("description.txt", "Synthetic file table test")
        self.assertEqual(imp.prepare_disc(archive, self.profiles), profile)
        self.assertEqual(save.read_text(), "existing save")
        self.assertEqual(list(self.profiles.iterdir()), [profile])

    def test_multiple_candidates_need_a_selection(self):
        z = self.root / "several.zip"
        with ZipFile(z, "w") as archive:
            archive.writestr("one.iso", image())
            archive.writestr("two.gcm", image())
        with self.assertRaisesRegex(ValueError, "several disc images"):
            imp.prepare_disc(z, self.profiles)

    def test_patcher_only_package_explains_required_output(self):
        z = self.root / "patch.zip"
        with ZipFile(z, "w") as archive:
            archive.writestr("patch.bps", b"placeholder")
        with self.assertRaisesRegex(ValueError, "apply it to your disc and import the output"):
            imp.prepare_disc(z, self.profiles)

    def test_out_of_bounds_executable_is_rejected_before_installation(self):
        disc = self.root / "invalid.iso"
        data = image()
        struct.pack_into(">I", data, 0x548, 0x84000000)
        disc.write_bytes(data)
        with self.assertRaisesRegex(ValueError, "invalid section"):
            imp.prepare_disc(disc, self.profiles)
        self.assertEqual(list(self.profiles.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
