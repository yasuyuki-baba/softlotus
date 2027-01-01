#!/usr/bin/env bash
# Surface the failing check in the Actions summary, even when the final
# lines of a validator log only list successful tests or build commands.
set -euo pipefail
title=$1
shift
log=$(mktemp)
trap 'rm -f "$log"' EXIT
if "$@" 2>&1 | tee "$log"; then
  exit 0
else
  status=$?
fi

# Actions truncates check annotations to 4 KiB. A single Xcode invocation
# can be much longer, so put file/line diagnostics before any context.
diagnostics=$(grep -iE '(^|[[:space:]])((fatal )?error:|undefined symbols|ld: (error:|symbol|library|framework)|CMake Error|::error)' "$log" | cut -c1-420 | sed -n '1,12p' || true)
context=$( { grep -iE -C 3 '(^|[[:space:]*:])(fail|error|exception|timeout|invalid|unexpected)' "$log" || tail -n 40 "$log"; } | cut -c1-260)
details=$(printf '%s\n%s' "$diagnostics" "$context")
details=${details:0:4000}
details=${details//%/%25}
details=${details//$'\r'/%0D}
details=${details//$'\n'/%0A}
printf '::error title=%s::%s\n' "$title" "$details"
exit "$status"
