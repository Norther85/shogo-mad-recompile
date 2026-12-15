#!/bin/bash
# Dev loop from WSL against this Windows checkout: build, stage, then run
# shogosrv-linux with whatever arguments follow.
#   wsl bash linux/dev.sh [--no-build] [shogosrv-linux args...]
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
WS=$(cd "$ROOT/../.." && pwd)
OUT=${OUT:-$HOME/shogo-linux}
if [ "${1:-}" = --no-build ]; then shift; else
  bash "$HERE/build.sh" "$OUT" 2>&1 | grep -v "^== " | tail -15
  [ -x "$OUT/shogosrv-linux" ] || exit 1
fi
bash "$HERE/stage.sh" "$WS/game" "$ROOT/work/rebased" "$OUT" > /dev/null
cd "$OUT" && exec ./shogosrv-linux "$@"
