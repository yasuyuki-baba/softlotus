#!/bin/bash
set -euo pipefail

bundle=$1
auval=$2
pluginval=$3
type=$4
subtype=$5
manufacturer=$6
folder="${HOME:?}/Library/Audio/Plug-Ins/Components"
component="$folder/SoftLotus.component"

# auval identifies a component by its codes, so any other installation is ambiguous.
for existing in "$component" /Library/Audio/Plug-Ins/Components/SoftLotus.component; do
  if [[ -e "$existing" || -L "$existing" ]]; then
    echo "Cannot validate with an existing Audio Unit at $existing" >&2
    exit 1
  fi
done

registered() {
  "$auval" -a | awk -v type="$type" -v subtype="$subtype" -v manufacturer="$manufacturer" \
    '$1 == type && $2 == subtype && $3 == manufacturer { found = 1 } END { exit !found }'
}

if registered; then
  echo "Another Audio Unit is registered as $type $subtype $manufacturer" >&2
  exit 1
fi

# Only remove the directory created by this invocation. Never re-sign a validation copy.
codesign --verify --strict "$bundle"
mkdir -p "$folder"
mkdir "$component"
trap 'rm -rf "$component"' EXIT
trap 'exit 1' HUP INT TERM
cp -R "$bundle/." "$component/"
diff -qr "$bundle" "$component"
codesign --verify --strict "$component"

# Allow the registrar to notice the new component.
touch "$component"
for ((attempt = 1; attempt <= 10; ++attempt)); do
  if registered; then
    break
  fi
  sleep 1
done

echo "Validating Audio Unit with auval"
"$auval" -v "$type" "$subtype" "$manufacturer"
echo "Validating Audio Unit with pluginval"
"$pluginval" --validate "$component" --strictness-level 5 --skip-gui-tests --timeout-ms 120000
