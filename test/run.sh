#!/usr/bin/env bash
# Host tests: the wire format (golden bytes shared with MeshCore Open TAK's own tests),
# MeshCore TEAM's text formats, and two pretend radios talking through TeamMap.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$(mktemp -d)
for t in team_wire_test team_compat_test team_setup_test teammap_test; do
  g++ -std=c++17 -Wall -Wextra -Wno-unused-function -I"$HERE/../src" "$HERE/$t.cpp" "$HERE/../src/team/TeamCore.cpp" -o "$OUT/$t"
  "$OUT/$t"
done
