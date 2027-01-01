#!/bin/sh
#
# build.sh DIR: build the Unicon source tree DIR.  CC and CXX choose the
# compilers and MAKE the make program.  Graphics is left out, since the
# programs draw nothing and it takes most of the build.  OPTS has more
# options for configure.

set -e
cd "$1"
set -- --disable-graphics
if [ -n "${CC:-}" ]; then
   case $CC in
   gcc) cxx=g++;;
   clang) cxx=clang++;;
   *) cxx=c++;;
   esac
   set -- "$@" CC="$CC" CXX="${CXX:-$cxx}"
fi
sh ./configure "$@" ${OPTS:-} </dev/null
n=$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null || echo 2)
${MAKE:-make} -j"$n"
grep -E 'CFLAGS|^CC' Makedefs || true
