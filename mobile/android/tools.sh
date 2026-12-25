#!/bin/sh
#  Install what configure --enable-android needs: the Android SDK with the
#  NDK, Google's C compiler for Android, and SDL3, FreeType,
#  HarfBuzz, libjpeg-turbo, libpng and Opus built with it.
#
#     tools.sh [directory]          (default ~/.unicon/android)
#
#  An SDK that is there already is used, that of $ANDROID_HOME or of
#  Android Studio, and what it misses is added to it; otherwise one is
#  installed in the directory.  Google's sdkmanager downloads it, and asks
#  you to accept Google's license.  The whole takes about 3 GB, once, for
#  any number of Unicon builds.
#
#  Needs a JDK, version 17 or later, curl, tar and unzip.  After an
#  interruption, run it again: it goes on where it stopped.
#
#  Environment:
#     ANDROID_HOME   the Android SDK
#     ANDROID_NDK    the NDK, when it is not in the SDK
#     ABIS           the processor types (default "arm64-v8a x86_64":
#                    phones and tablets, and the emulator on a PC)
#     JOBS           parallel jobs (default: the number of processors)

set -e

NDK_VERSION=28.2.13676358
API=29                                  # Android 10

. "`dirname "$0"`/../libraries.sh"
. "`dirname "$0"`/versions.sh"

DIR=${1:-$HOME/.unicon/android}
ABIS=${ABIS:-arm64-v8a x86_64}
mkdir -p "$DIR"
DIR=`cd "$DIR" && pwd`

need curl tar gzip unzip
if test -z "$JAVA_HOME" && test "`uname`" = Darwin; then
   # the JDK of Android Studio, if there is no other
   jbr="/Applications/Android Studio.app/Contents/jbr/Contents/Home"
   if ! /usr/libexec/java_home > /dev/null 2>&1 && test -d "$jbr"; then
      JAVA_HOME=$jbr
      export JAVA_HOME
   fi
fi
if test -n "$JAVA_HOME"; then
   PATH=$JAVA_HOME/bin:$PATH
fi
has_java javac || fail "$no_java"

for SDK in "$ANDROID_HOME" "$ANDROID_SDK_ROOT" "$HOME/Library/Android/sdk" \
   "$HOME/Android/Sdk" "$DIR/sdk"
do
   if test -n "$SDK" && test -d "$SDK/platforms"; then
      break
   fi
done

# what the SDK misses
packages=
have() {
   for f in "$SDK"/$1
   do
      if test -f "$f"; then return 0; fi
   done
   return 1
}
recent "$SDK/platforms" android- android.jar ||
   packages="$packages platforms;android-36"
recent "$SDK/build-tools" "" aapt2 ||
   packages="$packages build-tools;36.0.0"
have "platform-tools/adb" || packages="$packages platform-tools"
command -v cmake > /dev/null 2>&1 || have "cmake/*/bin/cmake" ||
   packages="$packages cmake;3.22.1"
NDK=$ANDROID_NDK
if test -z "$NDK"; then
   # version 27 and later make libraries for devices with 16 KB pages
   NDK=`ls -d "$SDK"/ndk/2[7-9].* "$SDK"/ndk/[3-9][0-9].* 2>/dev/null |
      tail -1`
   if test -z "$NDK"; then
      NDK=$SDK/ndk/$NDK_VERSION
      packages="$packages ndk;$NDK_VERSION"
   fi
fi

if test -n "$packages"; then
   manager=`ls -d "$SDK"/cmdline-tools/latest/bin/sdkmanager \
      "$SDK"/cmdline-tools/*/bin/sdkmanager 2>/dev/null | head -1`
   if test -z "$manager"; then
      echo "Downloading the command line tools of the Android SDK"
      case `uname -s`-`uname -m` in
         Linux-*) system=linux sum=c71a5ad028f8cd0ed744b0876beb0007f93d082a7ba3e215685bb2b6420da9d3 ;;
         Darwin-arm64) system=mac_arm64 sum=ad8b5eb52d4c3138caa7cc23533d6ac2fb2768276c4c2ccf903965e89a39bb9a ;;
         Darwin-*) system=mac_x86_64 sum=68fff08b9029a454da85def3ecba2063853e59ec68895734ab64bee222d83bda ;;
         *) fail "no Android SDK found: install it and set ANDROID_HOME" ;;
      esac
      mkdir -p "$SDK/cmdline-tools"
      download https://dl.google.com/android/repository/commandlinetools-${system}-17093898_latest.zip \
         $sum "$DIR/tools.zip"
      rm -rf "${DIR:?}/tools.new"
      unzip -q "$DIR/tools.zip" -d "$DIR/tools.new"
      mv "$DIR/tools.new/cmdline-tools" "$SDK/cmdline-tools/latest"
      rm -f "$DIR/tools.zip"
      rmdir "$DIR/tools.new"
      manager=$SDK/cmdline-tools/latest/bin/sdkmanager
   fi
   echo "Installing in $SDK:$packages"
   "$manager" --sdk_root="$SDK" $packages ||
      fail "sdkmanager failed: the Android SDK is not complete"
fi
test -f "$NDK/build/cmake/android.toolchain.cmake" || fail "no NDK in $NDK"
NDK=`cd "$NDK" && pwd`
SDK=`cd "$SDK" && pwd`
plain_path "$NDK" "$SDK"

# CMake and Ninja are the system's, or those of the SDK
for d in "$SDK"/cmake/*/bin
do
   PATH=$PATH:$d
done
need cmake
COMPILER=`sed -n 's/^Pkg.Revision *= *//p' "$NDK/source.properties"`
SDL_SHARED=ON                           # SDL's Java half loads libSDL3.so
# JPEG's x86 SIMD is assembled with yasm.  On a Mac the NDK ships that
# assembler as an x86_64 program; an Apple Silicon Mac without Rosetta
# cannot run it.  A nasm or yasm of this machine is used then, and
# without one JPEG is built without SIMD.
JPEG_OPTS=
case " $ABIS " in
   *" x86_64 "*|*" x86 "*)
      yasm=
      for f in "$NDK"/toolchains/llvm/prebuilt/*/bin/yasm
      do
         test -f "$f" && yasm=$f
      done
      if test -n "$yasm" && ! "$yasm" --version > /dev/null 2>&1; then
         if command -v nasm > /dev/null 2>&1; then
            JPEG_OPTS="-DCMAKE_ASM_NASM_COMPILER=`command -v nasm`"
         elif command -v yasm > /dev/null 2>&1; then
            JPEG_OPTS="-DCMAKE_ASM_NASM_COMPILER=`command -v yasm`"
         else
            JPEG_OPTS="-DWITH_SIMD=OFF"
         fi
      fi
      ;;
esac
for abi in $ABIS
do
   build_libraries "$DIR/$abi" \
      -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI=$abi -DANDROID_PLATFORM=android-$API \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON $JPEG_OPTS
done
keep_licenses "$DIR"
fetch_source SDL3

# target.sh reads this
{
   echo "SDK='$SDK'"
   echo "NDK='$NDK'"
   echo "SDL='$SOURCE'"
   echo "ABIS='$ABIS'"
   echo "API=$API"
   if test -n "$JAVA_HOME"; then
      echo "JAVA_HOME=\${JAVA_HOME:-'$JAVA_HOME'}"
      echo "export JAVA_HOME"
   fi
} > "$DIR/tools"

echo "The tools are in $DIR.  Configure Unicon with"
if test "$DIR" = "$HOME/.unicon/android"; then
   echo "   --enable-android"
else
   echo "   --enable-android=$DIR"
fi
