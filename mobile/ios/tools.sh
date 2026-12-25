#!/bin/sh
#  Install what configure --enable-ios needs besides Xcode: SDL3,
#  FreeType, HarfBuzz, libjpeg-turbo, libpng and Opus built for iPhones and
#  iPads, and for the simulator of this Mac.  They are built once, for any number
#  of Unicon builds.
#
#     tools.sh [directory]          (default ~/.unicon/ios)
#
#  Needs a Mac with Xcode, and CMake.  After an interruption, run it
#  again: it goes on where it stopped.
#
#  Environment:
#     JOBS           parallel jobs (default: the number of processors)

set -e

MIN=15.0                                # the oldest iOS

. "`dirname "$0"`/../libraries.sh"

DIR=${1:-$HOME/.unicon/ios}
mkdir -p "$DIR"
DIR=`cd "$DIR" && pwd`

need curl tar gzip cmake
xcrun --sdk iphoneos --show-sdk-path > /dev/null 2>&1 ||
   fail "no iOS SDK: install Xcode, open it once, and run
   sudo xcode-select -s /Applications/Xcode.app"

COMPILER=`xcrun --sdk iphoneos --show-sdk-version`
SIMULATOR=`uname -m`                    # the simulator's processor type
for sdk in iphoneos iphonesimulator
do
   arch=arm64
   test $sdk = iphoneos || arch=$SIMULATOR
   # what Homebrew and others installed is for this Mac
   build_libraries "$DIR/$sdk" -DCMAKE_SYSTEM_NAME=iOS \
      -DCMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local;/opt/local" \
      -DCMAKE_SYSTEM_PROCESSOR=$arch -DCMAKE_OSX_SYSROOT=$sdk \
      -DCMAKE_OSX_ARCHITECTURES=$arch -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN \
      -DWITH_SIMD=OFF
done
keep_licenses "$DIR"

# target.sh reads this
{
   echo "MIN=$MIN"
   echo "SIMULATOR=$SIMULATOR"
} > "$DIR/tools"

echo "The tools are in $DIR.  Configure Unicon with"
if test "$DIR" = "$HOME/.unicon/ios"; then
   echo "   --enable-ios"
else
   echo "   --enable-ios=$DIR"
fi
