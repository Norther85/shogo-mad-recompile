#!/bin/bash
# Lay out a runnable server directory next to the built binary:
#   OUT/game     a real directory of symlinks to each file of your Shogo 2.2
#                install, so the reads go there but anything the server
#                writes (its .cfg, logs) stays on this side
#   OUT/rebased  the six relocated modules tools/rebase.py wrote
#   OUT/root     the guest's C: (made on first run)
#   linux/stage.sh GAME_DIR REBASED_DIR [OUT]
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
GAME=$(cd "$1" && pwd)
REB=$(cd "$2" && pwd)
OUT=${3:-$HOME/shogo-linux}
mkdir -p "$OUT/rebased"
[ -L "$OUT/game" ] && rm "$OUT/game"
mkdir -p "$OUT/game"
for f in "$GAME"/*; do
  b=$(basename "$f")
  [ -e "$OUT/game/$b" ] || [ -L "$OUT/game/$b" ] || ln -s "$f" "$OUT/game/$b"
done
# The server config: ours, a real file (ShogoSrv saves its settings into it).
if [ -L "$OUT/game/ShogoSrv.cfg" ] || [ ! -e "$OUT/game/ShogoSrv.cfg" ]; then
  rm -f "$OUT/game/ShogoSrv.cfg"
  cp "$HERE/ShogoSrv.cfg" "$OUT/game/ShogoSrv.cfg"
fi
for m in ShogoSrv.exe server.dll CSHELL.DLL CRES.DLL OBJECT.LTO SRES.DLL; do
  cp -f "$REB/$m" "$OUT/rebased/$m"
done
