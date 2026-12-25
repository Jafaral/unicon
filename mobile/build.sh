#!/bin/sh
#  Build what unicon needs to make programs for another system, a target
#  such as web pages.  configure --enable-<target>[=tools] selects it, and
#  make runs this at the top of the build directory.
#
#     build.sh check target tools
#     build.sh source target ...
#     build.sh target tools [configure options ...]
#
#  tools is the directory that mobile/<target>/tools.sh made: compilers
#  and libraries, which one directory holds for any number of builds.
#  The first form, for configure, fails with a message when something is
#  missing there.  The second prepares the source tree for the targets
#  named.  The third builds the target into targets/<target>, which is
#  installed as it is; its work files are in targets/build/<target>.
#
#  mobile/<target>/target.sh is read by this script and defines
#
#     target_check   tools: whether the target can be built
#     target_build   build it, with these set, all full paths:
#                    SRC     the source tree
#                    NATIVE  the build directory of this machine's Unicon
#                    TOOLS   the directory with the tools
#                    WORK    the directory for work files, the current one
#                    OUT     the directory for the results
#                    OPTIONS configure options that the target has in
#                            common with this machine's Unicon
#
#  and calls libunicon and has_libraries, below, for the run-time system.

set -e

HERE=`cd "\`dirname "$0"\`" && pwd`
NATIVE=`pwd`

fail() {
   echo "$@" >&2
   exit 1
}

#
# libunicon directory option ...
#
# Configure a build directory for another system with the options, unless
# it is configured with them already, and make libunicon there with the
# tools of this machine's Unicon.  After a change of the options, of
# configure or of the target's tools it begins with an empty directory.
# The results are rt/lib/libunicon.a,
# rt/lib/libunicon.libs, the libraries a program adds after it, and
# rt/include/unicon.h.
#
libunicon() {
   dir=$1
   shift
   for o in "$@" $OPTIONS
   do
      echo "$o"
   done > "$dir.options"
   if test ! -f "$dir/options" ||
      test "$SRC/configure" -nt "$dir/options" ||
      test "$TOOLS/tools" -nt "$dir/options" ||
      test "$TOOLS/version" -nt "$dir/options" ||
      ! cmp -s "$dir.options" "$dir/options"; then
      echo "Configuring libunicon in $dir"
      rm -rf "${dir:?}"
      mkdir -p "$dir"
      # --build: a program for the target may start here, in a simulator,
      # and is not to be taken for one of this machine
      (cd "$dir" && "$SRC/configure" --enable-libunicon \
         --build="`sh "$SRC/config.guess"`" \
         --with-native-unicon="$NATIVE" "$@" $OPTIONS \
         > configure.out 2>&1) ||
         { tail -5 "$dir/configure.out" >&2
           fail "$TARGET: configure failed, see $dir/configure.out"; }
      cp "$dir.options" "$dir/options"
   fi
   rm -f "$dir.options"
   # a source tree without git brings its version with it
   if test ! -d "$SRC/.git" && test -f "$SRC/src/h/revision.h"; then
      cmp -s "$SRC/src/h/revision.h" "$dir/src/h/revision.h" ||
         cp "$SRC/src/h/revision.h" "$dir/src/h/revision.h"
   fi
   echo "Making libunicon in $dir"
   (cd "$dir" && ${MAKE:-make} > make.out 2>&1) ||
      { grep -i "error" "$dir/make.out" | head -5 >&2
        fail "$TARGET: make failed, see $dir/make.out"; }
}

#
# has_libraries directory library ...
#
# Fail when libunicon was made there without one of the libraries: configure
# goes on without those that it cannot use.
#
has_libraries() {
   dir=$1
   shift
   for l in "$@"
   do
      case " `cat "$dir/rt/lib/libunicon.libs"` " in
         *" -l$l "*) ;;
         *) # look again the next time
            rm -f "$dir/options"
            fail "$TARGET: libunicon has no $l, see $dir/configure.out
   mobile/$TARGET/tools.sh builds the libraries: run it again" ;;
      esac
   done
}

