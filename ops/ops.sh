#!/bin/sh
# ops.sh TREE...: time ops.icn with each tree's Unicon, twice in turns
here=$(cd "$(dirname "$0")" && pwd); x=; [ -n "${MSYSTEM:-}" ] && x=.exe
grep -m1 "model name" /proc/cpuinfo
for t in "$@"; do grep -h "ac_cv_tls=" $t/config.log; done
for r in 1 2; do for t in "$@"; do
   b=$(cd $t && pwd); d=ops.$t; mkdir -p $d
   [ -f $d/ops$x ] || (cd $d && cp $here/ops.icn . && PATH=$b/bin:$PATH unicon -s -o ops$x ops.icn) || exit 1
   echo "== $t run $r"
   (cd $d && PATH=$b/bin:$PATH timeout 300 ./ops$x -self "$([ -n "$x" ] && cygpath -w $PWD/ops$x || echo ./ops)" "" < /dev/null) | tr -d '\r'
done; done
