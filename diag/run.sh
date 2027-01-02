cd "$(dirname "$0")"; PATH=$PWD/../bin:$PATH; gcc -O1 -o earlyc early.c -lnetwork || exit 1
p=6300
for m in 0 0 0 0 1 1 1 1; do p=$((p+1)); echo "=== C, mode $m"; timeout 60 ./earlyc $p 2000 $m; done
unicon -s ../tests/posix/msgearly.icn -o msgearly
for k in 1 2 3 4 5; do echo "=== msgearly"; timeout 25 ./msgearly > log.$k 2>&1; echo "exit $?"; tail -5 log.$k; done
