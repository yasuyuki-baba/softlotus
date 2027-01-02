"""Check the iPad identity, host-only privileges and shipped resources."""
from pathlib import Path
import argparse
import json
import plistlib
import struct
import subprocess
import tempfile

PROJECT = Path(__file__).resolve().parents[2]


def read(path):
    return plistlib.loads(path.read_bytes())


def check(app, unit, build, simulator):
    app_id = app["CFBundleIdentifier"]
    assert unit["CFBundleIdentifier"] == app_id + ".AUv3"
    for key in ("CFBundleVersion", "CFBundleShortVersionString"):
        assert app[key] == unit[key]
    assert app["NSMicrophoneUsageDescription"] and "NSMicrophoneUsageDescription" not in unit
    assert len(set(app["UISupportedInterfaceOrientations~ipad"])) == 4
    assert "NSExtension" not in app
    extension = unit["NSExtension"]
    assert extension["NSExtensionPrincipalClass"] == "SoftLotusViewController"
    assert extension["NSExtensionPointIdentifier"] == "com.apple.AudioUnit-UI"
    component, = extension["NSExtensionAttributes"]["AudioComponents"]
    assert (component["type"], component["subtype"], component["manufacturer"]) == ("aufx", "Slts", "BABA")
    major, minor, patch = map(int, app["CFBundleShortVersionString"].split("."))
    assert component["version"] == (major << 16) + (minor << 8) + patch
    assert component["sandboxSafe"]
    access = {"com.apple.security.application-groups": ["group." + app_id]}
    assert read(build / "Unit.entitlements") == access
    if not simulator:
        access["inter-app-audio"] = True
    assert read(build / "Host.entitlements") == access


def check_templates():
    assets = PROJECT / "apple/Assets.xcassets/AppIcon.appiconset"
    icon, = json.loads((assets / "Contents.json").read_text(encoding="utf-8"))["images"]
    png = (assets / icon["filename"]).read_bytes()
    assert icon["platform"] == "ios" and icon["size"] == "1024x1024"
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    # A single opaque 8-bit RGB source supplies all icon sizes.
    assert struct.unpack_from(">IIBB", png, 16) == (1024, 1024, 8, 2)
    assert read(PROJECT / "apple/PrivacyInfo.xcprivacy")["NSPrivacyTracking"] is False
    with tempfile.TemporaryDirectory() as directory:
        build = Path(directory)
        script = build / "test.cmake"
        script.write_text('''
cmake_minimum_required(VERSION 3.25)
include("${source}/Version.cmake")
include("${source}/apple/Metadata.cmake")
foreach(bundle IN ITEMS App Unit)
  configure_file("${source}/apple/${bundle}.plist.in" "${bundle}.plist" @ONLY)
endforeach()
''', encoding="utf-8")
        for platform, app_id in [("OS", "io.github.yasuyuki-baba.SoftLotus"), ("SIMULATOR", "org.example.SoftLotus")]:
            override = [] if platform == "OS" else [f"-DSOFTLOTUS_APP_ID={app_id}"]
            subprocess.run(["cmake", *override, f"-Dsource={PROJECT.as_posix()}", "-DSOFTLOTUS_VERSION=2.7.3",
                            "-DSOFTLOTUS_APP_BUILD=24", f"-DIPLUG2_IOS_PLATFORM={platform}",
                            "-P", str(script)], cwd=build, check=True)
            app, unit = (read(build / name) for name in ("App.plist", "Unit.plist"))
            assert app["CFBundleShortVersionString"] == "2.7.3" and app["CFBundleVersion"] == "24"
            for info in (app, unit):
                assert info["CFBundleIdentifier"] == "$(PRODUCT_BUNDLE_IDENTIFIER)"
            app["CFBundleIdentifier"] = app_id
            unit["CFBundleIdentifier"] = app["CFBundleIdentifier"] + ".AUv3"
            check(app, unit, build, platform == "SIMULATOR")


def check_product(path, build, simulator):
    plugin = path / "PlugIns/SoftLotusUnit.appex"
    app, unit = read(path / "Info.plist"), read(plugin / "Info.plist")
    check(app, unit, build / "SoftLotus", simulator)
    for folder, info in ((path, app), (plugin, unit)):
        assert info["UIDeviceFamily"] == [2]
        executable = folder / info["CFBundleExecutable"]
        subprocess.run(["lipo", str(executable), "-verify_arch", "arm64"], check=True)
    assert (path / "Assets.car").stat().st_size > 0
    assert read(path / "PrivacyInfo.xcprivacy")["NSPrivacyTracking"] is False
    for font in ["Roboto-Regular.ttf", "MPLUS1p-Regular.ttf"]:
        assert (path / font).read_bytes() == (PROJECT / "resources/fonts" / font).read_bytes()
    for notice in ("GPL-3.0", "SoftLotus", "iPlug2", "iPlug2-dependencies", "MetalNanoVG", "Roboto", "MPLUS1p"):
        assert (path / "notices" / (notice + ".txt")).stat().st_size > 0
    print(f"Verified {app['CFBundleIdentifier']} and its embedded effect")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--product", type=Path)
    parser.add_argument("--build", type=Path)
    parser.add_argument("--simulator", action="store_true")
    args = parser.parse_args()
    if args.product:
        check_product(args.product, args.build, args.simulator)
    else:
        check_templates()
