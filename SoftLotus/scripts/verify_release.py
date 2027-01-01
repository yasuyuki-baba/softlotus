"""Check a release against the configured project and hash the verified archive."""

import argparse
import hashlib
import os
from pathlib import Path, PurePosixPath
import plistlib
import re
import struct
import subprocess
import tarfile

from embed_presets import factory_xml
from installation_guide import offline_guide

RESOURCES = Path(__file__).resolve().parents[1] / "resources"
PROJECT = RESOURCES.parents[1]
VST_CREDIT = "VST is a registered trademark of Steinberg Media Technologies GmbH."
DEPENDENCY_NOTICES_SHA256 = "31c0e67f3a7ae56b356efb12f648f856d8506260283c3d0f58dd35a0fd6def3d"
MAC_APP = "SoftLotus.app/Contents"
MAC_UNIT = f"{MAC_APP}/PlugIns/SoftLotusUnit.appex/Contents"


def check_auv3_bundle(info, unit, version):
    app_id = "io.github.yasuyuki-baba.SoftLotus"
    if (info.get("CFBundleIdentifier") != app_id + (".AUv3" if unit else "")
            or info.get("CFBundlePackageType") != ("XPC!" if unit else "APPL")
            or info.get("CFBundleExecutable") != ("SoftLotusUnit" if unit else "SoftLotus")):
        raise ValueError("Incorrect macOS app or AUv3 bundle identity")
    if not unit:
        if info.get("CFBundleIconFile") != "SoftLotus.icns":
            raise ValueError("Incorrect standalone app icon")
        if not info.get("NSMicrophoneUsageDescription") or "NSExtension" in info:
            raise ValueError("Incorrect standalone app permissions or extension metadata")
        return
    extension = info.get("NSExtension", {})
    if ("NSMicrophoneUsageDescription" in info
            or extension.get("NSExtensionPointIdentifier") != "com.apple.AudioUnit-UI"
            or extension.get("NSExtensionPrincipalClass") != "SoftLotusViewController"):
        raise ValueError("Incorrect AUv3 extension metadata")
    components = extension.get("NSExtensionAttributes", {}).get("AudioComponents", [])
    expected = {"type": "aufx", "manufacturer": "BABA", "subtype": "Slts", "version": packed_version(version)}
    if len(components) != 1 or any(components[0].get(k) != v for k, v in expected.items()):
        raise ValueError("Incorrect AUv3 effect identity or version")


def check_dependency_notices(data):
    # Pin the entire reviewed file, including repeated grants. Ignore wrapping and line endings.
    if hashlib.sha256(b" ".join(data.split())).hexdigest() != DEPENDENCY_NOTICES_SHA256:
        raise ValueError("Review iPlug2-dependencies.txt against the pinned sources before updating its SHA-256")


def packed_version(version):
    major, minor, patch = map(int, version.split("."))
    if major > 65535 or minor > 255 or patch > 255:
        raise ValueError(f"Version cannot be encoded by iPlug2: {version}")
    return (major << 16) | (minor << 8) | patch


def check_version(version, config, tag):
    encoded = packed_version(version)
    for name, value in (("PLUG_VERSION_STR", f'"{version}"'), ("PLUG_VERSION_HEX", f"0x{encoded:08X}"),
                        ("SOFTLOTUS_FILE_VERSION", version.replace(".", ",") + ",0")):
        if not re.search(rf"^#define[ \t]+{name}[ \t]+{re.escape(value)}\s*$",
                         config, re.MULTILINE | re.IGNORECASE):
            raise ValueError(f"Expected {name} {value}")
    if tag is not None and tag != f"v{version}":
        raise ValueError(f"Expected tag v{version}, got {tag}")


def check_x86_64(name, data, platform):
    if platform == "Linux":
        # ELF64, little endian, e_machine == EM_X86_64.
        if data.startswith(b"\x7fELF\x02\x01") and data[18:20] == b"\x3e\x00":
            return
    elif platform == "Windows" and data.startswith(b"MZ") and len(data) >= 64:
        # e_lfanew locates the PE signature, COFF header and optional header.
        offset, = struct.unpack_from("<I", data, 0x3c)
        if (data[offset:offset + 6] == b"PE\0\0\x64\x86"
                and data[offset + 24:offset + 26] == b"\x0b\x02"):  # AMD64, PE32+
            return
    raise ValueError(f"Expected an x86-64 {platform} module: {name}")


def check_linux_binary(binary):
    # Inspect the ELF requirements of the shipped module, not the build host libc.
    info = subprocess.check_output(["readelf", "--dynamic", "--version-info", "--wide", binary],
                                   env={**os.environ, "LC_ALL": "C"}, text=True)
    if re.search(r"\((?:RPATH|RUNPATH)\)", info):
        raise ValueError(f"Unexpected RPATH or RUNPATH in {binary}")
    versions = re.findall(r"Name:\s+GLIBC_(\d+(?:\.\d+)+)\b", info)
    if not versions:
        raise ValueError(f"No glibc version requirements found in {binary}")
    required = max(tuple(map(int, version.split("."))) for version in versions)
    label = ".".join(map(str, required))
    if required > (2, 38):
        raise ValueError(f"{binary} requires glibc {label}, exceeding the documented 2.38 baseline")
    print(f"{binary.name} requires glibc {label}")


