#!/bin/sh
#
# test.sh DIR: run the test suite in the built source tree DIR, and print
# the results and what failed.
cd "$1" || exit 1
${MAKE:-make} Test > test.log 2>&1
grep -A40 '^Test Suite' test.log | tail -45
for d in $(find tests -name '*.diff' -size +0c 2>/dev/null | head -12); do
   echo "== $d"
   head -40 "$d"
done
grep -q 'Result: PASS' test.log
