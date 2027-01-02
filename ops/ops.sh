#!/bin/sh
# ops.sh TREE...: time ops.icn with each tree's Unicon, three times in turns
# NAMES: the operations to time, all of them if not set
here=$(cd "$(dirname "$0")" && pwd); x=; [ -n "${MSYSTEM:-}" ] && x=.exe
limit=; command -v timeout >/dev/null && limit="timeout 300"
grep -m1 "model name" /proc/cpuinfo
for t in "$@"; do grep -h "ac_cv_tls=" $t/config.log; done
for r in 1 2 3; do for t in "$@"; do
   b=$(cd $t && pwd); d=ops.$t; mkdir -p $d
   [ -f $d/ops$x ] || (cd $d && cp $here/ops.icn . && PATH=$b/bin:$PATH unicon -s -o ops$x ops.icn) || exit 1
   echo "== $t run $r"
   (cd $d && PATH=$b/bin:$PATH $limit $b/bin/iconx$x ./ops$x -self "$([ -n "$x" ] && cygpath -w $PWD/ops$x || echo ./ops)" "" $NAMES < /dev/null) | tr -d '\r'
done; done
