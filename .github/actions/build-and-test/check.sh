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

details=$(grep -iE -C 5 '(^|[[:space:]*:])(fail|error|exception|timeout|invalid|unexpected)' "$log" || tail -n 40 "$log")
details=${details:0:12000}
details=${details//%/%25}
details=${details//$'\r'/%0D}
details=${details//$'\n'/%0A}
printf '::error title=%s::%s\n' "$title" "$details"
exit "$status"