def verify_archive(path, platform, presets, version, output, signed_payload=None, *, tagged=False):
    fonts = {f"{family}-Regular.ttf": (RESOURCES / f"fonts/{family}-Regular.ttf").read_bytes()
             for family in ("Roboto", "MPLUS1p")}
    font_licenses = [RESOURCES / f"fonts/LICENSE-{family}.txt" for family in ("Roboto", "MPLUS1p")]
    generated = output.parent / "SoftLotus/generated"

    def check_mode(entry, expected):
        # Windows file attributes do not encode POSIX access permissions.
        if platform != "Windows" and entry.mode != expected:
            raise ValueError(f"Unexpected archive permissions {entry.mode:04o}, expected {expected:04o}: {entry.name}")

    with tarfile.open(path, "r:gz") as archive:
        files = {}
        directories = set()
        for entry in archive:
            if entry.uid != 0 or entry.gid != 0 or entry.uname or entry.gname:
                raise ValueError(f"Unexpected archive owner or group: {entry.name}")
            if entry.name in files or entry.name in directories:
                raise ValueError(f"Duplicate archive entry: {entry.name}")
            if entry.isdir():
                check_mode(entry, 0o755)
                directories.add(entry.name)
                continue
            if not entry.isfile() or not entry.size:
                raise ValueError(f"Invalid or empty file: {entry.name}")
            files[entry.name] = entry

        checked = set()
        binaries = set()

        def read(name):
            if name not in files:
                raise ValueError(f"Missing file: {name}")
            checked.add(name)
            with archive.extractfile(files[name]) as stream:
                return stream.read()

        def check_copy(name, source):
            data = read(name)
            if not data.strip() or data != source.read_bytes():
                raise ValueError(f"File differs from source: {name}")
            return data

        def check_fonts(root, *, include_licenses=True):
            prefix = f"{root}/ttf" if platform == "Linux" else root
            notices = f"{root}/txt" if platform == "Linux" else root
            if platform != "Windows":
                for filename, font in fonts.items():
                    if read(f"{prefix}/{filename}") != font:
                        raise ValueError(f"Font differs from source: {prefix}/{filename}")
            if include_licenses:
                for notice in font_licenses:
                    check_copy(f"{notices}/{notice.name}", notice)

        def check_binary(name):
            binaries.add(name)
            data = read(name)
            if data != ((signed_payload or output) / name).read_bytes():
                raise ValueError(f"Binary differs from build: {name}")
            if platform in ("Linux", "Windows"):
                check_x86_64(name, data, platform)
            if platform == "Linux":
                check_linux_binary(output / name)
            elif platform == "Windows":
                # main.rc embeds both fonts and a VS_FIXEDFILEINFO with matching file and product versions.
                if any(font not in data for font in fonts.values()):
                    raise ValueError(f"Missing or different embedded font: {name}")
                major, minor, patch = map(int, version.split("."))
                ms, ls = (major << 16) | minor, patch << 16
                if struct.pack("<6I", 0xFEEF04BD, 0x10000, ms, ls, ms, ls) not in data:
                    raise ValueError(f"Expected Windows file and product version {version}: {name}")

        guide = read("INSTALL.md")
        if guide != offline_guide(PROJECT / "docs/INSTALL.md"):
            raise ValueError("Unexpected offline installation guide: INSTALL.md")
        check_copy("licenses/vst-compatible.png", PROJECT / "docs/licenses/vst-compatible.png")
        check_copy("licenses/GPL-3.0.txt", PROJECT / "LICENSE")
        for notice in font_licenses:
            check_copy(f"licenses/{notice.name}", notice)
        notices = check_copy("licenses/iPlug2-dependencies.txt", RESOURCES / "iPlug2-dependencies.txt")
        check_dependency_notices(notices)
        for notice in ("iPlug2", "VST3", "CLAP", "CLAP-helpers", "SoftLotus"):
            check_copy(f"licenses/{notice}.txt", generated / f"{notice}.txt")
        grant = read("licenses/SoftLotus.txt")
        if b"GPL-3.0-or-later" not in grant:
            raise ValueError("Missing license grant")
        if tagged:
            if f"git clone --branch v{version} --recurse-submodules ".encode() not in grant:
                raise ValueError("Missing matching release tag in source instructions")
        elif b"git clone" in grant or b"ask the distributor for the exact source" not in grant:
            raise ValueError("Expected source instructions for an untagged build")
        if any(VST_CREDIT.encode() not in data or "VST®".encode() not in data for data in (guide, grant)):
            raise ValueError("Missing VST trademark notice")
        if platform == "macOS":
            check_copy("licenses/MetalNanoVG.txt", generated / "MetalNanoVG.txt")

        expected = {f"Factory/{p.name}": p for p in presets.glob("*.xml")}
        if not expected or expected.keys() != {n for n in files if n.startswith("Factory/")}:
            raise ValueError("Factory preset list differs from source")
        for name, source in expected.items():
            if read(name) != factory_xml(source, version):
                raise ValueError(f"Preset differs from version {version} of the source: {name}")

        if platform == "macOS":
            for contents in ("SoftLotus.vst3/Contents", "SoftLotus.clap/Contents", MAC_UNIT, MAC_APP):
                info = plistlib.loads(read(f"{contents}/Info.plist"))
                for key in ("CFBundleVersion", "CFBundleShortVersionString"):
                    if info.get(key) != version:
                        raise ValueError(f"Expected {key} {version} in {contents}")
                if info.get("LSMinimumSystemVersion") != "12.0":
                    raise ValueError(f"Expected macOS 12.0 in {contents}")
                if contents in (MAC_UNIT, MAC_APP):
                    check_auv3_bundle(info, contents == MAC_UNIT, version)
                executable = "SoftLotusUnit" if contents == MAC_UNIT else "SoftLotus"
                check_binary(f"{contents}/MacOS/{executable}")
                check_fonts(f"{contents}/Resources", include_licenses=contents not in (MAC_UNIT, MAC_APP))
                # Signing and bundle metadata vary by generator.
                checked.add(f"{contents}/PkgInfo")
                signature = f"{contents}/_CodeSignature/CodeResources"
                if signed_payload is not None:
                    check_copy(signature, signed_payload / signature)
                else:
                    checked.add(signature)
            resources = f"{MAC_APP}/Resources"
            # Xcode can serialize the manifest as a binary property list.
            privacy = RESOURCES.parent / "apple/PrivacyInfo.xcprivacy"
            if plistlib.loads(read(f"{resources}/PrivacyInfo.xcprivacy")) != plistlib.loads(privacy.read_bytes()):
                raise ValueError("App privacy manifest differs from source")
            check_copy(f"{resources}/SoftLotus.icns", output / resources / "SoftLotus.icns")
            for notice in ("GPL-3.0", "SoftLotus", "iPlug2", "iPlug2-dependencies", "MetalNanoVG", "Roboto", "MPLUS1p"):
                license_name = f"LICENSE-{notice}" if notice in ("Roboto", "MPLUS1p") else notice
                if read(f"{resources}/notices/{notice}.txt") != read(f"licenses/{license_name}.txt"):
                    raise ValueError(f"App notice differs from release: {notice}")
        else:
            check_binary("SoftLotus.clap")
            suffix = "linux/SoftLotus.so" if platform == "Linux" else "win/SoftLotus.vst3"
            check_binary(f"SoftLotus.vst3/Contents/x86_64-{suffix}")
            for root in ("SoftLotus.clap.resources", "SoftLotus.vst3/Contents/Resources"):
                check_fonts(root)
            if platform == "Windows":
                checked.update(("SoftLotus.vst3/PlugIn.ico", "SoftLotus.vst3/desktop.ini"))

        # Bundle folders are copied recursively, including leftovers from earlier builds.
        unexpected = files.keys() - checked
        if unexpected:
            raise ValueError(f"Unexpected release files: {sorted(unexpected)}")
        # Tar uses POSIX names even on Windows. Parent entries are optional.
        parents = {str(parent) for name in files for parent in PurePosixPath(name).parents}
        unexpected = directories - parents
        if unexpected:
            raise ValueError(f"Unexpected release directories: {sorted(unexpected)}")
        for name, entry in files.items():
            check_mode(entry, 0o755 if name in binaries else 0o644)

    write_checksum(path)


