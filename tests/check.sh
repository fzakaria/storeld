#!/bin/sh
# Compare a console transcript against an .expect file.
#
#   check.sh <transcript> <expectations>
#
# Every plain line of the expectations must appear in the transcript,
# and no line that starts with "!" may.
set -eu
transcript=$1
expectations=$2
status=0

while IFS= read -r line; do
  case "$line" in
  "" | "#"*) continue ;;
  esac

  # A forbidden string.
  if [ "${line#!}" != "$line" ]; then
    if grep -qF -- "${line#!}" "$transcript"; then
      echo "FAIL: found forbidden: ${line#!}"
      status=1
    fi
    continue
  fi

  # A required string.
  if ! grep -qF -- "$line" "$transcript"; then
    echo "FAIL: missing: $line"
    status=1
  fi
done <"$expectations"

exit $status
