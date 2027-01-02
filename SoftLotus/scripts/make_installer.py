"""Build native installers from the payload checked by package-release.sh."""

import argparse
import filecmp
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import xml.etree.ElementTree as ET
from zipfile import ZipFile

from verify_release import MAC_UNIT, configured_version, write_checksum

FORMATS = {"app": "/Applications", "vst3": "/Library/Audio/Plug-Ins/VST3", "clap": "/Library/Audio/Plug-Ins/CLAP"}
POSTINSTALL = Path(__file__).resolve().parents[1] / "installer/macos/postinstall"


def distribution(version):
    root = ET.Element("installer-gui-script", minSpecVersion="2")
    ET.SubElement(root, "title").text = "Soft Lotus Reverb"
    ET.SubElement(root, "options", customize="always", hostArchitectures="arm64")
    ET.SubElement(root, "domains", enable_localSystem="true", enable_currentUserHome="false",
                  enable_anywhere="false")
    check = ET.SubElement(root, "volume-check")
    ET.SubElement(ET.SubElement(check, "allowed-os-versions"), "os-version", min="12.0")
    outline = ET.SubElement(root, "choices-outline")
    titles = {"app": "Standalone app and AUv3", "vst3": "VST® 3", "clap": "CLAP"}
    for ext in FORMATS:
        ident = f"io.github.yasuyuki-baba.pkg.SoftLotus.{ext}"
        ET.SubElement(outline, "line", choice=ext)
        choice = ET.SubElement(root, "choice", id=ext, title=titles[ext], start_selected="true")
        ET.SubElement(choice, "pkg-ref", id=ident)
        ET.SubElement(root, "pkg-ref", id=ident, version=version).text = f"{ext}.pkg"
    return ET.ElementTree(root)


def check_payload_access(root, ext):
    binaries = {root / f"SoftLotus.{ext}/Contents/MacOS/SoftLotus"}
    if ext == "app":
        binaries.add(root / MAC_UNIT / "MacOS/SoftLotusUnit")
    for binary in binaries:
        if not binary.is_file():
            raise ValueError(f"Missing bundle executable: {binary}")
    for path in (root, *root.rglob("*")):
        mode = path.stat().st_mode & 0o7777
        required = 0o755 if path.is_dir() or path in binaries else 0o644
        if path.is_symlink() or mode != required:
            raise ValueError(f"Unsafe installer permissions {mode:04o}: {path}")


def stage_component(stage, ext):
    root = stage / ext
    bundle = f"SoftLotus.{ext}"
    shutil.copytree(stage / "payload" / bundle, root / bundle)
    # pkgbuild uses this root for the system-wide installation directory.
    root.chmod(0o755)
    check_payload_access(root, ext)
    return root


def macos(stage, version, signing=None):
    xml = distribution(version)
    spec = stage / "distribution.xml"
    xml.write(spec, encoding="utf-8", xml_declaration=True)
    image = stage / "image"
    image.mkdir()
    # Each component can be installed on its own. Stage only the intended script.
    scripts = stage / "scripts"
    scripts.mkdir()
    shutil.copyfile(POSTINSTALL, scripts / "postinstall").chmod(0o755)
    for ref in xml.findall("pkg-ref"):
        ext = Path(ref.text).stem
        root = stage_component(stage, ext)
        # Keep updates in the system directory even if a user copy exists.
        plist = stage / f"{ext}.plist"
        subprocess.run(["pkgbuild", "--analyze", "--root", root, plist], check=True)
        components = plistlib.loads(plist.read_bytes())
        for item in components:
            item["BundleIsRelocatable"] = False
        plist.write_bytes(plistlib.dumps(components))
        subprocess.run(["pkgbuild", "--root", root, "--component-plist", plist,
                        "--identifier", ref.get("id"), "--version", version,
                        "--install-location", FORMATS[ext], "--scripts", scripts,
                        stage / ref.text], check=True)
    package = image / "SoftLotus.pkg"
    productbuild = ["productbuild", "--distribution", spec, "--package-path", stage]
    if signing:
        keychain, application, installer = signing
        productbuild += ["--sign", installer, "--keychain", keychain, "--timestamp"]
    subprocess.run([*productbuild, package], check=True)
    if signing:
        subprocess.run(["pkgutil", "--check-signature", package], check=True)
    expanded = stage / "expanded"
    subprocess.run(["pkgutil", "--expand-full", package, expanded], check=True)
    for ext in FORMATS:
        component = expanded / f"{ext}.pkg"
        script = component / "Scripts/postinstall"
        if (script.is_symlink() or not script.is_file() or script.stat().st_mode & 0o7777 != 0o755
                or script.read_bytes() != POSTINSTALL.read_bytes()):
            raise ValueError(f"Invalid installer postinstall script: {ext}")
        payload = component / "Payload"
        check_payload_access(payload, ext)
        for source in (stage / "payload" / f"SoftLotus.{ext}").rglob("*"):
            relative = source.relative_to(stage / "payload")
            if source.is_file() and not filecmp.cmp(source, payload / relative, shallow=False):
                raise ValueError(f"Installer file differs from archive: {relative}")
    for name in ("Factory", "licenses"):
        shutil.copytree(stage / "payload" / name, image / name)
    shutil.copy2(stage / "payload/INSTALL.md", image)
    dmg = stage / "soft-lotus-reverb-macOS.dmg"
    subprocess.run(["hdiutil", "create", "-volname", "Soft Lotus Reverb", "-srcfolder", image,
                    "-format", "UDZO", dmg], check=True)
    if signing:
        subprocess.run(["codesign", "--timestamp", "--keychain", keychain, "--sign", application, dmg],
                       check=True)
        subprocess.run(["codesign", "--verify", "--strict", dmg], check=True)
    subprocess.run(["hdiutil", "verify", dmg], check=True)
    return dmg


def windows(stage, version):
    compiler = shutil.which("ISCC.exe") or Path(os.environ["ProgramFiles(x86)"]) / "Inno Setup 6/ISCC.exe"
    script = Path(__file__).resolve().parents[1] / "installer/SoftLotus.iss"
    payload = stage / "payload"
    subprocess.run([compiler, "/Q", f"/DBuildVersion={version}", f"/O{stage}", f"/DPayload={payload}",
                    script], check=True)
    return windows_zip(stage, payload)


def windows_zip(stage, payload):
    setup = stage / "SoftLotus-Setup.exe"
    with setup.open("rb") as stream:
        if stream.read(2) != b"MZ":
            raise ValueError("Invalid installer executable")
    archive = stage / "soft-lotus-reverb-Windows.zip"
    with ZipFile(archive, "w") as out:
        out.write(setup, setup.name)
        for item in [payload / "INSTALL.md", *payload.glob("Factory/*.xml"), *payload.glob("licenses/*")]:
            out.write(item, item.relative_to(payload))
    with ZipFile(archive) as out:
        if out.testzip() is not None:
            raise ValueError("Installer ZIP failed CRC verification")
    return archive


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=("macOS", "Windows"))
    parser.add_argument("stage", type=Path)
    parser.add_argument("--keychain", type=Path)
    parser.add_argument("--application-identity")
    parser.add_argument("--installer-identity")
    args = parser.parse_args()
    signing = (args.keychain, args.application_identity, args.installer_identity)
    if any(signing) and (args.platform != "macOS" or not all(signing)):
        parser.error("Specify all three signing options together, only for macOS")
    stage, version = args.stage.resolve(), configured_version()
    artifact = macos(stage, version, signing if all(signing) else None) if args.platform == "macOS" else windows(stage, version)
    write_checksum(artifact)
