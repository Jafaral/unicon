#!/bin/sh
# DIAGNOSTIC: macdiag.icn with each way to draw of rglcore.ri
cd "$(dirname "$0")" || exit 1
unicon -s macdiag.icn || exit 1
echo "== 0 as it is"; U3DIAG=0 ./macdiag
i=1
for t in "finish around each draw" "drawn twice" "no blending" \
   "no depth test" "fragments all white" "fragments show the normal, K is right" \
   "fragments show the material" "fragments show the light" \
   "fragments show the texture" "flush before each draw" \
   "a call for each triangle" "instanced"; do
   echo "== $i $t"; U3DIAG=$i ./macdiag short
   i=$((i + 1))
done
echo "== 20 pixels each draw sets, errors, is the program valid"
U3DIAG=20 ./macdiag short 2>&1 | cut -c1-600
rm -f macdiag
