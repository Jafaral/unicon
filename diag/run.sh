# run.sh: run each kind for at most 100 s, and show what it waits for
cd "$(dirname "$0")"; PATH=$PWD/../bin:$PATH; unicon -s early.icn -o early
p=6100
for k in url header tcp url tcp; do
   p=$((p+1)); echo "=== $k"; ./early $k $p > log.$p 2>&1 & id=$!
   i=0
   while kill -0 $id 2>/dev/null && [ $i -lt 100 ]; do
      sleep 1; i=$((i+1))
      if [ $i = 20 ]; then
         echo "--- after 20 s"; tail -4 log.$p; netstat 2>&1 | grep -E "$p|Recv"
         Debugger --save-report $PWD/rep.$p --team $id >/dev/null 2>&1
         grep -E "thread |^ *0x|[a-z_]+\(|\+ 0x" rep.$p 2>/dev/null | head -90
      fi
   done
   kill -9 $id 2>/dev/null; echo "--- ended after $i s"; tail -12 log.$p
done
