# Unicon programs as phone apps and web pages

`unicon -apk` makes an Android app of a program and its files, and
`unicon -ios` an Xcode project of an iPhone and iPad app:

```sh
unicon -apk game.icn images sounds       # makes game.apk
unicon -ios game.icn images sounds       # makes game-ios/game.xcodeproj
```

Nothing is compiled in C: the app is the packaged program with a run-time
system that was built once, with Unicon.

## Building Unicon with the run-time systems

```sh
sh mobile/android/tools.sh               # once: the tools for Android
./configure --enable-android
make
make install
```

`tools.sh` installs in `~/.unicon/android` what the option needs: the
Android SDK with the NDK, Google's C compiler, unless there is an SDK
already, in `$ANDROID_HOME` or where Android Studio puts it; and SDL3,
FreeType, HarfBuzz, libjpeg-turbo, libpng and Opus, at pinned versions, built with
the NDK. Google's `sdkmanager` asks you to accept the license of the SDK. The
whole takes about 3 GB. `configure` downloads nothing, and stops with a
message when something is missing.

| Option | Tools | Needs |
|---|---|---|
| `--enable-android` | `mobile/android/tools.sh` | a JDK, version 17 or later |
| `--enable-ios` | `mobile/ios/tools.sh` | a Mac with Xcode, and CMake |

The build of Unicon itself is the same with these options and without
them. `make` builds a target last, in `targets/build/<target>`: for each
processor type a libunicon (the run-time system as a library, UTR 33),
and the host program linked with it. The results are in
`targets/<target>`, which `make install` copies to Unicon's library
directory. To make Android apps later, the SDK and the JDK are needed,
not the NDK.

## Making an app

```
unicon -apk | -ios | -package [options] program.icn [file | directory ...]
```

The program is compiled and linked, with further `.icn` and `.u` files
given. The other files and all the files in the directories go with it
under the names given, relative to the current directory, so the program
opens them by the same names as on the desktop. Files whose names begin
with a period are left out of a directory. A warning names the functions
called that the target does not have, such as `system()` on iOS. A call of
one that the app is built without, such as `fetch()`, is run-time error 106.

DBM database files, `open(name, "d")`, are left out of apps: they come
from GDBM, whose license, version 3 of the GPL, would apply to the app.

