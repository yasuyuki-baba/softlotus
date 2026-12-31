#!/usr/bin/env bash
set -euo pipefail
: "${APPLE_SIGNING_P12_BASE64:?Set APPLE_SIGNING_P12_BASE64 in the macos-signing environment}"
: "${APPLE_SIGNING_P12_PASSWORD:?Set APPLE_SIGNING_P12_PASSWORD in the macos-signing environment}"
[[ "$APPLE_TEAM_ID" =~ ^[A-Z0-9]{10}$ ]]
umask 077
work=$(mktemp -d "$RUNNER_TEMP/softlotus-signing.XXXXXX")
keychain="$work/signing.keychain-db"
keychain_password=$(openssl rand -hex 32)
echo "::add-mask::$keychain_password"
keychain_in_search_list=false
cleanup() {
  if "$keychain_in_search_list"; then
    security list-keychains -d user -s "$@" || echo "::warning::Could not restore the original user keychain search list"
  fi
  security delete-keychain "$keychain" >/dev/null 2>&1 || true
  rm -rf "$work"
}
trap 'cleanup "$@"' EXIT
original_keychains=$(security list-keychains -d user)
set --
while IFS= read -r line; do
  if [[ "$line" =~ \"(.*)\" ]]; then
    set -- "$@" "${BASH_REMATCH[1]}"
  fi
done <<< "$original_keychains"
printf '%s' "$APPLE_SIGNING_P12_BASE64" | base64 -D > "$work/signing.p12"
unset APPLE_SIGNING_P12_BASE64
security create-keychain -p "$keychain_password" "$keychain"
security set-keychain-settings -lut 3600 "$keychain"
security unlock-keychain -p "$keychain_password" "$keychain"
curl --proto '=https' --fail --silent --show-error --max-time 30 \
  https://www.apple.com/certificateauthority/DeveloperIDG2CA.cer -o "$work/DeveloperIDG2CA.cer"
(cd "$work" && printf '%s  %s\n' \
  f16cd3c54c7f83cea4bf1a3e6a0819c8aaa8e4a1528fd144715f350643d2df3a \
  DeveloperIDG2CA.cer | shasum -a 256 -c -)
security import "$work/DeveloperIDG2CA.cer" -k "$keychain" >/dev/null
security import "$work/signing.p12" -k "$keychain" -P "$APPLE_SIGNING_P12_PASSWORD" \
  -T /usr/bin/codesign -T /usr/bin/productbuild >/dev/null
unset APPLE_SIGNING_P12_PASSWORD
rm -f "$work/signing.p12"
security set-key-partition-list -S apple-tool:,apple: -s -k "$keychain_password" "$keychain" >/dev/null
# Keep the explicit identity and keychain, but also register the keychain for macOS signing services.
keychain_in_search_list=true
security list-keychains -d user -s "$keychain" "$@"
application=$(security find-identity -v -p codesigning "$keychain" |
  awk -v team="$APPLE_TEAM_ID" 'index($0, "\"Developer ID Application: ") && index($0, "(" team ")\"") {print $2}')
installer=$(security find-identity -v "$keychain" |
  awk -F'"' -v team="$APPLE_TEAM_ID" '$2 ~ /^Developer ID Installer: / && index($2, "(" team ")") {print $2}')
[[ "$application" =~ ^[A-F0-9]{40}$ && -n "$installer" && "$installer" != *$'\n'* ]]
# Check private-key access independently of bundle layout and Apple's timestamp service.
printf 'int main(void) { return 0; }\n' > "$work/probe.c"
xcrun clang "$work/probe.c" -o "$work/signing-probe"
if ! codesign --force --timestamp=none --options runtime --keychain "$keychain" \
  --sign "$application" "$work/signing-probe"; then
  echo "::error::Developer ID Application was found by security find-identity, but codesign could not sign a probe with its private key."
  exit 1
fi
codesign --verify --strict "$work/signing-probe"
bash SoftLotus/scripts/package-release.sh macOS "$keychain" "$application" "$installer"
