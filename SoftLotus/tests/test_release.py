import hashlib
import io
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
from make_installer import FORMATS, check_payload_access, distribution, stage_component, windows_zip
from verify_release import check_linux_binary, check_version, verify_archive


class ReleaseTests(unittest.TestCase):
    def generate(self, version=None):
        script = Path(__file__).resolve().parents[1] / "Version.cmake"
        options = [] if version is None else [f"-DSOFTLOTUS_VERSION={version}"]
        subprocess.run(["cmake", *options, "-P", str(script)], cwd=self.root, check=True,
                       capture_output=True)
        return self.root / "SoftLotus/generated"

    def test_bundle_identity(self):
        resources = self.generate("1.2.3")
        for target, kind in (("AU", "audiounit"), ("CLAP", "clap"), ("VST3", "vst3"), ("macOS", "app")):
            with self.subTest(target=target):
                info = plistlib.loads((resources / f"SoftLotus-{target}-Info.plist").read_bytes())
                self.assertEqual(info["CFBundleVersion"], "1.2.3")
                self.assertEqual(info["CFBundleShortVersionString"], "1.2.3")
                self.assertEqual(info["LSMinimumSystemVersion"], "12.0")
                self.assertEqual(info["CFBundleIdentifier"], f"io.github.yasuyuki-baba.{kind}.SoftLotus")
                self.assertTrue(info["CFBundleGetInfoString"].endswith("Copyright 2026 babab"))
                if target != "macOS":
                    self.assertEqual(info["CFBundleSignature"], "Slts")
                if target == "AU":
                    component, = info["AudioComponents"]
                    self.assertEqual(component["manufacturer"], "BABA")
                    self.assertEqual(component["subtype"], "Slts")
                    self.assertEqual(component["factoryFunction"], "SoftLotus_Factory")
                    self.assertEqual(info["NSPrincipalClass"], "SoftLotus_View")

    def test_versions(self):
        for value in (None, "65535.255.255"):
            config = (self.generate(value) / "SoftLotusVersion.h").read_text()
            check_version(value or "0.0.0", config, None)
        for value in ("", "1.2", "v1.2.3", "1.2.3-extra", "01.2.3", "65536.0.0", "1.256.0", "1.0.256"):
            with self.subTest(value=value), self.assertRaises(subprocess.CalledProcessError):
                self.generate(value)
        config = (self.generate("1.2.3") / "SoftLotusVersion.h").read_text()
        for tag in (None, "v1.2.3"):
            check_version("1.2.3", config, tag)
        for tag in ("v1.2.4", "1.2.3", "v1.2.3-extra"):
            with self.assertRaises(ValueError):
                check_version("1.2.3", config, tag)
        for field in ("1.2.3", "0x00010203", "1,2,3,0"):
            with self.assertRaises(ValueError):
                check_version("1.2.3", config.replace(field, "0"), None)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.output = self.root / "out"
        self.presets = self.root / "presets"
        self.presets.mkdir()
        (self.presets / "Test.xml").write_bytes(b"<preset/>")
        self.archive = self.root / "test.tar.gz"
        self.checksum = self.root / "test.tar.gz.sha256"
        self.font = (SCRIPTS.parent / "resources/fonts/Roboto-Regular.ttf").read_bytes()
        self.font_license = (SCRIPTS.parent / "resources/fonts/LICENSE-Roboto.txt").read_bytes()
        self.files = {"Factory/Test.xml": b"<preset/>", "INSTALL.md": (SCRIPTS.parents[1] / "docs/INSTALL.md").read_bytes(),
                      "licenses/LICENSE-Roboto.txt": self.font_license}
        generated = self.root / "SoftLotus/generated"
        generated.mkdir(parents=True)
        for name in ("iPlug2", "VST3", "CLAP", "CLAP-helpers"):
            original = f"{name} license".encode()
            self.files[f"licenses/{name}.txt"] = original
            (generated / f"{name}.txt").write_bytes(original)

        dependencies = Path(__file__).resolve().parents[1] / "resources/iPlug2-dependencies.txt"
        self.files["licenses/iPlug2-dependencies.txt"] = dependencies.read_bytes()
        self.files["licenses/GPL-3.0.txt"] = (Path(__file__).resolve().parents[2] / "LICENSE").read_bytes()
        self.files["licenses/SoftLotus.txt"] = b"GPL-3.0-or-later\ngit clone --branch v1.2.3 --recurse-submodules"
        (generated / "SoftLotus.txt").write_bytes(self.files["licenses/SoftLotus.txt"])

    def binary(self, name, data=b"binary"):
        path = self.output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        self.files[name] = path.read_bytes()

    def verify(self, platform, signed_payload=None):
        with tarfile.open(self.archive, "w:gz") as tar:
            for name, data in self.files.items():
                entry = tarfile.TarInfo(name)
                entry.size = len(data)
                tar.addfile(entry, io.BytesIO(data))
        verify_archive(self.archive, platform, self.presets, "1.2.3", self.output, signed_payload)

    @unittest.skipUnless(os.name == "posix", "Requires Bash")
    def test_non_release_single_config(self):
        build = self.root / "build/native"
        build.mkdir(parents=True)
        for config in ("", "Debug", "RelWithDebInfo"):
            with self.subTest(config=config):
                (build / "CMakeCache.txt").write_text(f"CMAKE_BUILD_TYPE:STRING={config}\n")
                result = subprocess.run(["bash", SCRIPTS / "package-release.sh", "Linux"], cwd=self.root,
                                        text=True, capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("-DCMAKE_BUILD_TYPE=Release", result.stderr)
                self.assertFalse((self.root / "dist").exists())

    @unittest.skipUnless(os.name == "posix", "Requires Bash")
    def test_tsan_build_cannot_ship(self):
        build = self.root / "build/native"
        build.mkdir(parents=True)
        (build / "CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=Release\nSOFTLOTUS_ENABLE_TSAN:BOOL=ON\n")
        result = subprocess.run(["bash", SCRIPTS / "package-release.sh", "Linux"], cwd=self.root,
                                text=True, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("SOFTLOTUS_ENABLE_TSAN=OFF", result.stderr)
        self.assertFalse((self.root / "dist").exists())

    @unittest.skipUnless(os.name == "posix", "Requires Bash")
    def test_package_rebuilds_before_staging(self):
        (self.root / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.25)
project(Probe NONE)
enable_testing()
foreach(fmt IN ITEMS clap vst3)
  add_custom_target(softlotus-${fmt}-tests
    COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_BINARY_DIR}/built-${fmt}")
endforeach()
add_test(NAME softlotus-clap COMMAND "${CMAKE_COMMAND}" -E true)
add_test(NAME softlotus-vst3 COMMAND "${CMAKE_COMMAND}" -E false)
""")
        build = self.root / "build/native"
        subprocess.run(["cmake", "-S", self.root, "-B", build, "-DCMAKE_BUILD_TYPE=Release"],
                       capture_output=True, check=True)
        result = subprocess.run(["bash", SCRIPTS / "package-release.sh", "Linux"], cwd=self.root,
                                text=True, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        for fmt in ("clap", "vst3"):
            self.assertTrue((build / f"built-{fmt}").exists())
            self.assertIn(f"softlotus-{fmt}", result.stdout)
        self.assertFalse((self.root / "dist").exists())

    @unittest.skipUnless(os.name == "posix", "Requires Bash")
    def test_existing_audio_unit_is_preserved(self):
        installed = self.root / "Library/Audio/Plug-Ins/Components/SoftLotus.component"
        installed.mkdir(parents=True)
        (installed / "original").write_bytes(b"keep")
        result = subprocess.run(["bash", SCRIPTS / "validate-audio-unit.sh", "missing", "false",
                                 "false", "aufx", "Slts", "BABA"], capture_output=True,
                                env={**os.environ, "HOME": str(self.root)})
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"existing Audio Unit", result.stderr)
        self.assertEqual((installed / "original").read_bytes(), b"keep")

    @unittest.skipUnless(os.name == "posix" and not Path(
        "/Library/Audio/Plug-Ins/Components/SoftLotus.component").exists(), "Requires a clean AU test location")
    def test_temporary_audio_unit(self):
        bundle = self.root / "SoftLotus.component"
        bundle.mkdir()
        (bundle / "original").write_bytes(b"test")
        installed = self.root / "Library/Audio/Plug-Ins/Components/SoftLotus.component"
        mocks = {
            "codesign": 'test "$1" = --verify && test -f "$3/original"',
            "auval": 'if [ "$1" = -a ] && [ -d "$AU" ]; then echo "aufx Slts BABA"; fi\n'
                     'test "$SOFTLOTUS_TEST_PRESET_ROOT" != "$HOME/personal" || exit 8\n'
                     'echo "$SOFTLOTUS_TEST_PRESET_ROOT" > "$HOME/preset-root"',
            "pluginval": 'test "$2" = "$AU" && cmp "$2/original" "$HOME/SoftLotus.component/original" || exit 9\n'
                         'test "$SOFTLOTUS_TEST_PRESET_ROOT" = "$(cat "$HOME/preset-root")" || exit 8\n'
                         'mkdir -p "$SOFTLOTUS_TEST_PRESET_ROOT/Factory"\n'
                         'touch "$SOFTLOTUS_TEST_PRESET_ROOT/Factory/Soft Lotus.xml"\n'
                         'exit "$STATUS"',
        }
        for name, body in mocks.items():
            path = self.root / name
            path.write_text("#!/bin/sh\n" + body + "\n")
            path.chmod(0o755)
        for status in (0, 7):
            env = {**os.environ, "HOME": str(self.root), "PATH": f"{self.root}:{os.environ['PATH']}",
                   "AU": str(installed), "STATUS": str(status), "SOFTLOTUS_TEST_PRESET_ROOT": str(self.root / "personal")}
            result = subprocess.run([sys.executable, SCRIPTS.parent / "tests/run_host.py", "bash",
                                     SCRIPTS / "validate-audio-unit.sh", bundle, "auval", "pluginval",
                                     "aufx", "Slts", "BABA"], capture_output=True, env=env)
            self.assertEqual(result.returncode, status, result.stderr)
            self.assertFalse((self.root / "personal").exists())
            self.assertFalse(Path((self.root / "preset-root").read_text().strip()).exists())
            self.assertFalse(installed.exists())
            self.assertEqual((bundle / "original").read_bytes(), b"test")

    @unittest.skipUnless(os.name == "posix", "Requires POSIX permissions")
    def test_shared_plugin_access(self):
        previous = os.umask(0o077)
        self.addCleanup(os.umask, previous)
        for ext in FORMATS:
            bundle = Path(f"SoftLotus.{ext}/Contents")
            binary = bundle / "MacOS/SoftLotus"
            signature = bundle / "_CodeSignature/CodeResources"
            for name in (binary, signature):
                path = self.root / "payload" / name
                path.parent.mkdir(parents=True)
                path.write_bytes(b"fixture")
            for path in (self.root / "payload").rglob("*"):
                path.chmod(0o755 if path.is_dir() or path.name == "SoftLotus" else 0o644)
            root = stage_component(self.root, ext)
            self.assertEqual(root.stat().st_mode & 0o777, 0o755)
            for path, mode in ((root, 0o700), (root / bundle, 0o700), (root / signature, 0o600),
                               (root / binary, 0o644), (root / binary, 0o777)):
                with self.subTest(path=path, mode=mode):
                    original = path.stat().st_mode & 0o777
                    path.chmod(mode)
                    with self.assertRaisesRegex(ValueError, "Unsafe installer permissions"):
                        check_payload_access(root, ext)
                    path.chmod(original)

    def test_macos_installer_choices(self):
        xml = distribution("1.2.3")
        self.assertEqual(xml.find("options").get("hostArchitectures"), "arm64")
        self.assertEqual(xml.find(".//os-version").get("min"), "12.0")
        self.assertEqual({line.get("choice") for line in xml.findall("choices-outline/line")},
                         {"component", "vst3", "clap"})
        packages = {ref.get("id"): ref for ref in xml.findall("pkg-ref")}
        self.assertEqual(len(packages), 3)
        for choice in xml.findall("choice"):
            package = packages[choice.find("pkg-ref").get("id")]
            self.assertEqual(package.text, choice.get("id") + ".pkg")
            self.assertEqual(package.get("version"), "1.2.3")

    @patch("verify_release.subprocess.check_output")
    def test_glibc(self, readelf):
        binary = Path("SoftLotus.clap")
        readelf.return_value = "Name: GLIBC_2.9   Name: GLIBC_2.38   Name: GLIBCXX_3.4.30"
        check_linux_binary(binary)
        for info in ("Name: GLIBC_2.39   Name: GLIBC_2.38", "Name: GLIBCXX_3.4.30", ""):
            readelf.return_value = info
            with self.assertRaises(ValueError):
                check_linux_binary(binary)

    @patch("verify_release.subprocess.check_output")
    def test_linux_search_paths(self, readelf):
        for tag in ("RPATH", "RUNPATH"):
            with self.subTest(tag=tag):
                readelf.return_value = f"0x001d ({tag}) Library path: [/build/lib]\nName: GLIBC_2.38"
                with self.assertRaisesRegex(ValueError, tag):
                    check_linux_binary(Path("SoftLotus.so"))
                self.assertIn("--dynamic", readelf.call_args.args[0])

    @patch("verify_release.check_linux_binary")
    def test_linux(self, check_binary):
        elf = b"\x7fELF\x02\x01" + bytes(12) + b"\x3e\x00"
        vst = "SoftLotus.vst3/Contents/x86_64-linux/SoftLotus.so"
        self.binary("SoftLotus.clap", elf)
        self.binary(vst, elf)
        for root in ("SoftLotus.clap.resources", "SoftLotus.vst3/Contents/Resources"):
            self.files[f"{root}/ttf/Roboto-Regular.ttf"] = self.font
            self.files[f"{root}/txt/LICENSE-Roboto.txt"] = self.font_license
        self.verify("Linux")
        self.assertEqual([call.args[0].name for call in check_binary.call_args_list],
                         ["SoftLotus.clap", "SoftLotus.so"])
        digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        self.assertEqual(self.checksum.read_bytes(), f"{digest}  test.tar.gz\n".encode())
        self.checksum.unlink()
        for module in ("SoftLotus.clap", vst):
            for wrong in (elf[:4] + b"\x01" + elf[5:], elf[:18] + b"\xb7\x00"):  # ELF32, AArch64
                self.binary(module, wrong)
                with self.assertRaisesRegex(ValueError, "x86-64"):
                    self.verify("Linux")
            self.binary(module, elf)
        for notice in ("iPlug2", "VST3", "CLAP", "CLAP-helpers", "LICENSE-Roboto"):
            with self.subTest(notice=notice):
                name = f"licenses/{notice}.txt"
                original = self.files[name]
                self.files[name] = b"?"
                with self.assertRaisesRegex(ValueError, "differs from source"):
                    self.verify("Linux")
                self.assertFalse(self.checksum.exists())
                self.files[name] = original
        extra = "SoftLotus.vst3/Contents/x86_64-linux/old.so.debug"
        self.files[extra] = b"leftover"
        with self.assertRaisesRegex(ValueError, "Unexpected release files"):
            self.verify("Linux")
        self.assertFalse(self.checksum.exists())
        del self.files[extra]
        self.files["SoftLotus.clap.resources/ttf/Roboto-Regular.ttf"] = b"x"
        with self.assertRaisesRegex(ValueError, "Font differs"):
            self.verify("Linux")

    def test_windows_installer_zip(self):
        payload = self.root / "payload"
        for name, data in self.files.items():
            path = payload / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        setup = self.root / "SoftLotus-Setup.exe"
        setup.write_bytes(b"invalid")
        with self.assertRaises(ValueError):
            windows_zip(self.root, payload)
        setup.write_bytes(b"MZtest")
        with ZipFile(windows_zip(self.root, payload)) as archive:
            self.assertEqual(set(archive.namelist()), {*self.files, setup.name})
            for name, data in self.files.items():
                self.assertEqual(archive.read(name), data)
            self.assertEqual(archive.read(setup.name), setup.read_bytes())

    def test_windows(self):
        # VS_FIXEDFILEINFO header and file/product version 1.2.3.0.
        info = bytes.fromhex("bd 04 ef fe 00 00 01 00") + bytes.fromhex("02 00 01 00 00 00 03 00") * 2
        pe = b"MZ" + bytes(58) + b"\x40\0\0\0PE\0\0\x64\x86" + bytes(18) + b"\x0b\x02"
        vst = "SoftLotus.vst3/Contents/x86_64-win/SoftLotus.vst3"
        self.binary("SoftLotus.clap", pe + info + self.font)
        self.binary(vst, pe + info + self.font)
        self.files["SoftLotus.clap.resources/LICENSE-Roboto.txt"] = self.font_license
        font_license = "SoftLotus.vst3/Contents/Resources/LICENSE-Roboto.txt"
        self.files[font_license] = self.font_license
        self.verify("Windows")
        self.checksum.unlink()
        for name, data in list(self.files.items()):
            with self.subTest(missing=name):
                del self.files[name]
                with self.assertRaises(ValueError):
                    self.verify("Windows")
                self.assertFalse(self.checksum.exists())
                self.files[name] = data
        for name in ("SoftLotus.clap", "Factory/Test.xml", "licenses/VST3.txt", "licenses/GPL-3.0.txt",
                     "licenses/SoftLotus.txt", "licenses/iPlug2-dependencies.txt", font_license):
            original = self.files[name]
            self.files[name] = b" "
            with self.assertRaises(ValueError):
                self.verify("Windows")
            self.files[name] = original
        for module in ("SoftLotus.clap", vst):
            for wrong in (b"MZ", pe[:68] + b"\x64\xaa" + pe[70:], pe[:-1] + b"\x01"):  # ARM64, PE32
                self.binary(module, wrong + info + self.font)
                with self.assertRaisesRegex(ValueError, "x86-64"):
                    self.verify("Windows")
            self.binary(module, pe + info + self.font)
        other = vst.replace("x86_64", "arm64")
        self.files[other] = self.files.pop(vst)
        with self.assertRaisesRegex(ValueError, "x86_64-win"):
            self.verify("Windows")
        self.files[vst] = self.files.pop(other)
        self.binary("SoftLotus.clap", pe + info)
        with self.assertRaisesRegex(ValueError, "embedded font"):
            self.verify("Windows")
        self.binary("SoftLotus.clap", pe + info[:8] + bytes(16) + self.font)
        with self.assertRaisesRegex(ValueError, "Windows file and product version"):
            self.verify("Windows")
        self.binary("SoftLotus.clap", pe + info + self.font)
        self.files["SoftLotus.vst3/PlugIn.ico"] = b"icon"
        self.files["SoftLotus.vst3/desktop.ini"] = b"metadata"
        self.verify("Windows")

    def test_macos(self):
        resources = self.generate("1.2.3")
        for ext, target in (("vst3", "VST3"), ("clap", "CLAP"), ("component", "AU")):
            contents = f"SoftLotus.{ext}/Contents"
            self.binary(f"{contents}/MacOS/SoftLotus")
            self.files[f"{contents}/Resources/Roboto-Regular.ttf"] = self.font
            self.files[f"{contents}/Resources/LICENSE-Roboto.txt"] = self.font_license
            self.files[f"{contents}/PkgInfo"] = b"BNDL????"
            self.files[f"{contents}/_CodeSignature/CodeResources"] = b"signature"
            self.files[f"{contents}/Info.plist"] = (resources / f"SoftLotus-{target}-Info.plist").read_bytes()
        with self.assertRaisesRegex(ValueError, "MetalNanoVG"):
            self.verify("macOS")
        original = resources / "MetalNanoVG.txt"
        original.write_bytes(b"MIT License\nFull SDK notice")
        self.files["licenses/MetalNanoVG.txt"] = b"MIT License"
        with self.assertRaisesRegex(ValueError, "MetalNanoVG"):
            self.verify("macOS")
        self.files["licenses/MetalNanoVG.txt"] = original.read_bytes()
        self.verify("macOS")
        signed_payload = self.root / "signed"
        for ext in FORMATS:
            contents = f"SoftLotus.{ext}/Contents"
            for relative in ("MacOS/SoftLotus", "_CodeSignature/CodeResources"):
                name = f"{contents}/{relative}"
                path = signed_payload / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"developer-id-" + self.files[name])
        with self.assertRaisesRegex(ValueError, "Binary differs"):
            self.verify("macOS", signed_payload)
        unsigned = {}
        for file in signed_payload.rglob("*"):
            if file.is_file():
                name = file.relative_to(signed_payload).as_posix()
                unsigned[name], self.files[name] = self.files[name], file.read_bytes()
        self.verify("macOS", signed_payload)
        signature = "SoftLotus.component/Contents/_CodeSignature/CodeResources"
        self.files[signature] = b"incorrect signature"
        self.checksum.unlink()
        with self.assertRaisesRegex(ValueError, "CodeResources"):
            self.verify("macOS", signed_payload)
        self.assertFalse(self.checksum.exists())
        self.files.update(unsigned)
        font = "SoftLotus.component/Contents/Resources/Roboto-Regular.ttf"
        del self.files[font]
        with self.assertRaisesRegex(ValueError, "Roboto-Regular"):
            self.verify("macOS")
        self.files[font] = self.font
        path = "SoftLotus.component/Contents/Info.plist"
        original = self.files[path]
        for key in ("CFBundleVersion", "LSMinimumSystemVersion", "AudioUnit Version", "AudioComponents"):
            info = plistlib.loads(original)
            info[key] = [{"version": 512}] if key == "AudioComponents" else "1.2.2"
            self.files[path] = plistlib.dumps(info)
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.verify("macOS")


if __name__ == "__main__":
    unittest.main()
