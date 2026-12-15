#!/bin/bash
# Build shogosrv-linux: the lifted Shogo dedicated server on win32hle,
# x86-64 Linux, headless (no SDL, no i386 libraries). Needs only gcc + make-free
# bash. Lift first on Windows (see ../CMakeLists.txt, target shogosrv):
#   py -3 tools/rebase.py && py -3 tools/catalog.py &&
#   py -3 run_lift.py ShogoSrv.exe server.dll CSHELL.DLL CRES.DLL OBJECT.LTO SRES.DLL --dispatch-suffix _server
#
#   linux/build.sh [OUT]       # OUT defaults to ~/shogo-linux
# Env: CC (gcc), JOBS (nproc), OPT (-O1 for the lifted C), MEM_BASE (0x100000000000ull).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
PCRECOMP=${PCRECOMP:-$(cd "$ROOT/../pcrecomp" && pwd)}
OUT=${1:-$HOME/shogo-linux}
CC=${CC:-gcc}
JOBS=${JOBS:-$(nproc)}
OPT=${OPT:--O1}
MEM_BASE=${MEM_BASE:-0x100000000000ull}
HLE=$PCRECOMP/runtime/win32hle
GEN=$ROOT/src/recomp/gen
OBJ=$OUT/obj
mkdir -p "$OBJ/gen" "$OBJ/hle"

DEFS="-DRECOMP_MEM_BASE=$MEM_BASE -DRECOMP_LOCAL_REGS -DRECOMP_RETADDR=0u"
INC="-I$PCRECOMP/runtime/recomp32 -I$HLE -I$GEN -I$HERE/sdlstub"
export CC OPT DEFS INC OBJ

# win32hle, minus what draws, plays or needs SDL (the server does none of it).
HLE_SRC="advapi32 gdi32 gdidc guest_mem hle_path host_lite kernel32 kernel32_crt kernel32_ext
         lz32 module ole32 pe_loader storage user32 winmm wsock32"

compile() {  # src obj extra-flags
  local src=$1 obj=$2; shift 2
  if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
    $CC $OPT -g0 -w -fno-strict-aliasing $DEFS $INC "$@" -c "$src" -o "$obj" || { echo "FAILED: $src" >&2; return 1; }
  fi
}
export -f compile

echo "== win32hle (headless subset)"
for f in $HLE_SRC; do echo "$HLE/$f.c $OBJ/hle/$f.o"; done |
  xargs -P "$JOBS" -n 2 bash -c 'compile "$0" "$1" -O1'

echo "== host"
compile "$HERE/shogosrv_linux.c" "$OBJ/shogosrv_linux.o" -O1 -Wall -Wno-unused-function
compile "$HERE/hle_shogo_extra.c" "$OBJ/hle_shogo_extra.o" -O1 -Wall -Wno-unused-function

echo "== lifted modules ($(ls $GEN/{ShogoSrv,server,CSHELL,CRES,OBJECT,SRES}/*.c | wc -l) files, $JOBS jobs)"
for m in ShogoSrv server CSHELL CRES OBJECT SRES; do
  for f in "$GEN/$m"/*.c; do echo "$f $OBJ/gen/${m}_$(basename "${f%.c}").o"; done
done | xargs -P "$JOBS" -n 2 bash -c 'compile "$0" "$1"'
compile "$GEN/recomp_dispatch_server.c" "$OBJ/gen/recomp_dispatch_server.o"

echo "== link"
$CC -o "$OUT/shogosrv-linux" "$OBJ/shogosrv_linux.o" "$OBJ/hle_shogo_extra.o" "$OBJ"/hle/*.o "$OBJ"/gen/*.o -lpthread -lm
ls -la "$OUT/shogosrv-linux"
