#!/bin/bash
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$root/build"
includes=()
if [ -n "${SDK:-}" ]; then includes=(-idirafter "$SDK/usr/include"); fi
cc "${includes[@]}" -D_GNU_SOURCE -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation -Werror \
  -I"$root/src" -I"$root/third_party/cjson" -I"$root/third_party/yxml" \
  "$root/tests/xmltv/xmltv_test.c" "$root/src/core/xmltv_guide.c" "$root/third_party/yxml/yxml.c" \
  "$root/third_party/cjson/cJSON.c" -pthread -lm -lz -o "$root/build/xmltv_test"
"$root/build/xmltv_test"
