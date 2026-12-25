#
#  target.sh: web pages, for mobile/build.sh.  The result is one file,
#  targets/web/page.html: the page of a Unicon program without the
#  program, which unicon -web adds.  In it are the host program
#  (mobile/host/main.c) with libunicon as WebAssembly, the script that
#  Emscripten writes for it, and the fonts.
#
#  A file is in the page as text, base64 of its gzipped contents:
#
#     <script type="text/plain" data-file="/path" data-gzip>...</script>
#
#  The page has the licenses of its parts, which it shows for ?licenses.
#

target_check() {
   version=`sed -n 's/^EMSCRIPTEN=//p' "$HERE/web/tools.sh"`
   test "`cat "$1/version" 2>/dev/null`" = "$version" &&
      test -d "$1/licenses" ||
      fail "no tools for web pages, with Emscripten $version, in $1"
}

target_build() {
   EM_CONFIG=$TOOLS/emsdk/.emscripten
   PATH=$TOOLS/emsdk/upstream/emscripten:$PATH
   PKG_CONFIG_LIBDIR=$TOOLS/lib/pkgconfig
   EM_PKG_CONFIG_PATH=$PKG_CONFIG_LIBDIR
   export EM_CONFIG PATH PKG_CONFIG_LIBDIR EM_PKG_CONFIG_PATH
   # Emscripten builds its own libraries when they are first linked
   if test ! -w "$TOOLS/emsdk/upstream/emscripten/cache"; then
      EM_CACHE=$WORK/cache
      export EM_CACHE
   fi

   libunicon "$WORK/libunicon" --host=wasm64-unknown-emscripten \
      CC="emcc -m64" CXX="em++ -m64" AR=emar RANLIB=emranlib \
      --enable-sdl-graphics --with-SDL3="$TOOLS" --with-freetype="$TOOLS" \
      --with-harfbuzz="$TOOLS" \
      --with-jpeg="$TOOLS" --with-png="$TOOLS" --with-zlib="$TOOLS" \
      --with-opus="$TOOLS"

   RT=$WORK/libunicon/rt
   has_libraries "$WORK/libunicon" SDL3 freetype harfbuzz jpeg png opus z GL
   main=$SRC/mobile/host/main.c
   template=$SRC/mobile/web/page.html
   fonts=
   # monospaced, sans, serif, typewriter
   for f in SourceCodePro-Regular nimbu14 nimbu22 nimbu26
   do
      fonts="$fonts $f.ttf"
   done

   link=
   for f in "$RT/lib/libunicon.a" "$main" "$HERE/web/memcmp.c" \
      "$HERE/web/target.sh" "$TOOLS"/lib/*.a
   do
      if test ! -f page.wasm || test "$f" -nt page.wasm; then
         link=yes
      fi
   done
   if test -n "$link"; then
      echo "Linking the web page"
      # not taken for the memcmp() that the compiler knows
      { emcc -m64 -O2 -fno-builtin -c -o memcmp.o "$HERE/web/memcmp.c" &&
        emcc -m64 -O2 -DUseSDL -I"$RT/include" -I"$TOOLS/include" \
         -o page.js "$main" memcmp.o "$RT/lib/libunicon.a" \
         `cat "$RT/lib/libunicon.libs"` \
         -lidbfs.js -sFORCE_FILESYSTEM -sENVIRONMENT=web \
         -sEXPORTED_RUNTIME_METHODS=HEAPU8,ENV,FS,IDBFS,addRunDependency,removeRunDependency \
         -sEXIT_RUNTIME -sALLOW_MEMORY_GROWTH -sSTACK_SIZE=4MB
      } > link.out 2>&1 ||
         { rm -f page.wasm
           tail -5 link.out >&2
           fail "web: the page cannot be linked, see $WORK/link.out"; }
      # GDBM has version 3 of the GPL, which would be the page's license
      if grep -q gdbm page.wasm; then
         rm -f page.wasm
         fail "web: GDBM is in the page"
      fi
   fi
   page_licenses > licenses.txt
   if test ! -f "$OUT/page.html" ||
      test page.wasm -nt "$OUT/page.html" ||
      test "$template" -nt "$OUT/page.html" ||
      test "$HERE/web/target.sh" -nt "$OUT/page.html"; then
      {
         sed '/^@FILES@$/,$d' "$template"
         packed /page/page.js page.js
         packed /page/page.wasm page.wasm
         packed /page/licenses.txt licenses.txt
         for f in $fonts
         do
            packed /usr/share/fonts/$f "$SRC/dat/fonts/$f"
         done
         sed '1,/^@FILES@$/d' "$template"
      } > page.html
      mv page.html "$OUT/page.html"
   fi
}

page_licenses() {
   licenses
   font_licenses
}

# the file $2 as the page's file $1
packed() {
   test -r "$2" || fail "cannot read $2"
   echo "<script type=\"text/plain\" data-file=\"$1\" data-gzip>"
   gzip -9 -n < "$2" | base64
   echo "</script>"
}
