# Unicon programs as web pages

`unicon -web` makes a web page of a program:

```
unicon -web game.icn sounds images scores.txt
```

compiles `game.icn` and writes `game.html`, one file with the program, the
files it opens and the Unicon run-time system. A browser opens it from the
disk or from any web server; nothing is installed and nothing runs on the
server. A page has about 2 MB plus the program's files.

## Building Unicon with it

The run-time system for web pages is built with Unicon, by a configure
option. The compiler for it, Emscripten, and the libraries that graphics
need are installed once for all builds:

```
sh mobile/web/tools.sh
./configure --enable-web
make
```

`tools.sh` downloads them into `~/.unicon/web`, about 2 GB, and builds the
libraries there, which takes some minutes. It needs `curl`, `tar`, Python 3,
CMake, and Ninja or make. To use another directory, name it to both:

```
sh mobile/web/tools.sh /opt/unicon-web-tools
./configure --enable-web=/opt/unicon-web-tools
```

The directory's name has no spaces.

`--enable-web` needs a 64-bit build. It leaves the rest of the build as it is
and goes with any other option. The result is the file
`targets/web/page.html`, which `make install` puts in
`<libdir>/unicon/targets/web`. Making a page takes neither Emscripten nor a C
compiler.

Beside the packages of Unicon for Debian, Ubuntu, Fedora and others, the
package `unicon-web` adds this file, and the Windows installer has it.

## The command

```
unicon -web [options] file.icn ... [file | directory ...]
```

Arguments that end in `.icn` or `.u` are the program, and so is a name whose
`.icn` file exists. The others are files for the page; a directory stands
for all the files in it and its subdirectories, less those whose names begin
with a period. The program opens them by the names given here, which are
relative to the current directory. In a page, capital and small letters in
the name of a file are always different, as they are not on macOS and Windows.

| Option | |
|---|---|
| `-o page.html` | the name of the page (default: the first source file's name with `.html`) |
| `-name "My Game"` | the title of the page (default: the first source file's name) |
| `-icon icon.png` | the picture that the browser shows beside the title, a PNG file |
| `-opus 48k` | pack the sounds in WAV files as Opus with that bit rate, a tenth of the size or less; needs the program `ffmpeg`. `PlayAudio()` plays them under the names that they have |

Other options of `unicon` have their usual meaning; `-B`, `-c`, `-C`,
`-shared`, `-x`, `-E`, `-y` and `-MM` do not go with `-web`.

`unicon` warns where the program calls a function that cannot work in a
page.

## Browsers

Co-expressions and waiting need JavaScript Promise Integration, by which
WebAssembly switches stacks, and the run-time system needs 64-bit memory:
Chrome and Edge 137, Firefox 153, Safari 27.3 or later. The page says so
where the first is missing.

## The program in a page

- Its window is a part of the page, with the size that it asks for. It can
  open one window.
- 2D and 3D graphics work as with [SDL graphics](sdl-graphics.md); 3D is
  drawn with WebGL 2. A 3D window waits for the display's refresh at each
  frame.
- `write()` adds to the text below the window. A text without a new line at
  its end, such as a prompt, shows after `flush(&output)`. Standard input is
  empty.
- `Event()`, `delay()`, `WSync()` and the like give control back to the
  browser. A program that computes for long without any of them holds the
  page up for that time.
- The page has the four fonts for the families mono, sans, serif and
  typewriter. A font file `Name.ttf` packed in the directory `fonts` is
  `Font(w, "Name,20")`. The four have the letters of the Western European
  languages; 3D text takes any other character from the packed fonts, and
  joins the letters of Arabic.
- What the program writes in the directory that the environment variable
  `UNICON_APPDATA` names stays in the browser, for that page's title and
  web server. It is saved a moment after the program closes the file. Other
  files are in memory, and gone when the page is closed.
- `PlayAudio()` plays WAV and Opus files.
- There are no other programs, threads, C libraries or network connections:
  `system()`, pipes and `loadfunc()` fail, and `spawn()` and network
  connections stop the program.
- There are no database files (`open()` with mode `"d"`).
- A co-expression has 128 KB of memory, all of it in use while the
  co-expression exists. That is enough for about 300 levels of recursion in
  it, or 150 through a generator, and more end in run-time error 301.
- In `&main`, recursion through suspended built-in generators such as
  `find()` ends at about 2,500 levels with the browser's own error, which the
  page shows.

## What a page contains

A page is given out with parts that have licenses of their own. The page has
their texts, and shows them with `?licenses` at the end of its address, as in
`game.html?licenses`.

| | License |
|---|---|
| the Unicon run-time system | the GNU Library General Public License, as `COPYING` says for programs written in Unicon; GDBM, which has other terms, is not in a page |
| SDL, zlib | the zlib license |
| libpng | the libpng license |
| FreeType | the FreeType License: "Portions of this software are copyright The FreeType Project (www.freetype.org). All rights reserved." |
| HarfBuzz | the "Old MIT" license |
| libjpeg-turbo | the IJG and BSD licenses: "This software is based in part on the work of the Independent JPEG Group." |
| Opus | the BSD license: "Copyright 2001-2023 Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, Timothy B. Terriberry, CSIRO, Gregory Maxwell, Mark Borgerding, Erik de Castro Lopo, Mozilla, Amazon" |
| Emscripten's C library and script | the MIT license |
| Source Code Pro | the SIL Open Font License |
| Nimbus Sans, Roman and Mono | the GNU General Public License, version 2 or later, or the Aladdin Free Public License |

## Speed

With `?stats` at the end of its address, as in `game.html?stats`, the page
shows the frames in a second, the program's time for a frame, the time that
it slept in `delay()`, how many seconds each frame rate has lasted, and the
memory in use.

A 3D window with `buffer=off`, as windows open, draws the whole scene again
at every drawing function. `WAttrib(w, "buffer=on")` before a scene is set
up, and `Refresh(w)` for each frame, make it much faster.
