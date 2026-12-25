#  libraries.sh: the libraries that graphics and sound need where a
#  target's system has none of them: SDL3, FreeType, HarfBuzz,
#  libjpeg-turbo, libpng and Opus.  A target's tools.sh reads this file and calls
#
#     fetch_source name [version sha256 url]
#
#  which downloads a source archive, checks its SHA-256 sum, and sets
#  SOURCE to the directory with the sources, or
#
#     build_libraries prefix cmake-option ...
#
#  which builds the libraries with CMake and installs them in the prefix,
#  with their build directories in prefix/build.  build_library does it for
#  one, such as zlib where the system has none.  What is there already is
#  not fetched or built again, so after an interruption tools.sh is just
#  run again.  keep_licenses puts the libraries' licenses, which a program
#  has to be given out with, in the directory licenses beside them.
#
#  The sources are kept in ~/.unicon/sources, or $UNICON_SOURCES, for all
#  the targets.  JOBS is the number of parallel jobs, CMAKE the command
#  to configure with where it is not cmake, and COMPILER what names the
#  compiler where the options do not: with another compiler or other
#  options, a library is built again.

SOURCES=${UNICON_SOURCES:-$HOME/.unicon/sources}
case $SOURCES in
   /*) ;;
   *) SOURCES=`pwd`/$SOURCES ;;
esac
JOBS=${JOBS:-`getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2`}

fail() {
   echo "tools.sh: $*" >&2
   exit 1
}

# plain_path directory ...: names that compilers' options can hold
plain_path() {
   for d in "$@"
   do
      case $d in
         *[[:space:]\'\"\`\$\\\;\&]*)
            fail "the name of $d has a space or a quote: use another directory" ;;
      esac
   done
}

# need command ...: each has to be installed
need() {
   for c in "$@"
   do
      command -v "$c" > /dev/null 2>&1 || fail "$c is not installed"
   done
}

sha256() {
   if command -v sha256sum > /dev/null 2>&1; then
      sha256sum < "$1"
   else
      shasum -a 256 < "$1"
   fi | cut -c1-64
}

# download url sha256 file
download() {
   curl -fsSL -o "$3.part" "$1" || fail "cannot download $1"
   test "`sha256 "$3.part"`" = "$2" ||
      fail "$1 is not the file that was expected (SHA-256)"
   mv "$3.part" "$3"
}

fetch_source() {
   github=https://github.com
   if test $# -eq 1; then
      case $1 in
         SDL3) set -- SDL3 3.4.22 \
            60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427 \
            $github/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz ;;
         freetype) set -- freetype 2.13.2 \
            427201f5d5151670d05c1f5b45bef5dda1f2e7dd971ef54f0feaaa7ffd2ab90c \
            $github/freetype/freetype/archive/refs/tags/VER-2-13-2.tar.gz ;;
         harfbuzz) set -- harfbuzz 15.2.0 \
            4e0a74d85b38a5ade5e4556e00d07fbfb9fa6b0ef24816949d46518fea89e2df \
            $github/harfbuzz/harfbuzz/archive/refs/tags/15.2.0.tar.gz ;;
         jpeg) set -- jpeg 2.1.5 \
            254f3642b04e309fee775123133c6464181addc150499561020312ec61c1bf7c \
            $github/libjpeg-turbo/libjpeg-turbo/archive/refs/tags/2.1.5.tar.gz ;;
         png) set -- png 1.6.43 \
            fecc95b46cf05e8e3fc8a414750e0ba5aad00d89e9fdf175e94ff041caf1a03a \
            $github/pnggroup/libpng/archive/refs/tags/v1.6.43.tar.gz ;;
         opus) set -- opus 1.6.1 \
            bf0b97ec7a65890b8db90ef94c4d6c18de12584c3085031953a10986f5917745 \
            $github/xiph/opus/archive/refs/tags/v1.6.1.tar.gz ;;
         zlib) set -- zlib 1.3.1 \
            17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c \
            $github/madler/zlib/archive/refs/tags/v1.3.1.tar.gz ;;
         *) fail "no source named $1" ;;
      esac
   fi
   SOURCE=$SOURCES/$1-$2
   test ! -d "$SOURCE" || return 0
   echo "Downloading $1 $2"
   mkdir -p "$SOURCES"
   download "$4" "$3" "$SOURCE.tar.gz"
   rm -rf "${SOURCE:?}.new"
   mkdir "$SOURCE.new"
   gzip -dc "$SOURCE.tar.gz" |
      (cd "$SOURCE.new" && tar -xf - --strip-components=1) ||
      fail "cannot unpack $SOURCE.tar.gz"
   mv "$SOURCE.new" "$SOURCE"
   rm -f "$SOURCE.tar.gz"
}

# build_library prefix name cmake-option ...
build_library() {
   prefix=$1 name=$2
   shift 2
   fetch_source $name
   work=$prefix/build/`basename "$SOURCE"`
   made="${CMAKE:-cmake} $COMPILER $*"
   if test -f "$work/installed" && test "`cat "$work/installed"`" = "$made"; then
      return 0
   fi
   echo "Building `basename "$SOURCE"` in $prefix"
   rm -rf "${work:?}"
   mkdir -p "$work"
   if command -v ninja > /dev/null 2>&1; then
      generator=Ninja
   else
      generator="Unix Makefiles"
   fi
   # CMake 4 does not take the older minimum that some libraries name
   (${CMAKE:-cmake} -S "$SOURCE" -B "$work" -G "$generator" \
       -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
       -DCMAKE_INSTALL_LIBDIR:STRING=lib -DCMAKE_FIND_ROOT_PATH="$prefix" \
       -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@" &&
    cmake --build "$work" -j $JOBS &&
    cmake --install "$work") > "$work.log" 2>&1 ||
      fail "$name cannot be built, see $work.log"
   file=lib$name.a
   test $name != zlib || file=libz.a
   test -f "$prefix/lib/$file" ||
      fail "there is no $file in $prefix/lib, see $work.log"
   echo "$made" > "$work/installed"
}

build_libraries() {
   p=$1
   shift
   plain_path "$p" "$SOURCES"
   build_library "$p" SDL3 -DSDL_SHARED=${SDL_SHARED:-OFF} -DSDL_STATIC=ON \
      -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF "$@"
   build_library "$p" png -DPNG_SHARED=OFF -DPNG_STATIC=ON \
      -DPNG_FRAMEWORK=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF "$@"
   build_library "$p" jpeg -DENABLE_SHARED=OFF -DENABLE_STATIC=ON \
      -DWITH_TURBOJPEG=OFF "$@"
   build_library "$p" freetype -DBUILD_SHARED_LIBS=OFF \
      -DFT_REQUIRE_ZLIB=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON \
      -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_BROTLI=ON "$@"
   # -Os: it is large, and a program lays out little text
   build_library "$p" harfbuzz -DBUILD_SHARED_LIBS=OFF \
      -DCMAKE_CXX_FLAGS_RELEASE="-Os -DNDEBUG -g0" -DHB_BUILD_SUBSET=OFF \
      -DHB_BUILD_RASTER=OFF -DHB_BUILD_VECTOR=OFF -DHB_BUILD_GPU=OFF \
      -DHB_HAVE_CORETEXT=OFF "$@"
   build_library "$p" opus -DOPUS_BUILD_SHARED_LIBRARY=OFF \
      -DOPUS_BUILD_TESTING=OFF -DOPUS_BUILD_PROGRAMS=OFF "$@"
}

# keep_license directory name file ...: keep the files of the source, its
# license, as directory/licenses/name
keep_license() {
   licenses=$1/licenses name=$2
   shift 2
   fetch_source $name
   mkdir -p "$licenses"
   (cd "$SOURCE" && cat "$@") > "$licenses/$name" ||
      fail "no license of $name in $SOURCE"
}

# those of what build_libraries builds
keep_licenses() {
   keep_license "$1" SDL3 LICENSE.txt
   keep_license "$1" png LICENSE
   keep_license "$1" jpeg LICENSE.md README.ijg
   keep_license "$1" freetype LICENSE.TXT docs/FTL.TXT
   keep_license "$1" harfbuzz COPYING
   keep_license "$1" opus COPYING
}
