#!/bin/bash
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$root/build"
includes=()
if [ -n "${SDK:-}" ]; then includes=(-idirafter "$SDK/usr/include"); fi
cc "${includes[@]}" -D_POSIX_C_SOURCE=200809L -std=c11 -Wall -Wextra -Wno-misleading-indentation -Werror -I"$root/src" \
  -I"$root/third_party/cjson" "$root/tests/tunarr/tunarr_test.c" \
  "$root/third_party/cjson/cJSON.c" -lm -o "$root/build/tunarr_test"
"$root/build/tunarr_test" "$@"
