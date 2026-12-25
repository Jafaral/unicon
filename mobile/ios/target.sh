#  target.sh: iOS, for mobile/build.sh, on a Mac.  The results, in
#  targets/ios, are what unicon -ios makes an Xcode project from:
#
#     <sdk>/libuniconapp.a   the host program (mobile/host/main.c),
#                            libunicon and the libraries it needs, in one
#                            static library
#     fonts                  the fonts of every app
#     licenses.txt           the licenses of what is in both
#     target.conf            what an app is linked with besides, written
#                            last
#
#  The SDK iphoneos is for devices, iphonesimulator for the simulator of
#  this Mac.

target_check() {
   test -f "$1/tools" && test -d "$1/licenses" || fail "no tools for iOS in $1"
   . "$1/tools"
   xcrun --sdk iphoneos --show-sdk-path > /dev/null 2>&1 ||
      fail "no iOS SDK: install Xcode and open it once"
}

target_build() {
   rm -f "$OUT/target.conf"
   for sdk in iphoneos iphonesimulator
   do
      case $sdk in
         iphoneos)
            arch=arm64 min=-miphoneos-version-min=$MIN ;;
         iphonesimulator)
            arch=$SIMULATOR min=-mios-simulator-version-min=$MIN ;;
      esac
      case $arch in
         arm64) host=aarch64-apple-ios ;;
         *)     host=$arch-apple-ios ;;
      esac
      libs=$TOOLS/$sdk
      PKG_CONFIG_LIBDIR=$libs/lib/pkgconfig
      export PKG_CONFIG_LIBDIR
      # iOS has neither ODBC nor a library to load, and no other program
      # can be started there.  SDL3 is linked with frameworks.
      libunicon "$WORK/$sdk" --host=$host \
         LIBS="`sed -n 's/^Libs.*: *//p' "$libs/lib/pkgconfig/sdl3.pc" |
            tr -s ' ' '\n' | sed -n '/^-framework$/N;/^-weak_framework$/N;/framework/p' |
            tr '\n' ' '`" \
         CC="xcrun --sdk $sdk clang -arch $arch $min" \
         --disable-plugins --disable-ssl --disable-ssh --disable-ffi \
         --without-odbc --without-fontconfig \
         --enable-sdl-graphics --with-SDL3="$libs" --with-freetype="$libs" \
         --with-harfbuzz="$libs" \
         --with-jpeg="$libs" --with-png="$libs" --with-opus="$libs"
      has_libraries "$WORK/$sdk" SDL3 freetype harfbuzz jpeg png opus
      ios_library
   done
   # monospaced, sans, serif, typewriter, each in four styles
   mkdir -p "$OUT/fonts"
   cp "$SRC"/dat/fonts/SourceCodePro-*.ttf "$SRC"/dat/fonts/nimbu1[4-7].ttf \
      "$SRC"/dat/fonts/nimbu2[2-9].ttf "$OUT/fonts" ||
      fail "ios: cannot copy the fonts"
   { licenses; font_licenses; } > "$OUT/licenses.txt"
   {
      echo "sdks=iphoneos iphonesimulator"
      echo "min=$MIN"
      echo "simulator=$SIMULATOR"
      echo "libs=`ios_libs`"
   } > "$OUT/target.conf"
}

#
# The host program, libunicon and the libraries of ours that it names in
# libunicon.libs, in one library
#
ios_library() {
   rt=$WORK/$sdk/rt
   main=$SRC/mobile/host/main.c
   lib=$OUT/$sdk/libuniconapp.a
   mkdir -p "$OUT/$sdk"
   if test -f "$lib" && test "$lib" -nt "$rt/lib/libunicon.a" &&
      test "$lib" -nt "$main" && test "$lib" -nt "$TOOLS/tools"; then
      return
   fi
   echo "Making $sdk/libuniconapp.a"
   ours=
   for l in `cat "$rt/lib/libunicon.libs"`
   do
      f=$libs/lib/lib${l#-l}.a
      if test -f "$f"; then
         ours="$ours lib${l#-l}.a"
      fi
   done
   (cd "$libs/lib" &&
    xcrun --sdk $sdk clang -arch $arch $min -O2 -DUseSDL \
       -I"$rt/include" -I"$libs/include" -c -o "$WORK/$sdk/main.o" "$main" &&
    xcrun --sdk $sdk libtool -static -no_warning_for_no_symbols -o "$lib" \
       "$WORK/$sdk/main.o" "$rt/lib/libunicon.a" $ours) \
       > "$WORK/$sdk/link.out" 2>&1 ||
      { rm -f "$lib"
        tail -5 "$WORK/$sdk/link.out" >&2
        fail "ios: cannot make the library, see $WORK/$sdk/link.out"; }
}

#
# The system's libraries and frameworks that the app is linked with: what
# libunicon and SDL3 name, less what is in libuniconapp.a.  A framework is
# written as one word.
#
ios_libs() {
   l=$TOOLS/iphoneos/lib
   framework=
   rest=
   for o in `cat "$WORK/iphoneos/rt/lib/libunicon.libs"` \
      `sed -n 's/^Libs.*: *//p' "$l/pkgconfig/sdl3.pc"`
   do
      if test -n "$framework"; then
         o="-Wl,$framework,$o"
         framework=
      fi
      case $o in
         -framework|-weak_framework) framework=$o; continue ;;
         -L*) continue ;;
         -l*) if test -f "$l/lib${o#-l}.a"; then continue; fi ;;
      esac
      case " $rest " in
         *" $o "*) ;;
         *) rest="$rest $o" ;;
      esac
   done
   echo $rest
}