#
# licenses
#
# Write the licenses of what every target gives a program: Unicon's, and
# those that tools.sh kept.  license title [file] writes one, from standard
# input without a file.
#
licenses() {
   license "Unicon (without GDBM, which is not in this program)" \
      "$HERE/../COPYING"
   for f in "$TOOLS"/licenses/*
   do
      license "`basename "$f"`" "$f"
   done
}

font_licenses() {
   license "Nimbus Sans, Roman and Mono" "$SRC/dat/fonts/readme.txt"
   license "Source Code Pro" <<EOF
The font has the SIL Open Font License, Version 1.1, and its own
copyright notice in it: https://scripts.sil.org/OFL
EOF
}

license() {
   echo "$1"
   echo "============================"
   echo
   shift
   cat "$@"
   echo
}

#
# Copy a source tree that is its own build directory, less what was built
# there, to targets/build/source: configure needs a clean one to build
# somewhere else.  A file is copied again when it has changed, and removed
# there when it is gone here.
#
source_copy() {
   copy=$NATIVE/targets/build/source
   LC_ALL=C
   export LC_ALL
   mkdir -p "$copy"
   (cd "$NATIVE" &&
    find src config uni/icall dat/fonts mobile -type f \
       ! -name '*.o' ! -name '*.obj' ! -name '*.a' ! -name '*.d' \
       ! -name '*.exe' ! -name '*.gch' ! -name '*.pch' ! -name '*.tmp' \
       ! -path 'src/runtime/*.c' ! -path 'src/libunicon/x*.c' \
       ! -path 'src/libunicon/pic/*' ! -name auto.h ! -name gdbm.h \
       ! -name ccomp_param.h ! -name rt.db ! -name '*[!a-zA-Z0-9_./+-]*' &&
    ls COPYING configure Makefile.in Makedefs.in Makedefs.uni.in config.guess \
       config.sub install-sh shtool) | sort > "$copy.new"
   if test -f "$copy.list"; then
      comm -23 "$copy.list" "$copy.new" |
      while read -r f
      do
         rm -f "$copy/$f"
      done
   fi
   while read -r f
   do
      if test ! -f "$copy/$f" || test "$NATIVE/$f" -nt "$copy/$f"; then
         d=`dirname "$copy/$f"`
         test -d "$d" || mkdir -p "$d"
         cmp -s "$NATIVE/$f" "$copy/$f" || cp "$NATIVE/$f" "$copy/$f"
      fi
   done < "$copy.new"
   mv "$copy.new" "$copy.list"
   # configure looks through these for directories to build
   (cd "$copy" && mkdir -p ipl uni plugins doc tests)
}

in_source() {
   test "$NATIVE" = "`cd "$HERE/.." && pwd`"
}

case $1 in
   check)
      TARGET=$2
      . "$HERE/$2/target.sh"
      case $3 in
         *[[:space:]]*)
            fail "$2: configure cannot use tools in a directory with a space in its name: $3" ;;
      esac
      target_check "$3"
      exit ;;
   source)
      if in_source; then source_copy; fi
      exit ;;
esac

# make -n runs this as it does any recipe that makes something with make
case ${MAKEFLAGS%% *} in
   -*|*=*) ;;
   *n*) echo "$0 $*"
        exit ;;
esac

TARGET=$1
TOOLS=$2
shift 2
OPTIONS=$*
if in_source; then
   SRC=$NATIVE/targets/build/source
else
   SRC=`cd "$HERE/.." && pwd`
fi
OUT=$NATIVE/targets/$TARGET
WORK=$NATIVE/targets/build/$TARGET
mkdir -p "$OUT" "$WORK"

# These are for this machine's compiler.  Of make's own, the jobs are
# passed on and the variables of its command line are not: they come after
# "--", or, in make 3.81, alone.
unset CC CXX CPP AR RANLIB CFLAGS CXXFLAGS CPPFLAGS LDFLAGS LIBS PKG_CONFIG_PATH
MAKEFLAGS=`echo "$MAKEFLAGS" |
   sed -e 's/ -- .*//' -e 's/^[A-Za-z_][A-Za-z_0-9]*=.*//'`
export MAKEFLAGS

. "$HERE/$TARGET/target.sh"
target_check "$TOOLS"
TOOLS=`cd "$TOOLS" && pwd -P`
cd "$WORK"
target_build
