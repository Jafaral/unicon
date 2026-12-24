:title: Unicon Programs as Web Pages and Phone Apps
:author: Jafar Al-Gharaibeh
:trnumber: 36
:date: December 2026
:copyright: 2026, Jafar Al-Gharaibeh
:organization: Unicon Project
:contact: http://unicon.org
:abstract: This report describes how a Unicon program is made into a
   web page, an Android app, or an iPhone and iPad app. The program
   is translated to icode as always. It
   runs in the interpreter of iconx, built as the library libunicon
   for the target and linked with a small host program. Three options of
   unicon, -web, -apk and -ios, pack the icode, the files that the
   program opens, and this run-time system into one page or app
   without a C compiler; three options of configure build the
   run-time systems with Unicon. The report covers the commands, the
   package and the host program, what is particular to each system,
   such as the way co-expressions and waiting work in a browser, the
   keyword and window attributes for touch screens, and what a
   program cannot do on each system.
:keywords: Unicon, WebAssembly, web page, Android, iOS, apps, touch
   screen, libunicon, technical report.
:docclass: report

.. _sec-intro:

1. Introduction
===============

A Unicon program is translated to icode, and the interpreter ``iconx``
runs the icode. Icode is the same on every 64-bit system, and the
run-time system needs only a C library and, for graphics, SDL and
OpenGL. Phones and web browsers provide these. What they do not have is
a command line, a directory of installed programs, or a way to install
Unicon first and a program afterwards. A program has to come as one
piece with everything that it needs.

This report describes that piece, called a *target* of Unicon:

- a **web page**, one HTML file that a browser opens from a disk or
  from any web server;
- an **Android app**, an APK file;
- an **iOS app**, an Xcode project from which Xcode makes and signs the
  app for an iPhone or iPad.

The same command line serves all three, with the option of the
target in front:

.. code-block:: sh

   unicon -web game.icn sounds images      # game.html
   unicon -apk game.icn sounds images      # game.apk
   unicon -ios game.icn sounds images      # game-ios/game.xcodeproj

The program needs no changes for that. A program with a window works
with a touch screen as with a mouse, and one that writes text has its
output in the page or in the system's log.

:ref:`Section 2 <sec-use>` describes the commands,
:ref:`section 3 <sec-run>` how a program runs on all targets, and
sections :ref:`4 <sec-web>`, :ref:`5 <sec-android>` and
:ref:`6 <sec-ios>` what is particular to each.
:ref:`Section 7 <sec-screen>` covers windows and touch,
:ref:`section 8 <sec-differ>` what a program cannot do, and
:ref:`section 9 <sec-build>` how the targets are built and how another
one is added. The run-time system as a library is the subject of
UTR 33 :cite:`UTR33`, 3D graphics that of UTR 30 :cite:`UTR30`, and
classes for games on touch screens that of UTR 34 :cite:`UTR34`.

.. _sec-summary:

1.1 Summary
-----------

.. list-table:: Options of unicon
   :header-rows: 1

   * - Option
     - What it makes
     - Section
   * - ``-web``
     - A web page, ``program.html``
     - :ref:`2.2 <sec-use-web>`
   * - ``-apk``
     - An Android app, ``program.apk``
     - :ref:`2.3 <sec-use-app>`
   * - ``-ios``
     - An Xcode project of an iPhone and iPad app, in the directory
       ``program-ios``
     - :ref:`2.3 <sec-use-app>`
   * - ``-package``
     - The package alone, in the directory ``program-package``
     - :ref:`3.3 <sec-run-package>`

.. list-table:: Options of configure
   :header-rows: 1

   * - Option
     - What it adds to the build
     - Section
   * - ``--enable-web[=DIR]``
     - The run-time system for ``unicon -web``
     - :ref:`2.1 <sec-use-build>`
   * - ``--enable-android[=DIR]``
     - The run-time system for ``unicon -apk``
     - :ref:`2.1 <sec-use-build>`
   * - ``--enable-ios[=DIR]``
     - The run-time system for ``unicon -ios``, on a Mac
     - :ref:`2.1 <sec-use-build>`

.. list-table:: Language
   :header-rows: 1

   * - Name
     - What is new
     - Section
   * - ``&finger``
     - New keyword: the finger, from 1 to 31, that made the last
       ``&lpress``, ``&ldrag`` or ``&lrelease``; 0 for a mouse and for
       other events. Run-time error 140 before the first event, as for
       ``&x``
     - :ref:`7.2 <sec-screen-touch>`
   * - ``t`` in the attribute ``inputmask``
     - Every finger on a touch screen is reported, as a left mouse
       button of its own
     - :ref:`7.2 <sec-screen-touch>`
   * - ``dpi``
     - New window attribute, read-only: the pixels of the window in an
       inch, an integer
     - :ref:`7.3 <sec-screen-area>`
   * - ``safearea``
     - New window attribute, read-only: the part of the window that is
       clear of notches, rounded corners and system bars, as
       ``WxH+X+Y``
     - :ref:`7.3 <sec-screen-area>`
   * - ``fullscreen``
     - On a phone, ``on`` makes the window reach under a notch, to
       every edge of the screen
     - :ref:`7.3 <sec-screen-area>`
   * - ``Alert(w, volume)``
     - Vibrates on a phone; ``volume`` is the strength
     - :ref:`7.4 <sec-screen-alert>`
   * - ``getsensor(s)``
     - New function: the last values of the sensor ``s`` of a phone or
       tablet, ``"tilt"``, ``"acceleration"`` or ``"rotation"``, as a list
       of reals. Without ``s`` it generates the names of the sensors that
       the device has
     - :ref:`7.5 <sec-screen-sensors>`
   

