#!/bin/sh
#
# run.sh OLD NEW OUT [ROUNDS]
#
# Time the programs in the file "programs" with two builds of Unicon.  OLD
# and NEW are their source trees, and OUT a directory for the results:
# OUT/raw.txt has every run, OUT/summary.txt a line for each program.
#
# Each program is translated by each Unicon.  The two then take turns,
# ROUNDS times (default 5), and the one that goes first changes each round.
# A program counts only if both give the same output and exit with 0.  One
# that tm has to stop is not run again.
#
# POSIX sh and awk.

set -u
here=$(cd "$(dirname "$0")" && pwd)
old=$(cd "$1" && pwd) || exit 1
new=$(cd "$2" && pwd) || exit 1
mkdir -p "$3" && out=$(cd "$3" && pwd) || exit 1
rounds=${4:-5}

case $(uname -s) in
MINGW*|MSYS*) exe=.exe; x=.exe; libs=-lpsapi; null=NUL;;
*) exe=; x=.x; libs=; null=/dev/null;;
esac

cpu=
case $(uname -s) in
Darwin|FreeBSD)
   cpu=$(sysctl -n machdep.cpu.brand_string 2>/dev/null || sysctl -n hw.model);;
Haiku) cpu=$(sysinfo -cpu 2>/dev/null | sed -n '1,2p' | tr '\n' ' ');;
*)
   cpu=$(sed -n 's/^model name[^:]*: *//p' /proc/cpuinfo 2>/dev/null | head -1)
   if [ -z "$cpu" ]; then
      cpu=$(lscpu 2>/dev/null | sed -n 's/^Model name: *//p' | head -1)
   fi
   if [ -z "$cpu" ]; then
      cpu=$(sed -n 's/^CPU part[^:]*: */part /p' /proc/cpuinfo 2>/dev/null | head -1)
   fi;;
esac

work=$out/work
for v in old new; do
   rm -rf "$work/$v"
   mkdir -p "$work/$v"
   cp "$here"/bench/* "$work/$v/"
done
${CC:-cc} -O2 -o "$work/tm$exe" "$here/tm.c" $libs || exit 1

{
   echo "system $(uname -s) $(uname -r) $(uname -m)"
   echo "processor ${cpu:-unknown}"
   echo "compiler $(${CC:-cc} --version 2>/dev/null | head -1)"
   echo "old $("$old/bin/unicon" -version 2>&1 | head -1)"
   echo "new $("$new/bin/unicon" -version 2>&1 | head -1)"
} | tr -d '\r' | tee "$out/raw.txt"

# one VERSION ROUND PROGRAM INPUT ARGS: run it once.  A translated program
# on Windows is an .exe with its own iconx in it.
one() {
   if [ $x = .exe ]; then
      set -- "$@" "$work/$1/$3.exe"
   elif [ "$1" = old ]; then
      set -- "$@" "$old/bin/iconx" "./$3.x"
   else
      set -- "$@" "$new/bin/iconx" "./$3.x"
   fi
   (cd "$work/$1" &&
      "$work/tm$exe" "${4:-$null}" "$3.out" "$6" ${7:+"$7"} $5) |
      tr -d '\r' | sed "s/^/run $3 $1 $2 /" | tee -a "$out/raw.txt"
}

sed -e '/^#/d' -e '/^ *$/d' "$here/programs" > "$work/list"
while IFS='|' read -r p input args <&3; do
   for v in old new; do
      if [ $v = old ]; then tree=$old; else tree=$new; fi
      (cd "$work/$v" &&
         "$tree/bin/unicon" -s -DMAIN -o "$p$x" "$p.icn" </dev/null 2>&1) ||
         echo "untranslated $p $v" >> "$out/raw.txt"
   done
   r=1
   while [ $r -le "$rounds" ] && ! grep -q "^run $p .* 999\$" "$out/raw.txt"; do
      if [ $((r % 2)) = 1 ]; then order="old new"; else order="new old"; fi
      for v in $order; do
         one $v $r "$p" "${input:-}" "${args:-}"
      done
      r=$((r + 1))
   done
   if ! cmp -s "$work/old/$p.out" "$work/new/$p.out"; then
      echo "different $p" >> "$out/raw.txt"
   fi
done 3< "$work/list"

awk -f "$here/summary.awk" "$out/raw.txt" | tee "$out/summary.txt"
