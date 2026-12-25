#  target.sh: Android, for mobile/build.sh.  The results, in
#  targets/android, are what unicon -apk makes an app from:
#
#     classes.dex          the app's Java half: SDL's and org.unicon.app
#     <abi>/libmain.so     the host program (mobile/host/main.c) with
#                          libunicon and the libraries it needs
#     <abi>/libSDL3.so
#     licenses.txt         the licenses of these
#     AndroidManifest.xml, res/, icon/, java/, project/
#                          what describes an app, and the Gradle project
#                          that unicon -apk -project writes
#     target.conf          the versions it was made with, written last
#
#  libmain.so with its symbols is in targets/build/android/<abi>, for
#  llvm-addr2line and ndk-stack.

. "$HERE/android/versions.sh"

target_check() {
   test -f "$1/tools" && test -d "$1/licenses" || fail "no tools for Android in $1"
   . "$1/tools"
   recent "$SDK/build-tools" "" d8 &&
      recent "$SDK/platforms" android- android.jar ||
      fail "no build tools and platform, version $MIN_SDK or later, in the Android SDK in $SDK"
   test -d "$NDK/toolchains" || fail "no NDK in $NDK"
   test -d "$SDL/android-project" || fail "no SDL source in $SDL"
   has_java "${JAVA_HOME:+$JAVA_HOME/bin/}javac" || fail "$no_java"
}

# run a program of the JDK
java_tool() {
   t=$1
   shift
   if test -n "$JAVA_HOME"; then
      "$JAVA_HOME/bin/$t" "$@"
   else
      "$t" "$@"
   fi
}

# the file $3 in the directory of the highest version $1/$2<version>
newest() {
   echo "$1/$2`newest_version "$@"`/$3"
}

target_build() {
   bin=`echo "$NDK"/toolchains/llvm/prebuilt/*/bin`
   app=$SRC/mobile/android/app/src
   rm -f "$OUT/target.conf"

   for abi in $ABIS
   do
      case $abi in
         arm64-v8a) host=aarch64-linux-android ;;
         x86_64)    host=x86_64-linux-android ;;
         *) fail "android: no Unicon for the processor type $abi" ;;
      esac
      libs=$TOOLS/$abi
      PKG_CONFIG_LIBDIR=$libs/lib/pkgconfig
      export PKG_CONFIG_LIBDIR
      libunicon "$WORK/$abi" --host=$host \
         CC="$bin/$host$API-clang" CXX="$bin/$host$API-clang++" \
         AR="$bin/llvm-ar" RANLIB="$bin/llvm-ranlib" \
         --enable-sdl-graphics --with-SDL3="$libs" --with-freetype="$libs" \
         --with-harfbuzz="$libs" \
         --with-jpeg="$libs" --with-png="$libs" --with-opus="$libs"
      has_libraries "$WORK/$abi" SDL3 freetype harfbuzz jpeg png opus
      android_library
   done
   android_java
   android_parts
   {
      echo "abis=$ABIS"
      echo "minsdk=$API"
      echo "targetsdk=36"
      echo "sdk=$SDK"
   } > "$OUT/target.conf"
}

#
# The host program and libunicon in one library.  The run-time system's
# own definitions of C library names, such as popen(), are the ones that
# it calls.  What the program does not use of the other libraries is left
# out.
#
android_library() {
   rt=$WORK/$abi/rt
   main=$SRC/mobile/host/main.c
   lib=$WORK/$abi/libmain.so
   mkdir -p "$OUT/$abi"
   if test ! -f "$lib" || test "$rt/lib/libunicon.a" -nt "$lib" ||
      test "$main" -nt "$lib" || test "$libs/lib/libSDL3.so" -nt "$lib"; then
      echo "Linking $abi/libmain.so"
      "$bin/$host$API-clang" -shared -fPIC -O2 -g -DUseSDL \
         -I"$rt/include" -I"$libs/include" -o "$lib" "$main" \
         "$rt/lib/libunicon.a" \
         `sed 's/-lSDL3//g' "$rt/lib/libunicon.libs"` \
         -L"$libs/lib" -lSDL3 -llog -landroid \
         -Wl,-soname,libmain.so -Wl,-Bsymbolic -Wl,--build-id \
         -Wl,-z,max-page-size=16384 -Wl,--no-undefined \
         -Wl,--gc-sections \
         -Wl,--exclude-libs,libharfbuzz.a:libfreetype.a:libjpeg.a:libpng.a:libopus.a \
         > "$WORK/$abi/link.out" 2>&1 ||
         { rm -f "$lib"
           tail -5 "$WORK/$abi/link.out" >&2
           fail "android: cannot link, see $WORK/$abi/link.out"; }
   fi
   for f in "$lib" "$libs/lib/libSDL3.so"
   do
      o=$OUT/$abi/`basename "$f"`
      if test ! -f "$o" || test "$f" -nt "$o"; then
         "$bin/llvm-strip" --strip-unneeded -o "$o" "$f"
      fi
   done
}

# the Java half
android_java() {
   if test -d "$WORK/java" && test -f "$OUT/classes.dex" &&
      test "$OUT/classes.dex" -nt "$TOOLS/tools" &&
      test -z "`find "$app/main/java" -name '*.java' -newer "$OUT/classes.dex"`"; then
      return
   fi
   echo "Compiling the app's Java classes"
   jar=`newest "$SDK/platforms" android- android.jar`
   d8=`newest "$SDK/build-tools" "" d8`
   rm -rf "${WORK:?}/classes" "${WORK:?}/java"
   mkdir "$WORK/classes" "$WORK/java"
   cp -R "$app/main/java/." "$WORK/java"
   cp -R "$SDL/android-project/app/src/main/java/." "$WORK/java"
   (cd "$WORK/java" &&
    java_tool javac -nowarn -Xlint:-options -encoding UTF-8 \
       -source 8 -target 8 -bootclasspath "$jar" -d ../classes \
       `find . -name '*.java'` &&
    java_tool jar cf ../classes.jar -C ../classes . &&
    "$d8" --release --min-api $API --lib "$jar" --output "$WORK" \
       ../classes.jar) > "$WORK/java.out" 2>&1 ||
      { tail -5 "$WORK/java.out" >&2
        fail "android: cannot compile the Java classes, see $WORK/java.out"; }
   mv "$WORK/classes.dex" "$OUT/classes.dex"
}

# what an app is described with
android_parts() {
   rm -rf "${OUT:?}/res" "${OUT:?}/icon" "${OUT:?}/java" "${OUT:?}/project"
   mkdir -p "$OUT/project/app"
   cp "$app/main/AndroidManifest.xml" "$OUT"
   cp -R "$app/main/res" "$OUT/res"
   cp -R "$app/placeholder/res" "$OUT/icon"
   cp -R "$WORK/java" "$OUT/java"
   licenses > "$OUT/licenses.txt"
   for f in build.gradle settings.gradle gradle.properties app/build.gradle
   do
      cp "$SRC/mobile/android/$f" "$OUT/project/$f"
   done
}