.. list-table:: Environment variables that a program finds
   :header-rows: 1

   * - Name
     - Value
     - Section
   * - ``UNICON_APPDATA``
     - The directory for the files that the program writes and wants to
       find again
     - :ref:`3.4 <sec-run-files>`
   * - ``UNICON_PICTURES``
     - On Android and iOS, the directory for pictures that the user is to
       have
     - :ref:`3.4 <sec-run-files>`
   * - ``TMPDIR``
     - On Android, a directory for temporary files
     - :ref:`3.4 <sec-run-files>`

Fingers are reported by SDL graphics. X11 and MS Windows graphics accept
``t`` in ``inputmask`` and treat a touch screen as a mouse. A build
without the new ``configure`` options is unchanged.

Web pages were tested in Chrome, Android apps on an emulator and one
phone, and iOS apps in the simulator and on one iPad
(:ref:`section 10 <sec-test>`).

.. _sec-use:

2. Making Pages and Apps
========================

.. _sec-use-build:

2.1 Building Unicon with a Target
---------------------------------

The run-time system of a target is built together with Unicon. A
script installs the tools for it, once for any number of builds, and
an option of ``configure`` selects the target:

.. code-block:: sh

   sh mobile/web/tools.sh
   sh mobile/android/tools.sh
   ./configure --enable-web --enable-android
   make
   make install

.. list-table:: What the scripts install, in the user's home directory
   :header-rows: 1

   * - Script
     - Directory
     - Contents
     - It needs
   * - ``mobile/web/tools.sh``
     - ``~/.unicon/web``, 2 GB
     - Emscripten :cite:`Emscripten`, the C compiler for WebAssembly
     - Python 3, CMake, Ninja or make
   * - ``mobile/android/tools.sh``
     - ``~/.unicon/android``, 3 GB
     - The Android SDK and NDK :cite:`AndroidNDK`, as far as an SDK that
       is there already lacks them
     - A JDK of version 17 or later, unzip
   * - ``mobile/ios/tools.sh``
     - ``~/.unicon/ios``
     - The libraries only
     - A Mac with Xcode, CMake

All need curl and tar. Each also builds the libraries that graphics need
for its target: SDL3 :cite:`SDL3`, FreeType, libjpeg-turbo and libpng, at
fixed versions whose sources are checked against their SHA-256 sums.
Google's installer asks to accept the license of the Android SDK.
``configure`` itself downloads nothing. To use another directory, give it
to the script and to the option:

.. code-block:: sh

   sh mobile/web/tools.sh /opt/web-tools
   ./configure --enable-web=/opt/web-tools

The options change nothing in the build for the desktop. They need a
64-bit system, since icode is made for the word size of the Unicon that
makes it. ``make`` puts each run-time system in the directory
``targets/<target>``, and ``make install`` copies that directory to
Unicon's library directory. A user who only makes pages and apps needs no
C compiler; for Android apps the SDK's packaging tools and the JDK are
used, for iOS apps Xcode.

.. _sec-use-web:

2.2 Web Pages
-------------

::

   unicon -web [options] program.icn ... [file | directory ...]

Arguments that end in ``.icn`` or ``.u``, and names whose ``.icn`` file
exists, are the program. The others are the files that it opens; a
directory stands for all the files in it but those whose names begin with
a period. The files are in the current directory or below it and keep
their names, so the program opens them by the names that it uses on the
desktop. The other options of ``unicon`` keep their meaning, but ``-c``,
``-C``, ``-shared``, ``-x``, ``-E``, ``-y`` and ``-MM`` cannot be used
with a target.

.. list-table:: Options of -web
   :header-rows: 1

   * - Option
     - Meaning
   * - ``-o page.html``
     - The name of the page (default: the first source file's name with
       ``.html``)
   * - ``-name "My Game"``
     - The title of the page
   * - ``-icon icon.png``
     - The picture that the browser shows beside the title
   * - ``-opus 48k``
     - The sounds in WAV files are packed as Opus at that bit rate, a
       tenth of the size or less, and keep their names for ``PlayAudio()``.
       Needs the program ``ffmpeg``

.. _sec-use-app:

2.3 Apps for Android and iOS
----------------------------

::

   unicon -apk [options] program.icn ... [file | directory ...]
   unicon -ios [options] program.icn ... [file | directory ...]

.. list-table:: Options of both
   :header-rows: 1

   * - Option
     - Meaning
   * - ``-o name``
     - The name of what is made: a file for ``-apk``, a directory for
       ``-ios``
   * - ``-name "The Game"``
     - The name under the app's icon
   * - ``-id org.example.game``
     - The app's identifier (default ``org.unicon.program``)
   * - ``-version 1.2``
     - The version that users see, numbers with dots (default 1.0)
   * - ``-build 7``
     - An integer that grows with every release (default:
       ``major*10000 + minor*100 + patch`` of the version)
   * - ``-orientation landscape``
     - ``landscape`` or ``portrait``; ``any``, the default, takes the
       orientation of the size that the program opens its window with
   * - ``-immersive``
     - The system's bars are hidden from the start of the app, not only
       when it opens its window
   * - ``-icon icon.png``
     - The app's icon, a square PNG file, 192 pixels or more for Android
       and 1024 for iOS (default: a placeholder)
   * - ``-category game``
     - The kind of app: ``game``, ``audio``, ``video``, ``image``,
       ``social``, ``news``, ``maps`` or ``productivity``