| Option | |
|---|---|
| `-o name` | the name of what is made: default `program.apk`, `program-ios` |
| `-name "The Game"` | the name under the icon (default: the program's) |
| `-id org.example.game` | the app's identifier (default `org.unicon.program`) |
| `-version 1.2` | the version shown to users (default 1.0) |
| `-build 7` | Android's version code and iOS's build number, an integer that grows with every release; default major\*10000 + minor\*100 + patch of the version |
| `-orientation landscape` | `landscape`, `portrait`, or `any` (the default): the orientation that fits the size the program opens its window with |
| `-immersive` | the system's bars are hidden; on Android a swipe from the edge shows them for a moment |
| `-icon icon.png` | the app's icon: a square PNG file, 192 pixels or more for Android, 1024 for iOS; default: a placeholder |
| `-category game` | the kind of app: `game`, `audio`, `video`, `image`, `social`, `news`, `maps` or `productivity`. Android 16 keeps the orientation of a game on a tablet, and no other app's |

An app needs an identifier of its own to be given to others. The host
sets environment variables for the program: `TMPDIR`, on Android, a
directory for temporary files, `UNICON_APPDATA`, a directory the program may
write to, and `UNICON_PICTURES`, a directory for pictures that the user is to
have. The packaged files are replaced when the app is updated.

`-package` makes the package alone, in the directory `program-package`:
the icode file, the files, and `unicon.assets`, the list of them.

## Android

Android 10 (API level 29) is the minimum; the processor types are
`arm64-v8a`, that of phones and tablets, and `x86_64`, that of the
emulator on a PC.

| Option | |
|---|---|
| `-run` | install the app on the connected device or emulator, start it, and show what it writes |
| `-abis arm64-v8a` | the processor types in the app (default: all that were built); with one a small program is a file of 3 MB, with both 5 MB |
| `-permissions INTERNET` | what the app may do beyond its own files, as Android names it, with commas between several; `INTERNET` is needed by `open()` with a network mode |
| `-iconback back.png` | a picture that lies behind that of `-icon`; see below |
| `-release` | an app to give to others: not debuggable, and signed with the key given |
| `-bundle` | a release as an app bundle, `program.aab`, the file that Google Play takes |
| `-keystore file`, `-keyalias name` | the key of a release or a bundle. The password is asked for, or read from the environment variable `UNICON_KEYSTORE_PASSWORD`. Without them the file is left unsigned: a device does not install it, and Google Play does not take it |
| `-sdk dir` | the Android SDK |
| `-project` | write a Gradle project instead, `program-android`, for Android Studio and Java code of one's own; a project that exists gets the new program, and keeps its Gradle files and manifest if they were changed |

The description of the app in a Gradle project is the file
`app/package/unicon.app`; `gradle.properties` tells what is in it.

Without `-release` the app is signed with the debugging key of the SDK
tools, `~/.android/debug.keystore`, which is made when there is none. An
app is updated only by one with the same identifier and key: keep the
key of a release.

Android cuts the icon to the shape that the device has. A picture given
with `-icon` alone fills that shape, and its corners are lost where the
shape is round. With `-iconback` there are two layers, which move a little
against each other: both are squares of which the middle two thirds are
seen, and `-icon` is the one in front, transparent around its subject.

### Google Play

Make a key once, and keep the file and its password safe:

```sh
keytool -genkeypair -keystore upload.keystore -alias upload \
   -keyalg RSA -keysize 4096 -validity 10000
unicon -apk -bundle -keystore upload.keystore -keyalias upload \
   -id org.example.game -version 1.0 -category game \
   game.icn images sounds                # makes game.aab
```

This key says that an upload is yours; Google signs what users install
with another one, which it keeps. The identifier cannot be changed after
the first upload, and each upload needs a higher `-version` or `-build`.
A bundle is built for API level 36, which Google Play asks for since
August 2026. `jar` and `jarsigner`, which make and sign it, are part of a
JDK. To try the app, leave out `-bundle` and the key, and add `-run`.

In the app:

- Standard output and standard error go to the system log under the
  tag `unicon` (`adb logcat -s unicon`), where a run-time error's
  message and traceback appear.
- The packaged files are copied from the APK to the app's internal
  storage on the first start and whenever the list in the APK differs
  from the one copied, in place of those of the earlier version. Files
  that the program wrote there stay.
- The program runs on a thread with a C stack of 64 MB
  (`HostStackSize` in `host/main.c`).
- When the program ends, the app closes. When the user leaves the app,
  the program stops inside the window system's event handling and goes
  on when the user returns.
- The back button is given to the program as a key, not to the system.
- The app follows the device's rotation between the orientations it
  allows, and the program gets a resize event. With `-orientation any`
  the size the program opens its window with selects landscape or
  portrait, and a window with `resize=on` turns with the device; give
  `-orientation` when it is known, so that the app
  starts in it.
- When the app ended with a run-time error or a crash, or the system
  stopped it while it was shown, the next start finds the file
  `stopped.txt` in the directory `UNICON_APPDATA`: the version that
  ended, the device, the reason, the C stack of a crash (Android 12 and
  later) and the last lines of output. The program may show the file, and
  removes it. Android 10 keeps no reason, so there the file is written
  only after a run-time error.
- A picture that the program writes to `UNICON_PICTURES` is moved to the
  user's pictures, to an album with the app's name.
- The app asks for the display's highest refresh rate at its current
  size. The system decides, and may choose a lower one, to save power
  for example.
- The system's bars are hidden once the program has opened its window.
  `-immersive` hides them while it starts too, and lets the app use the
  screen beside a display cutout before Android 11.
- Fonts are the system's. A font file `Name.ttf` packaged in a directory
  `fonts` is `Font(w, "Name,20")`; one with a variable weight is bold for
  `Font(w, "Name,20,bold")` too. 3D text is drawn in the system's sans,
  serif and monospaced fonts too, unless `fonts` has the files of the same
  names as Unicon's `dat/fonts`, such as `nimbu14.ttf` for sans: packaging
  those makes it look as on the desktop.
- 3D text joins and places the letters of scripts such as Arabic, and runs
  from right to left where they do. Characters that the text's font lacks
  come from the system's fonts, or from any font file in `fonts`.
- A 3D window with `buffer=off`, as windows open, draws the whole scene
  again at every drawing function. `WAttrib(w, "buffer=on")` before a
  scene is set up, and `Refresh(w)` for each frame, make an app start
  sooner.
- `PlayAudio()` plays WAV and Opus files.
- The user is asked for no permission. The app has `VIBRATE`, for
  `Alert()`, and those given with `-permissions`. Android grants
  `INTERNET` by itself; one that the user has to be asked for, such as
  that for the camera, needs Java code in a project (`-project`).
- The window is the part of the screen clear of notches and system bars.
  With `fullscreen=on` it is all of the screen, and
  `WAttrib("safearea")` says which part is clear (see
  `doc/sdl-graphics.md`). Before Android 11 SDL does not learn where a
  notch is: the app has the screen beside it, or with `-immersive` all of
  the screen, and `safearea` is the whole window either way.

`test/apptest.icn` tries these on a device; the comment at its start
lists its tests.

```sh
unicon -o tone mobile/test/tone.icn && mkdir -p sounds && ./tone sounds/tone.wav
cp -r mobile/test/data .
unicon -apk -run -name Apptest -id org.unicon.apptest \
   mobile/test/apptest.icn data sounds
adb shell "run-as org.unicon.apptest sh -c 'mkdir -p files/data; echo coexp > files/data/test'"
adb shell am start -n org.unicon.apptest/org.unicon.app.UniconActivity
adb logcat -s unicon
```

## iOS

iOS 15 is the minimum. Tried on an iPad and in the simulator of Xcode 27.

```sh
unicon -ios -team TEAMID game.icn images sounds
open game-ios/game.xcodeproj
```

In Xcode, choose the iPad, iPhone or simulator at the top of the window
and press Run. `-team` is the team's identifier, from the account's page
in Xcode's settings or on Apple's developer site; without it, choose the
team under *Signing & Capabilities*. The project can be written again
with the same command when the program has changed. `-run` builds the app
for the simulator, starts it there, and shows what it writes; no team is
needed. The simulator draws OpenGL on the processor, so 3D takes seconds a
frame there where a device draws it many times a second. With
`UNICON_SCALE=1` it has a quarter of the points to draw:

```sh
SIMCTL_CHILD_UNICON_SCALE=1 unicon -ios -run game.icn images sounds
```

The files are read in the app itself, which is read-only: a program
writes to the directory `UNICON_APPDATA`.

An app on iOS cannot count on reading the system's font files, so every
app has files of Unicon's `dat/fonts`: Source Code Pro for `mono` and
`fixed`, and Nimbus Sans, Roman and Mono for `sans`, `serif` and
`typewriter`. They have the letters of the Western European languages. For
others, package a font file `Name.ttf` in a directory `fonts`: 3D text
takes from it the characters that its own font lacks, and
`Font(w, "Name,20")` is the font itself.

When a program ends with an error, the app shows what it wrote last. The
same text is in the console of Xcode, and here for a connected device
(`xcrun devicectl list devices` has the identifier):

```sh
xcrun devicectl device process launch --console --terminate-existing \
   --device IDENTIFIER org.unicon.game
```

## Licenses

An app is given out with parts that have licenses of their own. It holds
their texts, in the file `unicon.licenses.txt` beside the program: the
Unicon run-time system, under the GNU Library General Public License, as
`COPYING` says for programs written in Unicon; SDL, under the zlib
license; libpng, under its own; Opus, under the BSD license; HarfBuzz,
under the "Old MIT" license; FreeType,
"Portions of this software are copyright The FreeType Project
(www.freetype.org). All rights reserved."; and libjpeg-turbo, "This
software is based in part on the work of the Independent JPEG Group."
An app for iOS also has the Nimbus fonts, under the terms in `dat/fonts`,
and Source Code Pro, under the SIL Open Font License.

## Web pages

`unicon -web` makes a web page of a program; [web pages](../doc/web-pages.md)
describes it for its users. A page has the same parts as an app: the host
program and libunicon, compiled to WebAssembly with Emscripten, the packaged
files, and SDL3 and FreeType for graphics. 3D is drawn with WebGL 2, which is
OpenGL ES 3.0.

`configure --enable-web` has `make` run `build.sh`, which with
`web/target.sh` builds libunicon for WebAssembly in `targets/build/web`, links
it with `host/main.c`, and writes `targets/web/page.html`: `web/page.html`
with the code and the fonts in it. `unicon -web` (`uni/unicon/web.icn`) adds
the program's title and its files. Each file in a page is an element
`<script type="text/plain" data-file="/path">` whose text is the file in
base64; `data-gzip` says that it is gzipped.

- The code is WebAssembly with 64-bit addresses, so an icode file made by a
  Unicon on a 64-bit, little-endian system runs as it is.
- A co-expression has a stack of the browser's, and `@` switches stacks
  through a promise (`src/asm/wasm_64_emscripten-rswitch.c`). That takes
  about a microsecond, and longer while there are many hundreds of
  co-expressions. Each has 128 KB of memory (`COEXPSIZE`, set in
  `page.html`). An exception that leaves a co-expression, such as the
  `longjmp()` of `exit()`, goes on in `&main`.
- `test/page.icn` tries co-expressions, a window and the end of a program in a
  browser; `config/scripts/ci-web-page.mjs` checks its page in Chrome.
- `UNICON_APPDATA` is a directory of Emscripten's IDBFS, whose files are in
  a database of the page's origin named for the program.
- `spawn()` stops the program with a system error, since the library is
  built without threads. Opening a network connection stops it too: the
  addresses that Emscripten 7.0.5 looks up are not valid with 64-bit memory.

## Trying a package on the desktop

The host is an ordinary program on a desktop system, so a package can
be run before it is an app:

```sh
unicon -package game.icn images sounds
RT=build/rt                    # a build configured with --enable-libunicon
cc -I$RT/include -o apphost mobile/host/main.c \
   $RT/lib/libunicon.a $(cat $RT/lib/libunicon.libs) -rdynamic
./apphost game-package            # run in place, as on iOS
./apphost game-package /tmp/copy  # copy first, as on Android
```

## The parts

| | |
|---|---|
| `build.sh` | builds a target of `configure`; `make` runs it |
| `libraries.sh` | the sources of the libraries for graphics and sound, with their versions and SHA-256 sums, and how they are built with CMake; `tools.sh` of a target uses it. The sources are kept in `~/.unicon/sources` |
| `android/tools.sh`, `ios/tools.sh` | install the tools of a target; `android/versions.sh` checks the versions of the SDK and Java |
| `android/target.sh`, `ios/target.sh` | build a target, for `build.sh` |
| `host/main.c` | the host program: makes the packaged program's directory the current one, loads the icode, calls `main()`, ends the process with the program's exit status |
| `android/app` and the Gradle files beside it | the Android app: its manifest, Java code and resources, and the project that `-project` writes |
| `web/tools.sh`, `web/target.sh`, `web/page.html` | the same for web pages: Emscripten, and the page without a program, which `unicon -web` starts from |
| `web/memcmp.c` | the comparison of memory that a page has in place of the C library's, which goes byte by byte |
| `web/demo/` | three programs for a page: hello, coexpr, spin |
| `test/apptest.icn` | a program that tries on a device what an app relies on |

The options of `unicon` are in `uni/unicon`: `target.icn` packages a
program for any target, `app.icn` has what the phones share, and
`apk.icn` and `ios.icn` make the apps; `web.icn` makes web pages.
