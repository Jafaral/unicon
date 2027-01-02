#!/bin/sh
# steps.sh TREE configure options...: build TREE with the branch's patch, then
# iconx again with each change; the bin directories are kept as branch,
# coexpr, writes and writes4k (text_write() from 4 KB on)
set -e
t=$1; shift
here=$(cd "$(dirname "$0")/.." && pwd); p=$here/patches
keep() { mkdir -p $here/$1; cp -R bin $here/$1/; cp config.log $here/$1/; }
cd $t
git apply $p/windows-improvements.patch
./configure "$@"
make -j4
keep branch
next() { make -C src/runtime pgo-clean; make -j4 -C src/runtime interp_all; keep $1; }
git apply $p/coexpr-semaphores.patch; next coexpr
if [ -z "${MSYSTEM:-}" ]; then
   # reuse the stacks of collected co-expressions, as on Windows
   sed 's/^#if NT && defined(NativeCoswitch)/#if defined(NativeCoswitch)/' src/runtime/ralc.r > r.tmp && cat r.tmp > src/runtime/ralc.r
   sed 's/^#if NT && defined(NativeCoswitch)/#if defined(NativeCoswitch)/' src/runtime/rmemmgt.r > r.tmp && cat r.tmp > src/runtime/rmemmgt.r
   next stacks
   exit 0
fi
git apply $p/long-writes.patch; next writes
sed -i 's/^#define MinTextBlock 16384/#define MinTextBlock 4096/' src/runtime/rsys.r
next writes4k
