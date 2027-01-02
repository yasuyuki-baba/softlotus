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
from installation_guide import offline_guide
from make_archive import write_archive
from make_installer import FORMATS, POSTINSTALL, check_payload_access, distribution, stage_component, windows_zip
from verify_release import (MAC_APP, MAC_UNIT, VST_CREDIT, check_auv3_bundle, check_dependency_notices,
                            check_linux_binary, check_version, verify_archive)


class ReleaseTests(unittest.TestCase):
    def generate(self, version=None, *, tag=None):
        script = Path(__file__).resolve().parents[1] / "Version.cmake"
        options = [] if version is None else [f"-DSOFTLOTUS_VERSION={version}"]
        env = dict(os.environ, GITHUB_REF_TYPE="tag" if tag else "branch", GITHUB_REF_NAME=tag or "main")
        subprocess.run(["cmake", *options, "-P", str(script)], cwd=self.root, check=True,
                       capture_output=True, env=env)
        return self.root / "SoftLotus/generated"

    @staticmethod
    def mac_info(resources, target):
        # Resolve the two build settings that Xcode substitutes in the extension plist.
        info = (resources / f"SoftLotus-{target}-Info.plist").read_bytes()
        if target == "AUv3":
            info = info.replace(b"$(EXECUTABLE_NAME)", b"SoftLotusUnit").replace(
                b"$(PRODUCT_BUNDLE_IDENTIFIER)", b"io.github.yasuyuki-baba.SoftLotus.AUv3")
        return info

    def test_bundle_identity(self):
        resources = self.generate("1.2.3")
        for target in ("CLAP", "VST3", "macOS", "AUv3"):
            with self.subTest(target=target):
                info = plistlib.loads(self.mac_info(resources, target))
                self.assertEqual(info["CFBundleVersion"], "1.2.3")
                self.assertEqual(info["CFBundleShortVersionString"], "1.2.3")
                self.assertEqual(info["LSMinimumSystemVersion"], "12.0")
                if target in ("macOS", "AUv3"):
                    check_auv3_bundle(info, target == "AUv3", "1.2.3")
                else:
                    self.assertEqual(info["CFBundleIdentifier"], f"io.github.yasuyuki-baba.{target.lower()}.SoftLotus")
                    self.assertTrue(info["CFBundleGetInfoString"].endswith("Copyright 2026 babab"))
                    self.assertEqual(info["CFBundleSignature"], "Slts")

    def test_macos_entitlements(self):
        for target in ("MacApp", "MacUnit"):
            with self.subTest(target=target):
                path = SCRIPTS.parent / "apple" / f"{target}.entitlements"
                expected = {"com.apple.security.app-sandbox": True}
                if target == "MacApp":
                    expected["com.apple.security.device.audio-input"] = True
                else:
                    expected["com.apple.security.files.user-selected.read-write"] = True
                    expected["com.apple.security.files.bookmarks.app-scope"] = True
                self.assertEqual(plistlib.loads(path.read_bytes()), expected)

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
        source = (SCRIPTS.parent / "resources/presets/Soft Lotus.xml").read_bytes()
        preset = source.replace(b'name="Soft Lotus"', b'name="Test"')
        (self.presets / "Test.xml").write_bytes(preset)
        stamped = preset.replace(b'version="1"', b'version="1" pluginVersion="1.2.3"')
        self.archive = self.root / "test.tar.gz"
        self.checksum = self.root / "test.tar.gz.sha256"
        self.binaries = set()
        fonts = SCRIPTS.parent / "resources/fonts"
        self.fonts = {name: (fonts / name).read_bytes() for name in ("Roboto-Regular.ttf", "MPLUS1p-Regular.ttf")}
        self.font_licenses = {name: (fonts / name).read_bytes()
                              for name in ("LICENSE-Roboto.txt", "LICENSE-MPLUS1p.txt")}
        self.files = {"Factory/Test.xml": stamped,
                      "INSTALL.md": offline_guide(SCRIPTS.parents[1] / "docs/INSTALL.md"),
                      "licenses/vst-compatible.png": (SCRIPTS.parents[1] / "docs/licenses/vst-compatible.png").read_bytes(),
                      **{f"licenses/{name}": data for name, data in self.font_licenses.items()}}
        generated = self.root / "SoftLotus/generated"
        generated.mkdir(parents=True)
        for name in ("iPlug2", "VST3", "CLAP", "CLAP-helpers"):
            original = f"{name} license".encode()
            self.files[f"licenses/{name}.txt"] = original
            (generated / f"{name}.txt").write_bytes(original)

        dependencies = Path(__file__).resolve().parents[1] / "resources/iPlug2-dependencies.txt"
        self.files["licenses/iPlug2-dependencies.txt"] = dependencies.read_bytes()
        self.files["licenses/GPL-3.0.txt"] = (Path(__file__).resolve().parents[2] / "LICENSE").read_bytes()
        self.files["licenses/SoftLotus.txt"] = (self.generate("1.2.3") / "SoftLotus.txt").read_bytes()

    def binary(self, name, data=b"binary"):
        path = self.output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        self.binaries.add(name)
        self.files[name] = path.read_bytes()

    def verify(self, platform, modes=None, extra=(), *, signed_payload=None, tagged=False):
        modes = modes or {}
        with tarfile.open(self.archive, "w:gz", compresslevel=0) as tar:
            for name, data in [("Factory", None), *self.files.items(), *extra]:
                entry = tarfile.TarInfo(name)
                if data is None:
                    entry.type = tarfile.DIRTYPE
                    entry.mode = modes.get(name, 0o755)
                    tar.addfile(entry)
                    continue
                entry.mode = modes.get(name, 0o755 if name in self.binaries else 0o644)
                entry.size = len(data)
                tar.addfile(entry, io.BytesIO(data))
        verify_archive(self.archive, platform, self.presets, "1.2.3", self.output, signed_payload, tagged=tagged)

    @patch("verify_release.check_linux_binary")
    def test_source_instructions(self, _check_binary):
        self.linux_payload()
        name = "licenses/SoftLotus.txt"
        for version in (None, "1.2.3"):
            notice = (self.generate(version) / "SoftLotus.txt").read_bytes()
            self.assertIn(b"ask the distributor for the exact source", notice)
            self.assertNotIn(b"git clone", notice)
        with self.assertRaisesRegex(ValueError, "matching release tag"):
            self.verify("Linux", tagged=True)
        self.files[name] = (self.generate("1.2.3", tag="v1.2.3") / "SoftLotus.txt").read_bytes()
        self.assertIn(b"git clone --branch v1.2.3 --recurse-submodules", self.files[name])
        with self.assertRaisesRegex(ValueError, "untagged build"):
            self.verify("Linux")
        self.verify("Linux", tagged=True)

    def assert_rejects_bad_modes(self, platform):
        # Change only the mode of one entry in an otherwise valid release.
        cases = [("Factory", 0o700), ("Factory", 0o2755), ("INSTALL.md", 0o600),
                 ("licenses/vst-compatible.png", 0o755), ("Factory/Test.xml", 0o1644)]
        for binary in sorted(self.binaries):
            cases.extend([(binary, 0o644), (binary, 0o4755)])
        for name, mode in cases:
            with self.subTest(platform=platform, name=name, mode=oct(mode)):
                with self.assertRaisesRegex(ValueError, "Unexpected archive permissions"):
                    self.verify(platform, {name: mode})
                self.assertFalse(self.checksum.exists())

    def test_factory_version(self):
        self.files["Factory/Test.xml"] = self.files["Factory/Test.xml"].replace(b"1.2.3", b"0.0.0")
        with self.assertRaisesRegex(ValueError, "Preset differs"):
            self.verify("Linux")
        self.assertFalse(self.checksum.exists())

    def test_dependency_notices(self):
        data = self.files["licenses/iPlug2-dependencies.txt"]
        check_dependency_notices(data)
        lines = data.splitlines()
        check_dependency_notices(b"\r\n".join(lines))
        check_dependency_notices(b" ".join(lines))
        # Drop one line at a time, even when several components share the same terms.
        for index, line in enumerate(lines):
            if line.strip():
                with self.subTest(line=index + 1), self.assertRaises(ValueError):
                    check_dependency_notices(b"\n".join(lines[:index] + lines[index + 1:]))

    def test_changed_dependency_notice_in_archive_and_source(self):
        name = "licenses/iPlug2-dependencies.txt"
        self.files[name] = self.files[name].replace(b"MATERIALS", b"PRODUCTS", 1)  # Khronos disclaimer
        with self.assertRaisesRegex(ValueError, "differs from source"):
            self.verify("Linux")

        # A package that faithfully copies an edited source must still fail.
        resources = self.root / "resources"
        (resources / "fonts").mkdir(parents=True)
        for filename, data in {**self.fonts, **self.font_licenses}.items():
            (resources / "fonts" / filename).write_bytes(data)
        (resources / "iPlug2-dependencies.txt").write_bytes(self.files[name])
        with patch("verify_release.RESOURCES", resources), self.assertRaisesRegex(ValueError, "iPlug2-dependencies"):
            self.verify("Linux")
        self.assertFalse(self.checksum.exists())

    def test_trademark_notices(self):
        project = SCRIPTS.parents[1]
        logo = project / "docs/licenses/vst-compatible.png"
        self.assertEqual(hashlib.sha256(logo.read_bytes()).hexdigest(),
                         "5dfcead97f55b4857491efeb23f8a24851c779bfee3b57a70df36d302be7feaa")
        for name in ("README.md", "docs/INSTALL.md", "docs/user-guide.md",
                     "docs/development.md", "docs/requirements.md"):
            with self.subTest(doc=name):
                text = (project / name).read_text(encoding="utf-8")
                self.assertIn(VST_CREDIT, text)
                self.assertTrue(text.partition("VST")[2].startswith("®"))
        release = (project / ".github/workflows/cd-release.yml").read_text(encoding="utf-8")
        self.assertIn(VST_CREDIT, release)
        self.assertIn("docs/licenses/vst-compatible.png", release)
        installer = (SCRIPTS.parent / "installer/SoftLotus.iss").read_text(encoding="utf-8-sig")
        self.assertIn('Description: "VST® 3"', installer)

    def test_offline_installation_guide(self):
        source = (SCRIPTS.parents[1] / "docs/INSTALL.md").read_text(encoding="utf-8")
        title, logo, body = self.files["INSTALL.md"].decode("utf-8").split("\n\n", 2)
        self.assertNotIn("vst-compatible.png", source)
        self.assertIn('src="licenses/vst-compatible.png"', logo)
        self.assertEqual(f"{title}\n\n{body}", source)
        self.files["INSTALL.md"] = source.encode("utf-8")
        with self.assertRaisesRegex(ValueError, "INSTALL.md"):
            self.verify("Linux")

    def test_archive_owners_and_modes(self):
        if os.name == "posix":
            previous = os.umask(0o077)
            self.addCleanup(os.umask, previous)
        payload = self.root / "payload"
        modes = {"bundle": 0o755, "bundle/module": 0o755, "bundle/.resource": 0o644, "INSTALL.md": 0o644}
        (payload / "bundle").mkdir(parents=True)
        for name, mode in modes.items():
            item = payload / name
            if not item.is_dir():
                item.write_bytes(b"fixture")
            item.chmod(mode)
        write_archive(payload, self.archive)
        with tarfile.open(self.archive, "r:gz") as archive:
            self.assertCountEqual(archive.getnames(), modes)
            for entry in archive:
                with self.subTest(name=entry.name):
                    self.assertEqual((entry.uid, entry.gid, entry.uname, entry.gname), (0, 0, "", ""))
                    if os.name == "posix":
                        self.assertEqual(entry.mode, modes[entry.name])

    def test_reject_archive_owners(self):
        for field, value in (("uid", 501), ("gid", 20), ("uname", "builder"), ("gname", "staff")):
            for kind in (tarfile.REGTYPE, tarfile.DIRTYPE):
                with self.subTest(field=field, kind=kind):
                    entry = tarfile.TarInfo("item")
                    entry.type = kind
                    entry.size = 1 if entry.isfile() else 0
                    setattr(entry, field, value)
                    with tarfile.open(self.archive, "w:gz", compresslevel=0) as archive:
                        archive.addfile(entry, io.BytesIO(b"x"))
                    with self.assertRaisesRegex(ValueError, "archive owner"):
                        verify_archive(self.archive, "Linux", self.presets, "1.2.3", self.output)
                    self.assertFalse(self.checksum.exists())

    @unittest.skipUnless(os.name == "posix", "Requires symlinks")
    def test_archive_does_not_follow_links(self):
        payload = self.root / "payload"
        payload.mkdir()
        (payload / "Factory").symlink_to(self.presets)
        write_archive(payload, self.archive)
        with tarfile.open(self.archive, "r:gz") as archive:
            self.assertEqual(archive.getnames(), ["Factory"])
            self.assertTrue(archive.getmember("Factory").issym())
        with self.assertRaisesRegex(ValueError, "Invalid or empty file"):
            verify_archive(self.archive, "Linux", self.presets, "1.2.3", self.output)
        self.assertFalse(self.checksum.exists())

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

    @unittest.skipUnless(os.name == "posix" and not Path(
        "/Library/Audio/Plug-Ins/Components/SoftLotus.component").exists(), "Requires a clean AU test location")
    def test_auv3_registration(self):
        app = (self.root / "build output" / "SoftLotus.app").resolve()
        unit = app / "Contents/PlugIns/SoftLotusUnit.appex"
        unit.mkdir(parents=True)
        mocks = {
            "codesign": 'test "$*" = "--verify --deep --strict $APP"',
            "lsregister": 'echo "$*" >> "$HOME/changes"',
            "pluginkit": """
case "$1" in
  -m) if test -s "$HOME/unit"; then
        echo "+ io.github.yasuyuki-baba.SoftLotus.AUv3(1) $(cat "$HOME/unit")"
      fi ;;
  -a) echo "$2" > "$HOME/unit" ;;
  -r) test "$2" = "$(cat "$HOME/unit")" && : > "$HOME/unit" ;;
  *) exit 8 ;;
esac
""",
            "auval": """
if test "$1" = -a; then
  if test -s "$HOME/unit"; then echo "aufx Slts BABA"; fi
  exit 0
fi
test "$*" = "-v aufx Slts BABA" || exit 8
echo auval >> "$HOME/ran"
exit "$STATUS"
""",
            "probe": 'test "$#" = 0 || exit 8\necho probe >> "$HOME/ran"\nexit "$STATUS"',
        }
        for name, body in mocks.items():
            path = self.root / name
            path.write_text("#!/bin/sh\n" + body + "\n")
            path.chmod(0o755)
        env = {**os.environ, "HOME": str(self.root), "PATH": f"{self.root}:{os.environ['PATH']}",
               "APP": str(app), "LSREGISTER": str(self.root / "lsregister")}
        for mode in ("auval", "probe"):
            for existing, status in (("", 0), ("", 7), (str(unit), 0), ("/other/" + unit.name, 1)):
                with self.subTest(mode=mode, existing=existing, status=status):
                    (self.root / "unit").write_text(existing)
                    (self.root / "changes").write_text("")
                    (self.root / "ran").write_text("")
                    result = subprocess.run(["bash", SCRIPTS / "validate-audio-unit.sh", app,
                                             f"--{mode}", self.root / mode],
                                            capture_output=True, env=dict(env, STATUS=str(status)), timeout=15)
                    self.assertEqual(result.returncode, status, result.stderr)
                    self.assertEqual((self.root / "unit").read_text().strip(), existing)
                    self.assertEqual((self.root / "changes").read_text().splitlines(),
                                     [] if existing else [f"-f {app}", f"-u {app}"])
                    self.assertEqual((self.root / "ran").read_text().strip(),
                                     "" if existing and existing != str(unit) else mode)

    @unittest.skipUnless(os.name == "posix", "Requires POSIX permissions")
    def test_shared_plugin_access(self):
        previous = os.umask(0o077)
        self.addCleanup(os.umask, previous)
        for ext in FORMATS:
            bundle = Path(f"SoftLotus.{ext}/Contents")
            binary = bundle / "MacOS/SoftLotus"
            signature = bundle / "_CodeSignature/CodeResources"
            executables = {binary}
            if ext == "app":
                executables.add(Path(MAC_UNIT) / "MacOS/SoftLotusUnit")
            for name in (*executables, signature):
                path = self.root / "payload" / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"fixture")
            payload = self.root / "payload"
            (payload / bundle.parent).chmod(0o755)
            for path in (payload / bundle.parent).rglob("*"):
                path.chmod(0o755 if path.is_dir() or path.relative_to(payload) in executables else 0o644)
            root = stage_component(self.root, ext)
            self.assertEqual(root.stat().st_mode & 0o777, 0o755)
            invalid = [(root, 0o700), (root / bundle, 0o700), (root / signature, 0o600)]
            invalid.extend((root / item, mode) for item in executables for mode in (0o644, 0o777))
            for path, mode in invalid:
                with self.subTest(path=path, mode=mode):
                    original = path.stat().st_mode & 0o777
                    path.chmod(mode)
                    with self.assertRaisesRegex(ValueError, "Unsafe installer permissions"):
                        check_payload_access(root, ext)
                    path.chmod(original)

    def run_postinstall(self, home, uid="501", volume="/"):
        # Replace only the macOS session lookup and privilege switch. Run the
        # real directory creation with separate installer and user homes.
        script = POSTINSTALL.read_text().replace("/usr/bin/stat", "console_stat").replace(
            "/usr/bin/sudo", "as_user")
        mocks = """
console_stat() {
    [ "$*" = "-f %u /dev/console" ] || return 1
    echo "$TEST_UID"
}
as_user() {
    echo "$4" > invoked
    [ "$1 $2 $3 $4 $5" = "-n -H -u #$TEST_UID --" ] || return 1
    shift 5
    HOME="$TEST_HOME" "$@"
}
"""
        result = subprocess.run(["/bin/sh", "-c", mocks + script, "postinstall", "app.pkg",
                                 "/Applications", volume], cwd=self.root, text=True, capture_output=True,
                                env={"HOME": str(self.root), "TEST_HOME": str(home), "TEST_UID": uid})
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((self.root / "Library").exists())
        return result.stderr

    @unittest.skipUnless(os.name == "posix", "Requires POSIX shell and permissions")
    def test_macos_postinstall_preserves_presets(self):
        home = self.root / "User Home"
        home.mkdir()
        folder = home / "Library/Application Support/Soft Lotus/Presets/User"
        self.assertEqual(self.run_postinstall(home), "")
        self.assertEqual(folder.stat().st_mode & 0o777, 0o700)
        self.assertEqual(list(folder.parent.iterdir()), [folder])
        self.assertEqual(list(folder.iterdir()), [])
        preset = folder / "My Sound.xml"
        preset.write_bytes(b"existing preset")
        folder.chmod(0o750)
        self.assertEqual(self.run_postinstall(home), "")
        self.assertEqual(folder.stat().st_mode & 0o777, 0o750)
        self.assertEqual(preset.read_bytes(), b"existing preset")

    @unittest.skipUnless(os.name == "posix", "Requires POSIX shell and permissions")
    def test_macos_postinstall_skips_unavailable_folders(self):
        home = self.root / "Account"
        home.mkdir()
        for uid, volume in (("0", "/"), ("248", "/"), ("501", "/Volumes/Other")):
            with self.subTest(uid=uid, volume=volume):
                self.run_postinstall(home, uid, volume)
                self.assertFalse((self.root / "invoked").exists())
        self.assertIn("could not prepare", self.run_postinstall(home / "missing"))
        self.assertEqual(list(home.iterdir()), [])
        support = home / "Library/Application Support"
        support.mkdir(parents=True)
        other = self.root / "Other"
        other.mkdir()
        (support / "Soft Lotus").symlink_to(other, target_is_directory=True)
        self.assertIn("could not prepare", self.run_postinstall(home))
        self.assertEqual(list(other.iterdir()), [])

    def test_macos_installer_choices(self):
        xml = distribution("1.2.3")
        self.assertEqual(xml.find("options").get("hostArchitectures"), "arm64")
        self.assertEqual(xml.find(".//os-version").get("min"), "12.0")
        self.assertEqual({line.get("choice") for line in xml.findall("choices-outline/line")},
                         {"app", "vst3", "clap"})
        self.assertEqual(FORMATS["app"], "/Applications")
        self.assertEqual(xml.find("choice[@id='app']").get("title"), "Standalone app and AUv3")
        self.assertEqual(xml.find("choice[@id='vst3']").get("title"), "VST® 3")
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

    def linux_payload(self):
        elf = b"\x7fELF\x02\x01" + bytes(12) + b"\x3e\x00"
        vst = "SoftLotus.vst3/Contents/x86_64-linux/SoftLotus.so"
        self.binary("SoftLotus.clap", elf)
        self.binary(vst, elf)
        for root in ("SoftLotus.clap.resources", "SoftLotus.vst3/Contents/Resources"):
            self.files.update({f"{root}/ttf/{name}": data for name, data in self.fonts.items()})
            self.files.update({f"{root}/txt/{name}": data for name, data in self.font_licenses.items()})
        return elf, vst

    @patch("verify_release.check_linux_binary")
    def test_reject_extra_directories_and_duplicates(self, _check_binary):
        self.linux_payload()
        with self.assertRaisesRegex(ValueError, "Unexpected release directories"):
            self.verify("Linux", extra=[("SoftLotus.clap.resources/.old-build", None)])
        self.assertFalse(self.checksum.exists())
        for name, data in (("Factory", None), ("Factory", b"file"), ("INSTALL.md", None), ("INSTALL.md", b"copy")):
            with self.subTest(name=name, directory=data is None):
                with self.assertRaisesRegex(ValueError, "Duplicate archive entry"):
                    self.verify("Linux", extra=[(name, data)])
                self.assertFalse(self.checksum.exists())

    @patch("verify_release.check_linux_binary")
    def test_linux(self, check_binary):
        elf, vst = self.linux_payload()
        self.verify("Linux")
        self.assertEqual([call.args[0].name for call in check_binary.call_args_list],
                         ["SoftLotus.clap", "SoftLotus.so"])
        digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        self.assertEqual(self.checksum.read_bytes(), f"{digest}  test.tar.gz\n".encode())
        self.checksum.unlink()
        self.assert_rejects_bad_modes("Linux")
        for module in ("SoftLotus.clap", vst):
            for wrong in (elf[:4] + b"\x01" + elf[5:], elf[:18] + b"\xb7\x00"):  # ELF32, AArch64
                self.binary(module, wrong)
                with self.assertRaisesRegex(ValueError, "x86-64"):
                    self.verify("Linux")
            self.binary(module, elf)
        for notice in ("iPlug2", "VST3", "CLAP", "CLAP-helpers", "LICENSE-Roboto", "LICENSE-MPLUS1p"):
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
        for filename, font in self.fonts.items():
            path = f"SoftLotus.clap.resources/ttf/{filename}"
            self.files[path] = b"x"
            with self.assertRaisesRegex(ValueError, "Font differs"):
                self.verify("Linux")
            self.files[path] = font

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
            # No Unix extra fields carrying the build account's UID or GID.
            self.assertFalse(any(entry.extra for entry in archive.infolist()))
            for name, data in self.files.items():
                self.assertEqual(archive.read(name), data)
            self.assertEqual(archive.read(setup.name), setup.read_bytes())

    def test_windows(self):
        # VS_FIXEDFILEINFO header and file/product version 1.2.3.0.
        info = bytes.fromhex("bd 04 ef fe 00 00 01 00") + bytes.fromhex("02 00 01 00 00 00 03 00") * 2
        pe = b"MZ" + bytes(58) + b"\x40\0\0\0PE\0\0\x64\x86" + bytes(18) + b"\x0b\x02"
        vst = "SoftLotus.vst3/Contents/x86_64-win/SoftLotus.vst3"
        embedded = b"".join(self.fonts.values())
        self.binary("SoftLotus.clap", pe + info + embedded)
        self.binary(vst, pe + info + embedded)
        for root in ("SoftLotus.clap.resources", "SoftLotus.vst3/Contents/Resources"):
            self.files.update({f"{root}/{name}": data for name, data in self.font_licenses.items()})
        font_license = "SoftLotus.vst3/Contents/Resources/LICENSE-MPLUS1p.txt"
        # Windows tar headers can use writable file and directory defaults.
        self.verify("Windows", {"Factory": 0o777, "SoftLotus.clap": 0o666, "INSTALL.md": 0o666},
                    extra=[("SoftLotus.vst3/Contents/Resources", None)])
        self.checksum.unlink()
        for name, data in list(self.files.items()):
            with self.subTest(missing=name):
                del self.files[name]
                with self.assertRaises(ValueError):
                    self.verify("Windows")
                self.assertFalse(self.checksum.exists())
                self.files[name] = data
        for name in ("SoftLotus.clap", "Factory/Test.xml", "licenses/VST3.txt", "licenses/GPL-3.0.txt",
                     "licenses/SoftLotus.txt", "licenses/iPlug2-dependencies.txt", "licenses/vst-compatible.png", font_license):
            original = self.files[name]
            self.files[name] = b" "
            with self.assertRaises(ValueError):
                self.verify("Windows")
            self.files[name] = original
        for module in ("SoftLotus.clap", vst):
            for wrong in (b"MZ", pe[:68] + b"\x64\xaa" + pe[70:], pe[:-1] + b"\x01"):  # ARM64, PE32
                self.binary(module, wrong + info + embedded)
                with self.assertRaisesRegex(ValueError, "x86-64"):
                    self.verify("Windows")
            self.binary(module, pe + info + embedded)
        other = vst.replace("x86_64", "arm64")
        self.files[other] = self.files.pop(vst)
        with self.assertRaisesRegex(ValueError, "x86_64-win"):
            self.verify("Windows")
        self.files[vst] = self.files.pop(other)
        for font in self.fonts.values():
            self.binary("SoftLotus.clap", pe + info + font)
            with self.assertRaisesRegex(ValueError, "embedded font"):
                self.verify("Windows")
        self.binary("SoftLotus.clap", pe + info[:8] + bytes(16) + embedded)
        with self.assertRaisesRegex(ValueError, "Windows file and product version"):
            self.verify("Windows")
        self.binary("SoftLotus.clap", pe + info + embedded)
        self.files["SoftLotus.vst3/PlugIn.ico"] = b"icon"
        self.files["SoftLotus.vst3/desktop.ini"] = b"metadata"
        self.verify("Windows")

    def test_macos(self):
        resources = self.generate("1.2.3")
        for contents, target in (("SoftLotus.vst3/Contents", "VST3"), ("SoftLotus.clap/Contents", "CLAP"),
                                 (MAC_APP, "macOS"), (MAC_UNIT, "AUv3")):
            executable = "SoftLotusUnit" if target == "AUv3" else "SoftLotus"
            self.binary(f"{contents}/MacOS/{executable}")
            bundled = self.fonts if target in ("macOS", "AUv3") else {**self.fonts, **self.font_licenses}
            for name, data in bundled.items():
                self.files[f"{contents}/Resources/{name}"] = data
            self.files[f"{contents}/PkgInfo"] = b"BNDL????"
            self.files[f"{contents}/_CodeSignature/CodeResources"] = b"signature"
            self.files[f"{contents}/Info.plist"] = self.mac_info(resources, target)
        app = f"{MAC_APP}/Resources"
        self.files[f"{app}/PrivacyInfo.xcprivacy"] = (SCRIPTS.parent / "apple/PrivacyInfo.xcprivacy").read_bytes()
        icon = f"{app}/SoftLotus.icns"
        (self.output / icon).parent.mkdir()
        (self.output / icon).write_bytes(b"icns")
        self.files[icon] = b"icns"
        with self.assertRaisesRegex(ValueError, "MetalNanoVG"):
            self.verify("macOS")
        original = resources / "MetalNanoVG.txt"
        original.write_bytes(b"MIT License\nFull SDK notice")
        self.files["licenses/MetalNanoVG.txt"] = b"MIT License"
        with self.assertRaisesRegex(ValueError, "MetalNanoVG"):
            self.verify("macOS")
        self.files["licenses/MetalNanoVG.txt"] = original.read_bytes()
        for notice in ("GPL-3.0", "SoftLotus", "iPlug2", "iPlug2-dependencies", "MetalNanoVG", "Roboto", "MPLUS1p"):
            source = f"LICENSE-{notice}" if notice in ("Roboto", "MPLUS1p") else notice
            self.files[f"{app}/notices/{notice}.txt"] = self.files[f"licenses/{source}.txt"]
        self.verify("macOS")
        signed_payload = self.root / "signed"
        for name, data in self.files.items():
            if name in self.binaries or name.endswith("/_CodeSignature/CodeResources"):
                path = signed_payload / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"developer-id-" + data)
        with self.assertRaisesRegex(ValueError, "Binary differs"):
            self.verify("macOS", signed_payload=signed_payload)
        unsigned = {}
        for file in signed_payload.rglob("*"):
            if file.is_file():
                name = file.relative_to(signed_payload).as_posix()
                unsigned[name], self.files[name] = self.files[name], file.read_bytes()
        self.verify("macOS", signed_payload=signed_payload)
        signature = f"{MAC_UNIT}/_CodeSignature/CodeResources"
        self.files[signature] = b"incorrect signature"
        self.checksum.unlink()
        with self.assertRaisesRegex(ValueError, "CodeResources"):
            self.verify("macOS", signed_payload=signed_payload)
        self.assertFalse(self.checksum.exists())
        self.files.update(unsigned)
        self.assert_rejects_bad_modes("macOS")
        for missing in (f"{MAC_UNIT}/Resources/Roboto-Regular.ttf", f"{MAC_UNIT}/MacOS/SoftLotusUnit",
                        f"{MAC_APP}/MacOS/SoftLotus", f"{app}/notices/SoftLotus.txt", icon):
            data = self.files.pop(missing)
            with self.subTest(missing=missing), self.assertRaisesRegex(ValueError, "Missing file"):
                self.verify("macOS")
            self.files[missing] = data
        with self.assertRaisesRegex(ValueError, "Unexpected release files"):
            self.verify("macOS", extra=[("SoftLotus.component/Contents/MacOS/SoftLotus", b"legacy")])
        for contents in (MAC_APP, MAC_UNIT):
            path = f"{contents}/Info.plist"
            original = self.files[path]
            for key in ("CFBundleVersion", "LSMinimumSystemVersion", "CFBundleIdentifier", "CFBundleExecutable"):
                info = plistlib.loads(original)
                info[key] = "1.2.2"
                self.files[path] = plistlib.dumps(info)
                with self.subTest(contents=contents, key=key), self.assertRaises(ValueError):
                    self.verify("macOS")
            self.files[path] = original
        path = f"{MAC_UNIT}/Info.plist"
        original = self.files[path]
        for key in ("version", "type", "manufacturer", "subtype"):
            info = plistlib.loads(original)
            info["NSExtension"]["NSExtensionAttributes"]["AudioComponents"][0][key] = 512
            self.files[path] = plistlib.dumps(info)
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "AUv3 effect"):
                self.verify("macOS")


if __name__ == "__main__":
    unittest.main()