.. list-table:: Options of -apk
   :header-rows: 1

   * - Option
     - Meaning
   * - ``-run``
     - Install the app on the connected device or emulator, start it, and
       show what it writes
   * - ``-abis arm64-v8a``
     - The processor types: ``arm64-v8a``, that of devices, and
       ``x86_64``, that of the emulator on a PC (default: both)
   * - ``-permissions INTERNET``
     - What the app may do beyond its own files, by Android's names with
       commas between them. ``open()`` with a network mode needs
       ``INTERNET``
   * - ``-iconback back.png``
     - A second layer, behind the picture of ``-icon``
   * - ``-release``
     - An app to give to others, which cannot be debugged
   * - ``-bundle``
     - A release as an app bundle, ``program.aab``, the file that Google
       Play takes
   * - ``-keystore file``, ``-keyalias name``
     - The key that signs a release or a bundle. Its password is asked for
       unless the environment variable ``UNICON_KEYSTORE_PASSWORD`` has it.
       A file without a key is left unsigned: no device installs it, and
       Google Play does not take it
   * - ``-project``
     - A Gradle project in place of the app, in the directory
       ``program-android``, for Android Studio and for Java code of one's
       own
   * - ``-sdk dir``
     - The Android SDK

.. list-table:: Options of -ios
   :header-rows: 1

   * - Option
     - Meaning
   * - ``-team ID``
     - The development team that signs the app
   * - ``-run``
     - Build the app for the simulator, start it there, and show what it
       writes

Without ``-release`` an Android app is signed with the debugging key of
the user's SDK, which is enough for the user's own devices. An iOS app
is always signed by Xcode, with an Apple account.

An app for Google Play is made with a key of the developer, the upload
key, which a program of the JDK makes once:

::

   keytool -genkeypair -keystore upload.keystore -alias upload \
      -keyalg RSA -keysize 4096 -validity 10000
   unicon -apk -bundle -keystore upload.keystore -keyalias upload \
      -id org.example.game -version 1.0 -category game \
      game.icn sounds images

Google Play makes the APK for each type of device from the bundle and
signs it with a key that it keeps. The identifier of an app cannot be
changed after the first upload, and each upload needs a higher build
number.

.. _sec-use-warn:

2.4 Warnings
------------

``unicon`` warns where the program calls ``system()``, ``exec()``,
``fork()``, ``loadfunc()``, ``spawn()`` or ``fetch()`` and the target
cannot run it. It makes the page or app nevertheless, since the program
may not reach the call there:

::

   unicon: warning: tool.icn: system() runs nothing in a web page

What a call of ``open()`` asks for is known only when the program runs, so
there is no warning for a network connection or a DBM file.

.. _sec-run:

3. How a Program Runs
=====================

