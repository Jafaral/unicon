cd "$(dirname "$0")"; PATH=$PWD/../bin:$PATH
for t in msgearly msghttp msgpost msgchunk msgnohost msgpop msgsmtp; do
   unicon -s ../tests/posix/$t.icn -o $t
   k=12; [ $t = msgearly ] && k=40
   ok=0; i=0; while [ $i -lt $k ]; do i=$((i+1)); timeout 30 ./$t > log 2>&1; r=$?; if cmp -s log ../tests/posix/stand/$t.std; then ok=$((ok+1)); else echo "$t $i: exit $r"; tail -3 log; fi; [ $((i-ok)) -gt 4 ] && break; done
   echo "=== $t: $ok of $i pass"
done