def write_checksum(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    path.with_name(path.name + ".sha256").write_bytes(
        f"{digest.hexdigest()}  {path.name}\n".encode("ascii"))


def configured_version():
    cache = Path("build/native/CMakeCache.txt").read_text(encoding="utf-8")
    match = re.search(r"^CMAKE_PROJECT_VERSION:STATIC=(\d+\.\d+\.\d+)$", cache, re.MULTILINE)
    if not match:
        raise ValueError("Missing configured CMake project version")
    version = match.group(1)
    tag = os.environ["GITHUB_REF_NAME"] if os.getenv("GITHUB_REF_TYPE") == "tag" else None
    check_version(version, Path("build/native/SoftLotus/generated/SoftLotusVersion.h").read_text(encoding="utf-8"), tag)
    return version


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=("Linux", "macOS", "Windows"))
    parser.add_argument("archive", type=Path)
    parser.add_argument("--signed-payload", type=Path)
    args = parser.parse_args()
    if args.signed_payload is not None and args.platform != "macOS":
        parser.error("--signed-payload is only supported on macOS")
    version = configured_version()
    verify_archive(args.archive, args.platform, Path("SoftLotus/resources/presets"),
                   version, Path("build/native/out"), args.signed_payload,
                   tagged=os.getenv("GITHUB_REF_TYPE") == "tag")


if __name__ == "__main__":
    main()
