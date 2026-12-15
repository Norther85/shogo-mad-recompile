#!/bin/bash
# Run shogosrv-linux with the import trace and show the calls after a marker,
# quiet ones (locks, heap, TLS) dropped.   trace_tail.sh MARKER [SECONDS] [args...]
MARK=${1:-"SRES.DLL: DllMain"}; SECS=${2:-40}; shift 2 || true
cd ~/shogo-linux || exit 1
HLE_FILETRACE=1 timeout "$SECS" ./shogosrv-linux --trace "$@" > /tmp/trace.txt 2>&1
L=$(grep -n -F "$MARK" /tmp/trace.txt | tail -1 | cut -d: -f1)
echo "trace: $(wc -l < /tmp/trace.txt) lines, marker at ${L:-none}"
tail -n +"${L:-1}" /tmp/trace.txt |
  grep -v -E "CriticalSection|LocalFree|LocalAlloc|HeapAlloc|HeapFree|TlsGetValue|TlsSetValue|GetLastError|SetLastError|Interlocked|HeapSize|HeapReAlloc|GlobalLock|GlobalUnlock|GlobalHandle|GlobalFlags" |
  uniq -c | head -${LINES_OUT:-150}
