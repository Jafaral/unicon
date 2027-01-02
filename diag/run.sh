# run.sh: run each kind for at most 90 s, and show what it waits for
cd "$(dirname "$0")"; PATH=$PWD/../bin:$PATH; unicon -s post.icn -o post; unicon -s ../tests/posix/msgearly.icn -o msgearly
p=6200
try() {
   echo "=== $*"; "$@" > log.$p 2>&1 & id=$!
   i=0
   while kill -0 $id 2>/dev/null && [ $i -lt 90 ]; do
      sleep 1; i=$((i+1))
      if [ $i = 15 ]; then
         echo "--- after 15 s"; tail -4 log.$p; netstat 2>&1 | grep -E "$p|539[78]|Recv"
         Debugger --save-report $PWD/rep.$p --team $id >/dev/null 2>&1
         grep -E "thread |^	*0x|\+ 0x" rep.$p 2>/dev/null | cut -c1-150 | head -60
      fi
   done
   kill -9 $id 2>/dev/null; echo "--- ended after $i s"; tail -14 log.$p; p=$((p+1))
}
for k in url tcp; do for s in 100000 1000 100000; do try ./post $k $p $s; done; done
for k in 1 2 3; do try ./msgearly; done
