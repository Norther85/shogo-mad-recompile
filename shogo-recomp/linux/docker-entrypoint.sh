#!/bin/bash
# Lay out /srv the way shogosrv-linux expects (as stage.sh does), then run it.
#   /srv/game     symlinks to every file of /game, plus a real ShogoSrv.cfg
#                 (the server saves its settings into it)
#   /srv/rebased  the relocated modules, from /rebased
#   /srv/root     the guest's C:
# Arguments are passed to shogosrv-linux (e.g. -v, or -- -config other.cfg).
set -euo pipefail
[ -f /game/SHOGO.REZ ] || { echo "mount your Shogo 2.2 folder at /game (SHOGO.REZ not found)" >&2; exit 64; }
for m in ShogoSrv.exe server.dll CSHELL.DLL CRES.DLL OBJECT.LTO SRES.DLL; do
  [ -f "/rebased/$m" ] || { echo "mount shogo-recomp/work/rebased at /rebased ($m not found)" >&2; exit 64; }
done
mkdir -p /srv/game /srv/rebased /srv/root
for f in /game/*; do
  b=$(basename "$f")
  [ "$b" = ShogoSrv.cfg ] && continue
  [ -e "/srv/game/$b" ] || ln -s "$f" "/srv/game/$b"
done
if [ -f /config/ShogoSrv.cfg ]; then cp /config/ShogoSrv.cfg /srv/game/ShogoSrv.cfg
elif [ ! -f /srv/game/ShogoSrv.cfg ]; then cp /opt/shogo/ShogoSrv.cfg /srv/game/ShogoSrv.cfg; fi
cp -f /rebased/ShogoSrv.exe /rebased/server.dll /rebased/CSHELL.DLL /rebased/CRES.DLL \
      /rebased/OBJECT.LTO /rebased/SRES.DLL /srv/rebased/
cd /srv
exec /opt/shogo/shogosrv-linux "$@"