::

        web page              Android app             iOS app
   +------------------+   +------------------+   +------------------+
   |  page, script    |   |  Java activity   |   |  (SDL's main)    |
   +------------------+---+------------------+---+------------------+
   |                          host program                           |
   +-----------------------------------------------------------------+
   |        libunicon: interpreter, functions, garbage collector    |
   +------------------+---+------------------+---+------------------+
   | SDL3, WebGL 2    |   | SDL3, OpenGL ES  |   | SDL3, OpenGL ES  |
   +------------------+   +------------------+   +------------------+
     WebAssembly            arm64, x86_64          arm64

.. _sec-run-interp:

3.1 The Interpreter
-------------------

The interpreter of a target is the interpreter of ``iconx``. It is
compiled from the same source, without a change in its main loop, into
libunicon :cite:`UTR33`, the run-time system as a library with a C
interface. The compiler produces WebAssembly :cite:`WebAssembly` for a
page and machine code for a phone. Nothing translates the icode further:
no JavaScript, Java or Swift is made from the program.

A packaged program is therefore the same on every target, and the icode
in it the same that the desktop runs. The differences lie below the interpreter,
in the places where it asks the system for something: a stack for a
co-expression, a window, the time, a file.

.. _sec-run-host:

3.2 The Host Program
--------------------

A host program in C, the same source for all targets, connects libunicon
with the system. Its core is these calls of the C interface:

.. code-block:: c

   unicon_options opts = {0};
   unicon_program prog;
   unicon_value args, r = NULL;

   opts.progname = icode;
   unicon_init(&opts);                      /* the run-time system */
   prog = unicon_load(icode);               /* the program's icode */
   args = unicon_list(NULL, 0);             /* main()'s argument */
   switch (unicon_call(unicon_proc(prog, "main"), &args, 1, &r)) {
      case UNICON_EXIT:  return unicon_exitstatus();
      case UNICON_ERROR: return 1;
      default:           return 0;
      }

``main()`` gets an empty list of arguments. When it returns, or the
program ends itself or with a run-time error, the call returns to the
host, which ends the process with the program's exit status.

The rest of the host prepares what a program expects to find. It makes the
package the current directory and sets the environment variables; on
Android it also sends output to the log and runs the program on a thread
with a large C stack. The sections on the targets describe these.

.. _sec-run-package:

3.3 The Package
---------------

All targets begin with the same package: the icode file, the program's
files, and a list of both, ``unicon.assets``:

::

   unicon-assets 1 1766512050.402117
   game
   images/ship.png
   sounds/shot.wav

The first line ends with a stamp, the time of packaging in seconds and
microseconds, which differs from one package to the next. The second line
is the icode file, without the part for the shell that starts it on a
desktop. ``unicon -package`` writes the package as a directory
and stops there. The host program is an ordinary C program on a desktop
system too, so a package can be run and debugged there. With a build
that has ``--enable-libunicon``, and ``RT`` the name of its directory
``rt``:

.. code-block:: sh

   unicon -package game.icn images sounds      # game-package
   cc -I$RT/include -o apphost mobile/host/main.c \
      $RT/lib/libunicon.a $(cat $RT/lib/libunicon.libs) -rdynamic
   ./apphost game-package

``-web`` stores the package in the page, ``-apk`` in the ``assets`` of
the APK, and ``-ios`` in the app bundle. On all of them the program's
current directory is the package while it runs.

.. _sec-run-files:

3.4 Files That a Program Writes
-------------------------------

A program that keeps something from one run to the next, such as a score
or its settings, writes it to the directory that the environment variable
``UNICON_APPDATA`` names. The variable is set on every target, and the
directory exists. On a desktop it is not set, so a program chooses a
place of its own there:

::

   place := (getenv("UNICON_APPDATA") | ".") || "/scores.txt"

On Android and iOS a picture written to the directory that
``UNICON_PICTURES`` names is given to the user. Android moves it to the
user's pictures, in an album with the app's name, and iOS shows it in the
app's folder in Files. A game can save what the window shows:

::

   place := (getenv("UNICON_PICTURES") | ".") || "/game-" || &now || ".jpg"
   WriteImage(place)

The packaged files are not a place for either. They are replaced when an
app is updated, are read-only on iOS, and are in memory in a page.

.. _sec-web:

4. Web Pages
============

.. _sec-web-page:

4.1 The Page
------------

A page is one HTML file. It contains the host program with libunicon,
compiled to WebAssembly, Emscripten's JavaScript for it, four fonts, and
the package. Each file is the text of a ``script`` element in base64;
``data-gzip`` marks one that is compressed:

.. code-block:: html

   <script type="text/plain" data-file="/program/game" data-gzip>
   H4sIAAAAAAACA+19CXwURfZ/90wyCQnhvs+BcCM4IYDcJhACREKIBBAUhMlk...
   </script>

A page without a program, ``page.html``, is what ``--enable-web`` builds.
``unicon -web`` writes the program's elements and title into it. A small
page has about 2 MB, of which 1.9 MB are the run-time system and the
fonts.

When the page is opened, its script unpacks the files into a file system
in memory, and starts the host program. No server is involved: the page
works from a disk.

.. _sec-web-memory:

4.2 Memory
----------

The page uses WebAssembly's 64-bit memory. A pointer and a word of
Unicon have 64 bits there as on a desktop, and that is what lets icode
made by a 64-bit Unicon run unchanged. The memory grows as the program
allocates; a small 3D program has about 100 MB in use.

.. _sec-web-coexpr:

4.3 Co-expressions
------------------

On a processor ``@`` switches from one co-expression to another with a few
machine instructions that store the registers and load another stack
pointer. WebAssembly keeps calls and local variables on a stack that
belongs to the engine, and a program can neither read nor change where
that stack is.

Unicon uses JavaScript Promise Integration, JSPI :cite:`JSPI`, there. A
call that enters WebAssembly through a function marked *promising* runs
on a stack of its own. A call from there to a JavaScript function marked
*suspending*, which returns a promise, suspends that stack until the
promise is resolved. Unicon's context switch, 87 lines for this system,
uses both:

- The first activation of a co-expression enters its code through a
  promising function, which gives it a stack.
- ``coswitch()`` is a suspending function. It returns a promise for the
  co-expression that is left, and stores the function that resolves it.
  It then resolves the promise of the one that is entered, which goes on
  where it was suspended.
- When the garbage collector frees a co-expression, its promise is
  forgotten, and the engine frees the stack.

C variables whose address is taken are on a second stack, in the
program's memory. That one is Unicon's own, as elsewhere, and each
co-expression has 128 KB for it. The memory of a page is in use from the
moment it is allocated, so this is less than on a desktop, where the
system provides memory when it is first touched.

One switch takes about a microsecond with few co-expressions alive, and
18 microseconds with 5,000 [#speed]_. ``setjmp()`` and ``longjmp()`` are
built on WebAssembly's exceptions, because no JavaScript may be on a
stack that is suspended.

.. [#speed] The times in this section were measured with Chrome 159 on a
   Linux machine with four processor cores.

.. _sec-web-wait:

4.4 Waiting
-----------

A browser shows what was drawn, and delivers events, only when no script
is running. Waiting therefore suspends the program in the same way as a
context switch and gives control to the browser, and a program keeps its
main loop as it is:

- Showing a frame suspends the program until the browser's next
  animation frame. A program that draws all the time therefore runs at
  the display's refresh rate. A hidden page gets no animation frames, so
  its program rests.
- ``Event()``, ``Pending()``, ``WSync()``, ``delay()`` and ``select()``
  with a window suspend the program until there is something to do or the
  time is over.

A program that computes for long without any of these holds up the page
for that time.

.. _sec-web-browser:

4.5 What the Browser Provides
-----------------------------

**Graphics.** Unicon's SDL graphics draw into a ``canvas`` element of the
size that the program asked for. 3D windows use WebGL 2
:cite:`WebGL2`, which is OpenGL ES 3.0 for a browser. Windows that the
program opens while that one is open are shown in front of it, as
:ref:`section 7.1 <sec-screen-window>` describes; for one that does not fit
there, the canvas grows. The fonts in the page serve the families
``mono``, ``sans``, ``serif`` and ``typewriter``.

A browser draws in a process of its own. An OpenGL call that returns a
value waits until that process has caught up, so the run-time system asks
for errors and for the state of a framebuffer only when its size or format
is new. It gives a shader program only the values that have changed since
the last draw with it.

**Sound** goes through SDL to the browser's audio. Browsers play none
before the user has pressed a key or clicked in the page.

**Text.** What the program writes to standard output and standard error
appears below the canvas. Standard input is empty.

**Saved files.** ``UNICON_APPDATA`` names a directory whose files the page
copies to a database of the browser, IndexedDB, a moment after the
program closes a file, and reads from there when it is opened. The
database belongs to the page's title and the server that it came from.

**Speed.** With ``?stats`` at the end of its address a page shows its
frame rate and the program's own time in a frame. In seven small
benchmarks of the interpreter, a page took 1.5 to 6 times as long as
``iconx`` on the same machine; a busy scene of a 3D game took a little
more than twice as long, without the work of the graphics card.

.. _sec-web-versions:

4.6 Browsers
------------

A page needs JSPI and 64-bit memory. By the browsers' documentation the
first versions with both are:

.. list-table::
   :header-rows: 1

   * - Browser
     - Version
   * - Chrome, Edge
     - 137
   * - Firefox
     - 153
   * - Safari
     - 27.3

The page says so where JSPI is missing. Without 64-bit memory the browser
reports the error. :ref:`Section 10 <sec-test>`
lists what was tested.

.. _sec-android:

5. Android Apps
===============

.. _sec-android-app:

5.1 The App
-----------

An APK made by ``unicon -apk`` contains:

- ``libmain.so``, the host program and libunicon in one library, and
  ``libSDL3.so``, for each processor type;
- ``classes.dex``, the Java half: SDL's activity, and the class
  ``UniconActivity`` that extends it;
- the package, in ``assets``;
- the manifest and the resources, with the app's name and icon.

The libraries and the Java classes come from the build of Unicon. The
command only writes the manifest and packs, aligns and signs the file,
which takes a few seconds. A small program is a file of 3 MB for one
processor type and 5 MB for both. Android 10, API level 29, is the oldest
version that runs it.

SDL's activity creates the window, receives touches and keys, and calls
the host's ``main()``. ``UniconActivity`` adds to it: it hides the
system's bars for ``-immersive``, asks for the display's highest refresh
rate, passes on the back button and the back gesture as a key, gives the
user the pictures that the program makes, and keeps the reason when the
app ended with an error (:ref:`section 5.4 <sec-android-end>`).

.. _sec-android-files:

5.2 Files and Output
--------------------

The files in an APK are not files of the file system, and ``open()``
cannot reach them. The host copies the package to the app's internal
storage when the list there differs from the one in the APK, that is, on
the first start and after an update. The program then opens ordinary
files. An update replaces the files of the earlier version, and leaves
alone what the program wrote itself. A backup of the device takes
``UNICON_APPDATA`` and not the copy of the package.

Standard output and standard error of an app are discarded by the system.
The host sends both to the system's log, a line at a time, under the tag
``unicon``, where ``unicon -apk -run`` and ``adb logcat -s unicon`` show
them.

The app's manifest asks for the permission ``VIBRATE``, for ``Alert()``,
and for those given with ``-permissions``, such as ``INTERNET``, for
``open()`` with a network mode. Android grants these two without a
question to the user. One that the user has to be asked for, such as that
for the camera, needs Java code, and so a project (``-project``).

A bundle has the same parts as an APK in another arrangement, with the
manifest and the resources as protocol buffers. ``aapt2`` writes those,
and ``unicon`` the few that describe the libraries and the format; Google's
own tool for bundles is not needed.

.. _sec-android-stack:

5.3 The Program's Thread
------------------------

The run-time system uses the C stack for calls between Unicon and its
built-in functions, and for the garbage collector. The thread on which
SDL calls ``main()`` has the stack of a Java thread, 1 MB. The host runs
the program on a thread of its own with 64 MB, of which the system
provides what is used. Co-expressions and Unicon threads have stacks of
their own and work as on Linux.

.. _sec-android-end:

5.4 Leaving, Returning and Ending
---------------------------------

When the user leaves the app, the program waits where it next handles
events, and goes on when the user returns. If the system took the OpenGL
context away meanwhile, the run-time system makes it again, with the
textures, models and shaders that the program had loaded, and draws the
window. When the program ends, the app closes.

All that a user sees of a run-time error is that the app closes. When a
run ended with a run-time error, a crash or an exit status other than 0,
or the system stopped the app while it was shown, the next start finds
the file ``stopped.txt`` in the directory ``UNICON_APPDATA``. Android 10
records no reasons, so there the file is written only after a run-time
error. It has the version of the app that ended, and the new one after an
update, the device, the reason, the C stack of a crash on Android 12 and
later, and the last lines of output, which include the message and the
traceback of a run-time error. The host keeps the output of the program
in ``output.txt`` in the same directory;
a program has other names for its own files. It may show the reason:

::

   procedure last_error()
      local name, f

      name := \getenv("UNICON_APPDATA") || "/stopped.txt" | fail
      f := open(name) | fail
      while write(read(f))
      close(f)
      remove(name)
   end

.. _sec-ios:

6. iOS Apps
===========

The iOS target runs on an iPad and in the simulator of Xcode 27. The
simulator draws OpenGL on the processor, so 3D takes seconds for a frame
there; on an iPad with iPadOS 26.6, a 3D game draws about 90 frames a
second when it does not wait for the display.

Showing a frame waits until the display was refreshed since the frame
before, as on Android. ``UNICON_VSYNC=0`` in the environment turns that
off.

``unicon -ios`` writes an Xcode project. Its one library,
``libuniconapp.a``, has the host program, libunicon, SDL and the image and
font libraries, once for devices and once for the simulator. The project
links it, adds the package to the app bundle, and signs the app; there is
no code in the project to compile but an empty C file, which Xcode asks
for. iOS 15 is the oldest version that runs it. The project may be
written again with the same command after the program changed.

The program's files are ordinary files in the app bundle, so they are
read in place and cannot be written. The program runs on the app's main
thread, where iOS requires graphics to be. The project sets the size of
that thread's stack to 16 MB.

An app has the fonts of the portable families in it, since iOS keeps its
own font files to itself: Source Code Pro for ``mono`` and ``fixed``, and
the Nimbus fonts for ``sans``, ``serif`` and ``typewriter``, each with bold
and italic. They cover the Western European languages. A program that
writes others brings a font file in the directory ``fonts``.

Output goes to the console, and an app that ends with an error shows the
end of it on the screen.

iOS does not let an app start a process, load code that is not part of
it, or write executable memory. The interpreter does none of these;
functions of Unicon that do fail there
(:ref:`section 8 <sec-differ>`).

.. _sec-screen:

7. The Screen of a Phone
========================

.. _sec-screen-window:

7.1 Windows
-----------

A phone gives a program one window that fills the screen, and one OpenGL
context to draw in it:

- The first window that the program opens, 2D or 3D, is that window.
- Every other one, such as a dialog, is shown in front of it, in the
  middle, or where ``pos`` puts it beside the ``pos`` of the first. It has
  a title bar. The user moves it by the bar, closes it with the box at the
  end of the bar, and with ``resize=on`` gives it another size by its lower
  right corner. With ``titlebar=off`` it has no frame. The window that was
  clicked or touched last is in front, and gets the keys. The first window
  stays behind the others.
- A window that is larger than the screen is drawn smaller, so that all of
  it is seen. Its size and the positions in it are what they are in a
  window that fits.
- The size that the program asks for chooses only whether the window is
  upright or on its side. ``WAttrib()`` tells the size that it has. With
  ``resize=on`` the window turns with the device, and the program gets a
  ``&resize`` event.
- On a dense screen a pixel of Unicon is several of the device's, so text
  and lines of a program for the desktop keep a readable size.
- An app made with ``-orientation landscape`` or ``portrait`` keeps that
  orientation whatever the size.
- No on-screen keyboard appears. The keys of a connected keyboard are
  reported as on a desktop; a program that needs text otherwise draws keys
  of its own.
- The back button of Android is the Escape key.
- A font file ``Name.ttf`` packed in the directory ``fonts`` is
  ``Font(w, "Name,20")`` on every target.

A desktop build with SDL and 3D graphics works in the same way when the
environment variable ``UNICON_ONEWINDOW`` is 1, so that a program can be
tried before it is on a phone. The mouse stands for a finger.
``UNICON_SAFEAREA=left,top,right,bottom`` then takes that many pixels off
the sides of the safe area (:ref:`section 7.3 <sec-screen-area>`), as a
notch does.

.. _sec-screen-touch:

7.2 Touch
---------

Without any change in the program the first finger on the screen is the
mouse: it presses, drags and releases the left button. Further fingers
are ignored.

A window whose ``inputmask`` attribute has the letter ``t`` reports every
finger, as ``&lpress`` when it goes down, ``&ldrag`` when it moves and
``&lrelease`` when it lifts, with ``&x`` and ``&y``. The keyword
``&finger`` tells the fingers apart. A finger has the lowest number from 1
that is free when it goes down, and keeps it until it lifts. A mouse is
finger 0, so a program written for fingers also works with a mouse. A
touch that the system takes away, as when a notification is pulled down,
is released at ``&x`` and ``&y`` of -1.

The following program paints with all fingers at once, and keeps the
picture for the next time. It uses ``inputmask=t``, ``&finger``, ``dpi``,
``safearea`` and ``UNICON_APPDATA``, and is the same source on a desktop,
in a web page, and in an app:

.. literalinclude:: utr36/paint.icn
   :language: unicon

.. figure:: utr36/paint.png
   :alt: Two curves and a straight line on a white window

   Two fingers and the mouse, in a web page.

Buttons, sticks and gestures for games are classes of the package
``game``, described in UTR 34.

.. _sec-screen-area:

7.3 The Size and the Clear Part of the Screen
---------------------------------------------

Controls for fingers are sized in inches. ``WAttrib(w, "dpi")`` is the
number of the window's pixels in an inch. It is nominal, the size at which
the system wants things to appear: on Android 160 times the display's
scale, divided by the number of the device's pixels in a pixel of the
window; 163 on an iPhone and 132 on an iPad; with SDL graphics on a desktop
96 times the display's scale. X11 graphics give the resource ``Xft.dpi``,
or 96.

Screens have notches, rounded corners, and bars of the system. The
window is the part of the screen that is clear of them, and what
surrounds it is black. With ``fullscreen=on``, given to ``open()`` or
set later, the window is the whole screen, and ``WAttrib(w,
"safearea")`` is the clear part of it, as ``WxH+X+Y``. A scene can then
reach the edges of the screen while its controls stay inside. When the
clear part changes, as when the device is turned over, the window gets a
``&resize`` event, even if its size is the same. On a desktop, in a web
page, and before Android 11, ``safearea`` is the whole window. Displays
with a notch have been tried only with ``UNICON_SAFEAREA``.

Both attributes can only be read; setting one is run-time error 147.

.. _sec-screen-alert:

7.4 Alert()
-----------

``Alert(w, volume)`` vibrates on a phone. ``volume``, from 0 to 100 with a
default of 50, is the strength, and on Android also the length, from 10
to 120 milliseconds. On a desktop it sounds the bell as always. That a
device vibrates has not been tested yet.

.. _sec-screen-sensors:

7.5 Sensors
-----------

``getsensor(s)`` returns the last values of a sensor as a list of reals.

.. list-table:: Sensors
   :header-rows: 1

   * - Name
     - Values
   * - ``"tilt"``
     - How the device is held, two angles in degrees. The first, from -90
       to 90, is 0 when the left and right side of the screen are at one
       height, and grows as the right side goes down. The second is 0 when
       the device lies on its back, 90 when it stands upright, and beyond
       that when it leans over the user
   * - ``"acceleration"``
     - Meters per second squared along x, y and z. It includes gravity: a
       device that lies on its back has 9.8 along z
   * - ``"rotation"``
     - The speed at which the device turns about x, y and z, in degrees
       per second, positive when counter-clockwise as seen from the
       positive end of the axis

The axes are those of the screen as the user sees it, x to the right, y up
and z toward the user, and turn with the picture when the system turns it.

::

   if t := getsensor("tilt") then
      ship.turn(t[1] / 30)          # steer by turning the phone

Angles for steering forward and back are best taken from the way the user
holds the device at the start. ``tilt`` follows a change within a tenth of
a second, so that a shake does not count as tilt.

``getsensor()`` generates the names of the sensors that the device has.
``getsensor(s)`` fails if it does not have ``s``, or has no value yet. A
sensor starts at its first use, which waits up to a quarter of a second
for a value; a program asks again in each round of its loop. A value that
is not a string is run-time error 103.

Sensors are read with SDL graphics on Android, iOS and Windows, and in web
pages. Other systems have none. A browser gives a page its sensors only if
the page comes from a file or over ``https``, and Safari on an iPhone or
iPad asks the user for permission at the first touch after the first use;
until then the function fails. Location, camera and microphone are not
sensors in this sense.

.. _sec-differ:

8. What Differs between the Systems
===================================

.. list-table:: What works where
   :header-rows: 1

   * - Facility
     - Linux
     - Web page
     - Android
     - iOS
   * - Standard input
     - as given
     - empty
     - empty
     - empty
   * - Standard output and error
     - as given
     - below the canvas
     - the system's log
     - Xcode's console
   * - Windows
     - any number
     - one
     - one
     - one
   * - Co-expressions
     - yes
     - yes
     - yes
     - yes
   * - ``spawn()`` and thread functions
     - yes
     - the program stops
     - yes
     - yes
   * - ``open()``, ``remove()``, ``mkdir()`` on files
     - yes
     - yes, in memory
     - yes
     - yes, not in the package
   * - Files kept in ``UNICON_APPDATA``
     - the variable is not set
     - yes, in the browser
     - yes
     - yes
   * - TCP and UDP, ``open()`` with mode ``n``
     - yes
     - the program stops
     - yes
     - yes
   * - TLS and SSH
     - if configured
     - no
     - no
     - no
   * - ``system()``, and ``open()`` of a command
     - yes
     - no
     - yes, Android's commands
     - no
   * - ``fork()``, ``exec()``
     - yes
     - no
     - ``fork()``, and ``exec()`` after it
     - no
   * - DBM files, ``open()`` with mode ``d``
     - yes
     - no
     - no
     - no
   * - ``loadfunc()`` and ``$C``
     - yes
     - no
     - no
     - no
   * - Sound
     - yes
     - after the first key or click
     - yes
     - yes
   * - ``Alert()``
     - sound
     - no
     - vibrates
     - vibrates
   * - Fonts
     - installed ones
     - four in the page
     - the device's
     - four families in the app

The columns for Linux, web pages and Android are the results of a test
program, run in Chrome and on an emulator of Android 11. The column for
iOS follows from the system's documentation and has not been tested.

A missing facility is reported as the function reports any failure:
``open()`` fails, ``system()`` fails or gives a status other than 0,
``loadfunc()`` is run-time error 216, and ``open()`` of a DBM file is
run-time error 1045.

A program is in a web page when ``&host`` is ``"emscripten"``, the name
that a page's C library gives, and in a page or an app when
``getenv("UNICON_APPDATA")`` succeeds. What may fail is best tried, with
``&error`` set so that a run-time error becomes a failure. ``spawn()``
and network connections in a page are the exception: they stop the
program, so it has to ask for ``&host`` first.

.. _sec-build:

9. How a Target Is Built
========================

.. _sec-build-steps:

9.1 The Steps
-------------

``make`` builds the targets after Unicon itself, since a target is made
with the tools of the native build. For each target it

1. configures and builds libunicon for the other system, once for each
   processor type, as described in UTR 33 for a cross build,
   with the options of the native build that a compiled program depends
   on: ``unicode``, ``pattern``, ``multiprograms``, ``inline-generators``
   and ``ovld``;
2. checks that libunicon has the libraries for graphics, since
   ``configure`` goes on without one that it cannot use;
3. links it with the host program;
4. writes what ``unicon`` needs to ``targets/<target>``.

The first target takes one to two minutes, and a later ``make`` only what
has changed.

.. _sec-build-new:

9.2 Adding a Target
-------------------

A target consists of these parts, where ``name`` is that of its
``configure`` option:

.. list-table::
   :header-rows: 1

   * - Part
     - What it does
   * - ``UNI_TARGET([name], [option], [what])`` in ``configure.ac``, and
       ``name_tools`` in ``Makedefs.in``
     - Declares ``--enable-name[=DIR]``
   * - ``mobile/name/tools.sh``
     - Installs the tools; ``mobile/libraries.sh`` builds the libraries
       for it
   * - ``mobile/name/target.sh``
     - Defines ``target_check`` and ``target_build``, which
       ``mobile/build.sh`` calls. The second writes ``target.conf`` last,
       which marks the target as complete
   * - ``uni/unicon/option.icn``
     - Has a procedure, which ``target_list()`` calls, that returns a
       ``target`` record: the option of ``unicon``, the target's directory,
       the ``configure`` option, the end of the result's name, the options
       of its own, a warning for each function that the system does not
       have, and the procedure that makes the result from a package

The translator collects the files, checks and warns, and makes the
package in the same way for every target.

.. _sec-test:

10. Testing
===========

.. list-table:: What has been tested
   :header-rows: 1

   * - Target
     - Tested
     - Not tested
   * - Web page
     - Chrome 158 and 159 on Linux, and a 3D game in a browser on a Mac:
       text, 2D and 3D graphics, co-expressions, two fingers, saved
       files. In Node.js, 170 of the 199 programs of Unicon's test suites
       that were run there pass; the others need arguments, processes,
       threads, sockets, C libraries, deep recursion or sound
     - Firefox, Safari, Windows, browsers on phones, sound by ear
   * - Android
     - Android 11 on an emulator, x86_64: files, errors, co-expressions,
       threads, deep recursion, 2D and 3D graphics, sound, touch. A 3D game
       on a phone with arm64
     - Tablets, vibration, displays with a notch
   * - iOS
     - The build on a Mac; programs with text, 2D windows, dialogs and a
       keyboard in the simulator of an iPad; a 3D game with touch and
       sound on an iPad
     - iPhones, sensors, vibration, the App Store

``mobile/test/apptest.icn`` is a program that tries on a device what an
app relies on. The phone's window model is part of the tests in
``tests/opengl``, which run on a desktop with ``UNICON_ONEWINDOW`` and
with OpenGL ES.

.. _sec-limits:

11. Licenses and Limits
=======================

**Licenses.** A page or an app is given to others with parts that have
licenses of their own: Unicon's run-time system under the GNU Library
General Public License, as ``COPYING`` says for programs written in
Unicon; SDL and zlib under the zlib license; libpng under its own; and
FreeType and libjpeg-turbo under licenses that ask for a sentence of
credit, which ``mobile/README.md`` quotes. An app has the texts of these
licenses in the file ``unicon.licenses.txt`` beside the program, and a
page shows them with ``?licenses`` at the end of its address. A page also
contains Emscripten's C library and script, under the MIT license. A page
and an iOS app have fonts in them: Source Code Pro, under the SIL Open Font
License, and the Nimbus fonts, under the terms in ``dat/fonts``. GDBM, which ``open()`` uses for
DBM files, is under version 3 of the GNU General Public License. Its
terms would apply to the whole app, so it is not part of any target.

**Limits.**

- A page or an app has one program. It cannot load others with ``load()``
  unless they are among its files.
- libunicon for a target has none of the optional libraries of the desktop
  but those for graphics: no TLS, SSH, ODBC or foreign function
  interface.
- ``&features`` lists what the run-time system was compiled with. In a
  page it includes threads, pipes and the ``system()`` function, which do
  nothing there.
- The files that a program opens add to the size of the page or app. A
  page also has them in memory.
- In a page the main program's C stack has 4 MB. Recursion through
  suspended built-in generators, such as ``find()``, ends at about 2,500
  levels with an error of the browser.

.. _sec-license:

License
=======

Permission is granted to copy, distribute and/or modify this
document under the terms of the GNU Free Documentation License,
Version 1.2 or any later version published by the Free Software
Foundation; with no Invariant Sections, no Front-Cover Texts, and
no Back-Cover Texts. The license is available at
`https://www.gnu.org/licenses/fdl-1.2.html <https://www.gnu.org/licenses/fdl-1.2.html>`_.

References
==========

.. bibliography:: utr36.bib
