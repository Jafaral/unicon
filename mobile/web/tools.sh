#!/bin/sh
#  Install the tools that configure --enable-web needs: Emscripten, which
#  compiles C for web pages, and SDL3, FreeType, HarfBuzz, libjpeg-turbo,
#  libpng, Opus and zlib built with it.  They are downloaded once, into one
#  directory of about 2 GB that any number of Unicon builds share; its name
#  has no spaces.
#
#     tools.sh [directory]          (default ~/.unicon/web)
#
#  Needs curl, tar, Python 3, CMake, and Ninja or make.  After an
#  interruption, or when a version has changed, run it again: it does what
#  is left to do.
#
#  Environment:
#     JOBS           parallel jobs (default: the number of processors)

set -e

EMSCRIPTEN=7.0.5

. "`dirname "$0"`/../libraries.sh"

DIR=${1:-$HOME/.unicon/web}
mkdir -p "$DIR/build"
DIR=`cd "$DIR" && pwd -P`
plain_path "$DIR"
test ! -f "$DIR/version" || test "`cat "$DIR/version"`" = $EMSCRIPTEN ||
   fail "$DIR has the tools for Emscripten `cat "$DIR/version"`, and this Unicon needs $EMSCRIPTEN: name another directory, or remove that one"

need curl tar gzip python3 cmake
command -v ninja > /dev/null || need make

fetch_source emsdk $EMSCRIPTEN \
   919b7bfd409fcf53f1f438c94b6247b3331c33c0e92e51f8000d1bbe9441795f \
   https://github.com/emscripten-core/emsdk/archive/refs/tags/$EMSCRIPTEN.tar.gz
if test ! -f "$DIR/emsdk/.emscripten"; then
   echo "Installing Emscripten $EMSCRIPTEN"
   if test ! -d "$DIR/emsdk"; then
      rm -rf "${DIR:?}/emsdk.new"
      cp -R "$SOURCE" "$DIR/emsdk.new"
      mv "$DIR/emsdk.new" "$DIR/emsdk"
   fi
   (cd "$DIR/emsdk" && ./emsdk install $EMSCRIPTEN &&
    ./emsdk activate $EMSCRIPTEN) > "$DIR/build/emsdk.log" 2>&1 ||
      fail "the installation failed, see $DIR/build/emsdk.log"
fi
EM_CONFIG=$DIR/emsdk/.emscripten
PATH=$DIR/emsdk/upstream/emscripten:$PATH
export EM_CONFIG PATH

# 64-bit pointers, as libunicon has, and WebAssembly's own longjmp()
CFLAGS="-m64 -sSUPPORT_LONGJMP=wasm"
CXXFLAGS=$CFLAGS
LDFLAGS=$CFLAGS
export CFLAGS CXXFLAGS LDFLAGS

CMAKE="emcmake cmake"
COMPILER="Emscripten $EMSCRIPTEN"
build_library "$DIR" zlib -DCMAKE_SIZEOF_VOID_P=8 -DBUILD_SHARED_LIBS=OFF \
   -DZLIB_BUILD_EXAMPLES=OFF
# zlib also makes a shared library, which a page could not load
rm -f "$DIR"/lib/libz.so*
build_libraries "$DIR" -DCMAKE_SIZEOF_VOID_P=8 -DWITH_SIMD=OFF \
   -DZLIB_LIBRARY="$DIR/lib/libz.a" -DZLIB_INCLUDE_DIR="$DIR/include"

# what a page has to have with it
keep_license "$DIR" zlib LICENSE
keep_licenses "$DIR"
(cd "$DIR/emsdk/upstream/emscripten" &&
 cat LICENSE system/lib/libc/musl/COPYRIGHT) > "$DIR/licenses/Emscripten"

echo $EMSCRIPTEN > "$DIR/version"
echo "The tools are in $DIR.  Configure Unicon with"
if test "$DIR" = "$HOME/.unicon/web"; then
   echo "   --enable-web"
else
   echo "   --enable-web=$DIR"
fi
