#!/usr/bin/env bash
set -euo pipefail

platform=${1:?Specify Linux, macOS or Windows}
signing=()
verify_options=()
case $# in
  1) ;;
  4)
    [[ "$platform" == macOS && -n "$2" && -n "$3" && -n "$4" ]] || exit 2
    signing=(--keychain "$2" --application-identity "$3" --installer-identity "$4")
    ;;
  *) echo "Usage: $0 PLATFORM [KEYCHAIN APPLICATION_IDENTITY INSTALLER_IDENTITY]" >&2; exit 2 ;;
esac
out=build/native/out
bundles=(SoftLotus.vst3 SoftLotus.clap Factory)
targets=(softlotus-clap-tests)
tests=(softlotus-clap)
case "$platform" in
  macOS)
    bundles+=(SoftLotus.app)
    targets+=(SoftLotus-vst3 softlotus-au-tests)
    tests+=(softlotus-au)
    ;;
  Linux|Windows)
    bundles+=(SoftLotus.clap.resources)
    targets+=(softlotus-vst3-tests)
    tests+=(softlotus-vst3)
    ;;
  *) echo "Unsupported platform $platform" >&2; exit 1 ;;
esac

# Ninja and Makefiles ignore --config. Refuse an unoptimized build before
# running any host tests or copying binaries from an existing build tree.
cache=build/native/CMakeCache.txt
if grep -Eiq '^SOFTLOTUS_ENABLE_TSAN:BOOL=(ON|TRUE|YES|Y|1)$' "$cache"; then
  echo "Use a clean build with SOFTLOTUS_ENABLE_TSAN=OFF before packaging" >&2
  exit 1
fi
if ! grep -q '^CMAKE_CONFIGURATION_TYPES:' "$cache" &&
   ! grep -Eiq '^CMAKE_BUILD_TYPE:[^=]+=Release[[:space:]]*$' "$cache"; then
  echo "Configure build/native with -DCMAKE_BUILD_TYPE=Release before packaging" >&2
  exit 1
fi

# Reconfiguration can update the version header and notices without relinking.
# Build the modules and their host probes together before copying any files.
cmake --build build/native --config Release --target "${targets[@]}"
for test in "${tests[@]}"; do
  ctest --test-dir build/native -C Release --output-on-failure --no-tests=error -R "^${test}$"
done

# Only public artifacts are built in this shell. Keep the temporary stage private.
umask 022
mkdir -p dist

archive="soft-lotus-reverb-$platform.tar.gz"
stage=$(mktemp -d dist/.package.XXXXXXXX)
trap 'rm -rf "$stage"' EXIT
payload="$stage/payload"
mkdir "$payload"
for bundle in "${bundles[@]}"; do
  cp -RP "$out/$bundle" "$payload/"
done
python_bin=python3
if [[ "$platform" == Windows ]] || ! command -v python3 >/dev/null; then python_bin=python; fi
"$python_bin" SoftLotus/scripts/installation_guide.py docs/INSTALL.md "$payload/INSTALL.md"
cmake --install build/native --config Release --component notices --prefix "$payload"
# Reject links before chmod or platform tools could follow them outside the stage.
links=$(find "$payload" -type l)
if [[ -n "$links" ]]; then
  echo "Unexpected symlink in release payload" >&2
  exit 1
fi
# Copies can retain restrictive modes from the build, even with umask 022.
if [[ "$platform" != Windows ]]; then
  find "$payload" -type d -exec chmod 0755 {} +
  find "$payload" -type f -exec chmod 0644 {} +
  if [[ "$platform" == macOS ]]; then
    # The containing app seals its nested extension. Sign it last.
    for ext in vst3 clap appex app; do
      bundle="$payload/SoftLotus.$ext"
      executable=SoftLotus
      entitlements=()
      if [[ "$ext" == appex ]]; then
        bundle="$payload/SoftLotus.app/Contents/PlugIns/SoftLotusUnit.appex"
        executable=SoftLotusUnit
        entitlements=(--entitlements SoftLotus/apple/MacUnit.entitlements)
      elif [[ "$ext" == app ]]; then
        entitlements=(--entitlements SoftLotus/apple/MacApp.entitlements)
      fi
      chmod 0755 "$bundle/Contents/MacOS/$executable"
      archs=$(lipo -archs "$bundle/Contents/MacOS/$executable")
      [[ "$archs" == arm64 ]] || { echo "Expected arm64 for $ext, got $archs" >&2; exit 1; }
      if [[ ${#signing[@]} != 0 ]]; then
        codesign --force --timestamp --options runtime --keychain "$2" --sign "$3" \
          ${entitlements[@]+"${entitlements[@]}"} "$bundle"
        chmod 0644 "$bundle/Contents/_CodeSignature/CodeResources"
        verify_options=(--signed-payload "$payload")
      fi
      codesign --verify --deep --strict "$bundle"
    done
  else
    chmod 0755 "$payload/SoftLotus.clap" "$payload"/SoftLotus.vst3/Contents/*-linux/SoftLotus.so
  fi
fi
"$python_bin" SoftLotus/scripts/make_archive.py "$payload" "$stage/$archive"
"$python_bin" SoftLotus/scripts/verify_release.py "$platform" "$stage/$archive" ${verify_options[@]+"${verify_options[@]}"}
assets=("$archive")
case "$platform" in
  macOS) assets+=(soft-lotus-reverb-macOS.dmg) ;;
  Windows) assets+=(soft-lotus-reverb-Windows.zip) ;;
esac
if [[ "$platform" != Linux ]]; then
  "$python_bin" SoftLotus/scripts/make_installer.py "$platform" "$stage" ${signing[@]+"${signing[@]}"}
fi
for asset in "${assets[@]}"; do
  mv "$stage/$asset" "$stage/$asset.sha256" dist/
done
