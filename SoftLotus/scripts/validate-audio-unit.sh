#!/bin/bash
# Exercise the same embedded AUv3 the app and external hosts discover. Register
# the build in place, without copying, replacing or re-signing any user files.
set -euo pipefail
app=${1:?Expected path to SoftLotus.app}
mode=${2:?Expected --probe or --auval}
tool=${3:?Expected path to the host test or auval}
unit="$app/Contents/PlugIns/SoftLotusUnit.appex"
id=io.github.yasuyuki-baba.SoftLotus.AUv3
lsregister=${LSREGISTER:-/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister}

fail() {
  echo "::error::$*" >&2
  exit 1
}

[[ "$mode" == --probe || "$mode" == --auval ]] || fail "Expected --probe or --auval"
[[ -d "$unit" ]] || fail "Missing AUv3 extension at $unit"
codesign --verify --deep --strict "$app"

# AU hosts select by component codes. Fail on ambiguity instead of changing
# a user's selected version or testing an older, already installed extension.
for folder in /Library/Audio/Plug-Ins/Components "$HOME/Library/Audio/Plug-Ins/Components"; do
  [[ ! -e "$folder/SoftLotus.component" ]] || fail "An existing component in $folder uses the same AU codes"
done

registrations() {
  pluginkit -m -A -D -v -i "$id" | awk 'index($0, ".appex")'
}

existing=$(registrations)
if [[ -n "$existing" ]]; then
  while IFS= read -r entry; do
    [[ "$entry" == *"$unit" ]] || fail "Another version of $id is registered. Use a clean test account."
  done <<< "$existing"
else
  cleanup() {
    pluginkit -r "$unit" || echo "::warning::Could not unregister $unit"
    "$lsregister" -u "$app" || echo "::warning::Could not unregister $app"
  }
  trap cleanup EXIT
  trap 'exit 1' HUP INT TERM
  "$lsregister" -f "$app"
  pluginkit -a "$unit"
fi

for ((attempt = 1; attempt <= 30; ++attempt)); do
  registered=$(registrations)
  if [[ "$registered" == *"$unit"* ]]; then
    if [[ "$mode" == --probe ]]; then
      "$tool"
      exit 0
    fi
    if "$tool" -a | awk '$1 == "aufx" && $2 == "Slts" && $3 == "BABA" { found = 1 } END { exit !found }'; then
      "$tool" -v aufx Slts BABA
      exit 0
    fi
  fi
  sleep 1
done
fail "Timed out waiting for $id at $unit"
