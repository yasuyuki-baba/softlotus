#!/bin/bash
# Build an unsigned device archive or exercise the same AU in the iPad simulator.
set -euo pipefail
cd "$(dirname "$0")/../.."
case "${1:-}" in
  device) platform=OS; sdk=iphoneos ;;
  simulator) platform=SIMULATOR; sdk=iphonesimulator ;;
  *) echo 'Usage: bash SoftLotus/scripts/build-ipad.sh device|simulator' >&2; exit 2 ;;
esac
build="$PWD/build/ipad-$1"
cmake -S . -B "$build" -G Xcode -DCMAKE_SYSTEM_NAME=iOS "-DCMAKE_OSX_SYSROOT=$sdk" \
  -DCMAKE_OSX_ARCHITECTURES=arm64 "-DIPLUG2_IOS_PLATFORM=$platform" \
  -DCMAKE_XCODE_ATTRIBUTE_SKIP_INSTALL=YES "-DPython3_EXECUTABLE=$(command -v python3)" \
  "-DSOFTLOTUS_VERSION=${SOFTLOTUS_VERSION:-0.0.0}" "-DSOFTLOTUS_APP_BUILD=${SOFTLOTUS_APP_BUILD:-1}" \
  "-DSOFTLOTUS_APP_ID=${SOFTLOTUS_APP_ID:-io.github.yasuyuki-baba.SoftLotus}"

if [[ "$platform" == OS ]]; then
  archive="$build/SoftLotus.xcarchive"
  xcodebuild archive -project "$build/SoftLotus.xcodeproj" -scheme SoftLotus -configuration Release \
    -destination 'generic/platform=iOS' -archivePath "$archive" CODE_SIGNING_ALLOWED=NO \
    CODE_SIGNING_REQUIRED=NO DEBUG_INFORMATION_FORMAT=dwarf-with-dsym -quiet
  app="$archive/Products/Applications/SoftLotus.app"
  python3 SoftLotus/tests/ipad/Bundle.py --product "$app" --build "$build"
else
  cmake --build "$build" --config Release --target SoftLotus -- ARCHS=arm64 CODE_SIGNING_ALLOWED=YES \
    CODE_SIGN_IDENTITY=- -quiet
  app="$build/SoftLotus/Release-iphonesimulator/SoftLotus.app"
  python3 SoftLotus/tests/ipad/Bundle.py --product "$app" --build "$build" --simulator
  if [[ "${2:-}" != --build-only ]]; then
    python3 SoftLotus/tests/ipad/RunSimulator.py "$app" "$build"
  fi
fi
