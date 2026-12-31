"""Check the factory XML compiler and the stamped copies it produces."""

import json
from pathlib import Path
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET


PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT / "scripts"))
from embed_presets import generate


class FactorySourceTests(unittest.TestCase):
    def test_rejects_other_formats(self):
        source = PROJECT / "resources" / "presets" / "Soft Lotus.xml"
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / source.name
            output = Path(folder) / "Factory"
            for version in ("2", "3", "4", ""):
                with self.subTest(version=version):
                    root = ET.parse(source).getroot()
                    root.set("version", version)
                    path.write_bytes(ET.tostring(root))
                    with self.assertRaisesRegex(ValueError, "invalid preset header"):
                        generate([path], "1.2.3", output)
                    self.assertFalse((output / path.name).exists())

    def test_rejects_incomplete_version_one(self):
        source = PROJECT / "resources" / "presets" / "Soft Lotus.xml"
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / source.name
            output = Path(folder) / "Factory"
            root = ET.parse(source).getroot()
            self.assertEqual(root.get("version"), "1")
            for key in ("shimmer", "delaySync", "delayLeftNote", "delayRightNote"):
                root.remove(root.find(key))
            self.assertEqual(len(root), 39)
            path.write_bytes(ET.tostring(root))
            with self.assertRaises(ValueError):
                generate([path], "1.2.3", output)
            self.assertFalse((output / path.name).exists())

    def test_rejects_preformatted_build_stamp(self):
        source = PROJECT / "resources" / "presets" / "Soft Lotus.xml"
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / source.name
            path.write_bytes(source.read_bytes().replace(b'version="1"', b'version="1" pluginVersion="1.0.0"'))
            with self.assertRaisesRegex(ValueError, "without a build stamp"):
                generate([path], "1.2.3", Path(folder) / "Factory")

    def test_versioned_factory_copies(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "Factory"
            files = sorted((PROJECT / "resources" / "presets").glob("*.xml"))
            originals = {path: path.read_bytes() for path in files}
            for version in ("0.0.0", "1.2.3"):
                bank = generate(files, version, output)
                for path in files:
                    with self.subTest(version=version, file=path.name):
                        xml = (output / path.name).read_bytes()
                        root = ET.fromstring(xml)
                        self.assertEqual(root.get("version"), "1")
                        self.assertEqual(len(root), 43)
                        self.assertEqual(root.get("pluginVersion"), version)
                        self.assertIn(json.dumps(xml.decode("utf-8")), bank)
                        self.assertEqual(path.read_bytes(), originals[path])
                        self.assertEqual(xml.replace(f' pluginVersion="{version}"'.encode(), b''), originals[path])


if __name__ == "__main__":
    unittest.main()
