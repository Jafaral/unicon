:title: A Foreign Function Interface for Unicon
:author: Jafar Al-Gharaibeh
:trnumber: 31
:date: December 2026
:copyright: 2026, Jafar Al-Gharaibeh
:abstract: Unicon could call C only through functions written for
   it by hand, in a calling convention of its own. This report
   describes a foreign function interface in two layers. In the
   first, loadfunc() takes a third argument, the C prototype of
   a function in any shared library, and returns a procedure
   that calls it through libffi: no wrapper is written or
   generated and no C compiler is needed. In the second, C
   functions written in a $C block of a Unicon source file, or
   in a C file named by $include, are compiled by the translator
   and bound
   through the first layer. Integers of every width, reals,
   strings, numeric arrays and typed pointers are converted and
   checked. C structs are records, and a procedure can be passed
   where C takes a pointer to a function. A new optional
   argument of array() gives the elements of an array a C type.
   Every array that array() makes lives outside the block
   region and never moves, so C can work on it in place and
   keep pointers to it; list(n, 0) still makes its arrays in
   the block region. Other threads run and collect garbage
   while one is in C. The interpreter and the
   compiler behave the same.
:keywords: Unicon, foreign function interface, FFI, C, libffi,
   loadfunc, inline C, arrays, garbage collection, threads,
   technical report.
:docclass: report

.. _sec-intro:

1. Introduction
===============

This report describes the foreign function interface of Unicon:
what it is for, how to use it, how it is built, and what it does
not do yet. It is formatted as a Unicon Technical Report
:cite:`Jeffery:UTR15`.

The interface has two layers. The first is a third argument of
``loadfunc()``: the C prototype of a function in a shared
library. The second is C source in a Unicon program, in a
``$C`` block or a ``.c`` or ``.h`` file named by ``$include``,
which the
translator compiles and binds through the first layer. Two
additions to arrays serve both: ``array(n, x, ctype)`` makes an
array whose elements have a C type, and arrays made by
``array()`` no longer move.

The reference text is in the language reference of *Programming
with Unicon* :cite:`Jeffery:PwU`, under ``loadfunc()``,
``array()``, ``$C``, ``$include`` and run-time error 220. This
report gives the reasons, the details and the examples that do
not fit there. :ref:`Section 2.1 <sec-oldnew>` sets it beside the
earlier ways of calling C, and says when a C compiler is needed.

The prototype parser and the libffi call are in
``src/common/uffi.c`` and ``src/h/uffi.h``. ``loadfunc()``, the
library search and the conversion of arguments and results are
in ``src/runtime/fload.r``. Arrays are in
``src/runtime/rstruct.r``, ``fstruct.r`` and ``ralc.r``. The
``$C`` directive and the C side of ``$include`` are in
``uni/unicon/preproce.icn``, and ``uni/unicon/unicon.icn``
compiles their C. The tests are in ``tests/ffi``, and seven
example programs are in ``uni/cint``.

Every example in this report was run on the tree it describes,
on Ubuntu 24.04 (x86_64, gcc 13.3), and its output is pasted as
printed, except where the text says it was shortened.

.. _sec-motivation:

2. Motivation and history
=========================

**The two-argument loadfunc().** Unicon inherited ``loadfunc(lib,
name)`` from Icon. It loads a C function that was written for
it:

.. code-block:: c

   int func(int argc, descriptor argv[]);

The function gets the Unicon values themselves, converts them
with the macros of ``uni/icall/icall.h`` (``ArgInteger``,
``RetReal`` and the rest), puts its result in ``argv[0]``, and
returns 0 to succeed, -1 to fail or an error number. This is the
right tool for C that works on Unicon values, and the libraries
in ``plugins`` are built this way. But it is the wrong tool for
calling a function that already exists: for each one, somebody
writes a wrapper in C, compiles it into a shared library, and
installs it where the program can find it.

**The first $C.** The ``$C`` ... ``$Cend`` block was meant to
write those wrappers automatically. It began with a technical
report by U. Batchu :cite:`Batchu:CInterface` and was redone by
Kostas Oikonomou as a literate program, ``uni/cint/cip.nw``
:cite:`Oikonomou:cip`, added in 2012. A block listed C object
files and the prototypes of their functions; the parser wrote a
C wrapper for each, ran the C compiler, and emitted a call to
``loadfunc()``.

Much of today's design is his. The ``$C`` notation, a library
followed by the prototypes of its functions in braces, is the
one this report keeps. His parser told a ``const`` array
parameter from one that C may change, and copied a changed C
array back into the Unicon list after the call, which is what
a list passed for an array still does
(:ref:`section 5.3 <sec-arrayargs>`). For each function it wrote
a Unicon procedure that loads the C function at its first call,
the way a ``$C`` declaration is bound now
(:ref:`section 7 <sec-cblocks>`). He is also one of the authors
of ``icall.h``, whose macros the two-argument ``loadfunc()``
functions are written with; inline C that works on Unicon
values uses them too.

That code was never exposed at the language level. The
translator's preprocessor recognized ``$C`` and called the
parser, but the parser was only in ``uni/cint``, built into a
separate translator by a makefile of its own. A translator built
from the main source tree stopped at any ``$C`` block with
run-time error 106. Built by hand, the parser handled a few
types (``int``, ``double``, ``char``, and arrays followed by
their size); it compiled C as a side effect of preprocessing,
so no tool could preprocess a program without building it; and
the library it made was found only from the directory where it
was built.

**uniffi.** Brian Tiffin tried libffi from Unicon in 2016 and
2017, in the "Multilanguage" chapter of his book *Unicon
Programming* :cite:`Tiffin:UP`. His ``uniffi.c`` is a
two-argument ``loadfunc()`` function, ``native(name, type,
args...)``, that calls a C function by name. A constant gives
the result type, and each argument's C type comes from its
Unicon value: an integer is a ``long``, a real a ``double`` and
a string a ``char *``. A list ``[value, TYPE]`` overrides one
argument, to pass a real as a ``float`` or the address of a
copy of an integer. A second function, ``addLibrary()``, adds a
shared library to the ones searched. It replaced an earlier
version of his that set up the call in assembly for each
platform, and it was never part of the Unicon source tree. It
showed that libffi does the work of a wrapper for any function,
and its rule that C never changes a string in place holds here
too: a string goes to C as a copy, and C writes only into
arrays and records.

**Why libffi.** A C function can be called without a wrapper if
something else arranges the arguments the way the platform's
calling convention wants them. libffi :cite:`libffi` does that,
for every ABI that Unicon builds on, from a description of the
types made at run time. With it:

- no wrapper is generated, so the first layer needs no C
  compiler, no build step, and nothing installed beside the
  program;
- the prototype is the same C text that is in the library's
  header, so there is one notation, and it is one that C
  programmers already read;
- the run-time system does the conversions, so every type is
  checked in one place, the same way for every function.

libffi is a small library under the MIT license, packaged on
every platform where Unicon's CI runs.

.. _sec-oldnew:

2.1 What changed
----------------

The table sets the earlier ways of calling C beside this
interface.

.. list-table:: The old interfaces and this one
   :header-rows: 1

   * -
     - Before
     - Now
   * - Calling a function in an existing library
     - a wrapper in C for each function, written with ``icall.h``, compiled into a shared library and installed for the two-argument ``loadfunc()``
     - ``loadfunc(lib, name, prototype)`` or a ``$C`` declaration; nothing is compiled (:ref:`section 4 <sec-use>`)
   * - ``$C`` blocks
     - only in a separate translator built in ``uni/cint``; the translator of the main tree stopped with error 106
     - part of the translator, for the interpreter and ``iconc`` alike (:ref:`section 7 <sec-cblocks>`)
   * - Types
     - ``int``, ``double``, ``char``, and arrays followed by their size
     - integers of every width, ``_Bool``, ``float``, ``double``, strings, typed pointers, numeric arrays, structs as records, pointers to functions, and ``...`` (:ref:`section 4.2 <sec-protos>`)
   * - Arrays
     - a list copied into a C array and back
     - arrays from ``array()`` passed in place, with a C element type if wanted; lists still copied (:ref:`section 5 <sec-arrays>`)
   * - ``errno``
     - whatever a wrapper chose to return
     - ``&errno`` after each call (:ref:`section 4.8 <sec-errno>`)
   * - Other threads
     - run, but none can collect garbage until the thread in C returns
     - run and collect garbage while one thread is in C (:ref:`section 6 <sec-threads>`)
   * - C files and headers
     - object files listed in a ``$C`` block
     - also ``$include`` of a ``.c`` or ``.h`` file, whose constants become ``$define`` symbols (:ref:`section 7.4 <sec-cfiles>`)
   * - Where a program's own C is found
     - the directory where it was built
     - beside the program; system libraries by bare names such as ``"m"`` (:ref:`section 4.6 <sec-libs>`)

**When a C compiler is needed.** The old interfaces always
needed one: every wrapper for the two-argument ``loadfunc()``
had to be compiled, and the old ``$C`` ran the compiler while the
program was preprocessed. Now most programs need none:

- **Never:** a prototype given to ``loadfunc()``, a ``$C``
  block that only declares library functions, a ``[type,
  value]`` list after ``...``, and ``$include`` of a header with
  no ``.c`` file beside it, which gives only constants.
- **When the program is translated:** C written in a ``$C``
  block, struct lines (:ref:`section 7.5 <sec-structlines>`),
  ``$include`` of a ``.c`` file or of a header with one beside
  it, and object files listed in a block. The translator runs the
  compiler named by ``CC``, or the one that built Unicon, and
  puts the C into ``prog-c.so`` beside the program
  (:ref:`section 7.6 <sec-howbuilt>`).
- **When the program runs:** never. It needs ``prog-c.so`` if it
  has C of its own, and libffi, which is part of Unicon's build
  (:ref:`section 4.7 <sec-ffibuild>`).

``iconc`` needs a C compiler for every program, as it always
has; for C in a ``$C`` block it uses the same ``prog-c.so``.

A program whose C is in a ``$C`` block needs the compiler each
time it is translated, even where its ``prog-c.so`` already
exists (:ref:`section 10 <sec-portability>`).

**What stays the same.** The two-argument ``loadfunc()``, the
``icall.h`` macros and the libraries in ``plugins`` work as
they did. A ``$C`` block in the old form, object files followed
by their prototypes in braces, still translates: the programs
``test1``, ``test3`` and ``test4`` in ``uni/cint`` were written
for the old parser and still build; ``test1`` only gained the
``link lists`` that its call of ``limage()`` was missing.

.. _sec-principles:

3. Design principles
====================

**Two layers, the second built on the first.** Layer 1 calls a
function in an existing library, given its prototype. Layer 2
compiles C that is written in the program, and then binds each
function through layer 1 by the header it was defined with.
Nothing is generated between the C function and the call, so
the C compiler and the interface see the same types.

**Little new surface.** There is no new function and no new
syntax:

- ``loadfunc()`` gains an optional third argument;
- ``array()`` gains an optional third argument;
- ``$C`` ... ``$Cend`` keeps the syntax it had, and now also
  takes C source;
- ``$include`` of a ``.c`` or ``.h`` file reads it as C, and a
  header's constants become ``$define`` symbols.

``loadfunc()`` was already the door from Unicon into C: it finds
the library, keeps it open, and makes a procedure value whose
calls go through a glue routine. A call through a prototype is
the same thing with another conversion step, so it belongs
there.

**Pointers are values, not integers.** A C pointer comes back as
an external value that remembers its C type. A program cannot
make one by arithmetic, and it cannot pass a ``FILE *`` where a
``sqlite3 *`` is declared.

**Nothing moves under C.** While a C function runs, the data it
was given does not move. Strings are copied out of the string
region. An array is used in place only when the collector cannot
move it during the call; otherwise C gets a copy.

**The interpreter and the compiler behave the same.** One
routine, ``ffi_dispatch()``, serves the glue of both ``iconx``
and programs compiled by ``iconc``. The ``$C`` directives are
handled in the preprocessor, before the two paths part.

**Safe with threads.** A bound procedure keeps no state between
calls, so several threads may call it at once. The list of open
libraries and the registry of arrays outside the block region
have mutexes of their own. A thread that is in C does not hold
up a collection in the other threads (:ref:`section 6
<sec-threads>`).

.. _sec-use:

4. Calling C functions with loadfunc()
======================================

4.1 A first example
-------------------

``loadfunc(lib, name, proto)`` loads function ``name`` from
library ``lib`` and returns a procedure. ``proto`` is the
function's prototype, written in C.

.. literalinclude:: utr31/first.icn
   :language: unicon

::

   5.0
   6 14
   hello
   NO_SUCH_VARIABLE is not set
   U
   function hypot procedure

``"m"`` and ``"c"`` are the math library and the C library,
whatever their files are called on the machine
(:ref:`section 4.6 <sec-libs>`). The integers 3 and 4 were
converted to ``double``. ``strlen()`` counted the bytes of the
UTF-8 string. ``getenv()`` returned NULL for the variable that
is not set, and the call failed. The value that ``loadfunc()``
returns is a procedure, and its image is that of a built-in
function.

.. _sec-protos:

4.2 Prototypes
--------------

A prototype is the C declaration of one function: a result
type, an optional name, and a parameter list in parentheses.
Parameter names are optional. So is the function's name: the
second argument of ``loadfunc()`` names the symbol, and the
name in the prototype is ignored. ``"int (int)"`` in the
example above is a complete prototype. An empty parameter list
and ``(void)`` both mean no parameters.

The types are:

- the integer types ``char``, ``short``, ``int``, ``long`` and
  ``long long``, signed and unsigned, ``_Bool`` (or ``bool``),
  and the names ``int8_t`` to ``uint64_t``, ``size_t``,
  ``ssize_t``, ``ptrdiff_t``, ``intptr_t``, ``uintptr_t``,
  ``intmax_t``, ``uintmax_t`` and ``time_t``;
- ``enum`` *name*, which is taken as ``int``;
- ``float`` and ``double``;
- ``char *``, a string;
- ``T *`` or ``T[]`` for any of the number types ``T``, an
  array;
- ``struct`` *name* and ``struct`` *name* ``*`` when the prototype
  gives the struct's layout, a record
  (:ref:`section 4.11 <sec-structs>`);
- a pointer to a function, as a parameter, which takes a Unicon
  procedure (:ref:`section 4.12 <sec-callbacks>`);
- any other pointer, such as ``FILE *``, ``struct tm *``,
  ``void *`` or ``char **``;
- ``void``, as a result.

``const``, ``volatile`` and ``restrict`` are accepted. ``const``
matters in one place: an array parameter that is ``const`` is
not copied back (:ref:`section 5.3 <sec-arrayargs>`). A size
between the brackets of an array is skipped.

Sizes are those of the C compiler that built Unicon: ``long`` is
8 bytes on 64-bit Linux and macOS and 4 on Windows, and plain
``char`` is signed or unsigned as it is on the machine.

A prototype can have at most 32 parameters. It may end with
``...``, after at least one parameter, for a function such as
``printf()`` (:ref:`section 4.10 <sec-varargs>`).

.. _sec-types:

4.3 How values convert
----------------------

.. list-table:: Arguments and results
   :header-rows: 1

   * - C type
     - Unicon argument
     - Unicon result
   * - integer types, ``enum``
     - an integer, or a value that converts to one; error 101 if it does not, or if it is out of range for the type
     - an integer, a large integer where needed
   * - ``_Bool``
     - 0 or 1; anything else is error 101
     - 0 or 1
   * - ``float``, ``double``
     - a real, or a value that converts to one; error 102 if it does not, or if it is finite and too big for a ``float``
     - a real
   * - ``char *``
     - a string, or a value that converts to one (error 103); C gets a NUL-terminated copy. ``&null`` passes NULL
     - a string, copied up to the first NUL byte. A NULL result fails
   * - ``T *``, ``T[]`` for a number type ``T``
     - a list or an array, in place or copied (:ref:`section 5.3 <sec-arrayargs>`); anything else is error 108. ``&null`` passes NULL
     - not allowed
   * - ``struct`` *name*, ``struct`` *name* ``*`` with a layout
     - a record (:ref:`section 4.11 <sec-structs>`); anything else is error 107. ``&null`` passes zeros, or NULL for a pointer
     - a new record. A NULL result fails
   * - a pointer to a function
     - a procedure, which C may call during the call (:ref:`section 4.12 <sec-callbacks>`), or an external value; anything else is error 106. ``&null`` passes NULL
     - not allowed
   * - other pointers
     - an external value of that pointer type; anything else is error 123. ``&null`` passes NULL
     - an external value. A NULL result fails
   * - ``void``
     - not allowed
     - ``&null``

Range checks are exact. An ``unsigned char`` takes 0 to 255, an
``int32_t`` takes -2147483648 to 2147483647, and a ``uint64_t``
takes 0 to 18446744073709551615, which comes back as a large
integer. A ``char`` parameter is an integer, not a one-character
string.

Integer and real arguments convert as they do for built-in
functions: the string ``"40"`` is 40, and the real 1.5 passed
for an ``int`` is 1.

A procedure made by ``loadfunc()`` takes any number of
arguments. A missing argument is ``&null``, which is NULL for a
string, an array or a pointer and an error for a number. Extra
arguments are ignored.

The procedure returns at most one result. When it fails, as for
a NULL string, the program can go on to an alternative, as
``getenv()`` does in the first example.

.. _sec-pointers:

4.4 Pointers
------------

A pointer that is not a string or a numeric array is an external
value. It holds the address and the name of the type it points
to, taken from the prototype: ``FILE`` for ``FILE *``,
``struct tm`` for ``struct tm *``, ``char *`` for ``char **``.
Qualifiers are not part of the name. A pointer to a struct whose
layout the prototype gives is a record instead
(:ref:`section 4.11 <sec-structs>`).

A pointer argument must be an external value with the same type
name as the parameter. ``void *`` is the exception in both
directions: a ``void *`` parameter takes any pointer, and a
pointer that came from a ``void *`` result goes to any pointer
parameter.

.. literalinclude:: utr31/pointers.icn
   :language: unicon

::

   external external(40)
   written from C
   a NULL result fails
   error 123: invalid type

The last lines pass a ``DIR *`` to ``fclose()``, which is
declared to take a ``FILE *``. The call is refused before C sees
it.

Type names are compared as text. Unicon does not know that two
typedef names mean the same type; a program that needs to pass
one as the other declares the parameter ``void *``.

Two external values that hold the same address are still two
values: ``===`` does not compare addresses.

The pointer is C's to manage. Unicon does not free what it
points to when the external value is collected. The program
calls the library's own function for that, as the example calls
``fclose()``.

4.5 Errors
----------

A prototype that cannot be used is run-time error 205.
``&errortext`` says what is wrong with it, and so does the
offending value. An argument of the
wrong type or out of range is the same error that a built-in
function gives.

.. literalinclude:: utr31/errors.icn
   :language: unicon

::

   error 205: a parameter must come before ... (in int printf(...))
   error 205: a struct passed by value needs its layout: struct tm (in struct tm localtime(const time_t *t))
   error 205: long double is not supported (in long double sqrtl(long double))
   error 205: ) expected (in int abs(int)
   error 101: integer expected or out of range: 1099511627776

The prototype is checked before the library is opened, so a bad
prototype is reported whether or not the library is there.

When the error is not caught, the message that stops the
program gives the reason:

::

   Run-time error 205
   File e1.icn; Line 3
   a parameter must come before ... (in int printf(...))
   offending value: "a parameter must..."

A library that cannot be opened, or a function that is not in
it, is error 216, as for the two-argument form, with a line on
standard error that names both.

.. _sec-libs:

4.6 Finding libraries
---------------------

The first argument of ``loadfunc()`` is looked for in this
order, for the two-argument form as well:

1. as given, which lets the system's loader search its own
   path;
2. if it has no directory, in the directory of the running
   program, which is where the C of a ``$C`` block is put;
3. as a bare name;
4. in Unicon's ``plugins/lib`` directories, as before.

A **bare name** has no directory and no suffix: ``"m"``,
``"z"``, ``"sqlite3"``. It names a system library, so one
program loads it on every platform. A bare name may have dots,
as in ``"glib-2.0"``.

.. list-table:: What a bare name such as "z" finds
   :header-rows: 1

   * - Platform
     - Tried, in order
   * - Linux, BSD
     - ``libz.so``; then the newest ``libz.so.N`` in the directories of ``LD_LIBRARY_PATH``, in the directory of the C library, and in ``/usr/local/lib``, ``/usr/lib64``, ``/lib64``, ``/usr/lib`` and ``/lib``
   * - Haiku
     - as on Linux, with ``LIBRARY_PATH`` and ``/boot/system/non-packaged/lib`` and ``/boot/system/lib``
   * - macOS
     - ``libz.dylib``; then that name or the newest ``libz.N.dylib`` in the directories of ``DYLD_LIBRARY_PATH``, in ``$HOMEBREW_PREFIX/lib``, and in ``/opt/homebrew/lib``, ``/usr/local/lib``, ``/opt/local/lib`` and ``/usr/lib``
   * - Windows
     - ``z.dll``; ``libz.dll``; then the newest ``libz-N.dll``, and then the newest ``zN.dll``, in the directories of ``PATH``; ``"z"`` is also ``zlib1.dll``, and ``"c"`` and ``"m"`` are the C runtime Unicon uses, ``ucrtbase.dll`` or ``msvcrt.dll``

The versioned names matter on Linux. ``libz.so`` belongs to the
development package and is often missing, and ``libc.so`` and
``libm.so`` are linker scripts that cannot be loaded, so
``"c"`` finds ``libc.so.6``. Versions are compared number by
number: 10 is newer than 9.

Haiku keeps the C library, the math library and POSIX threads in
one library, so there ``"c"``, ``"m"`` and ``"pthread"`` all find
``libroot.so``.

Every library that is opened is kept, by the name it was asked
for, and found again without a search. The cache used to hold
one library, so a program that used two reopened one at every
``loadfunc()``. Libraries are never closed.

The three-argument form does not call the library's ``init()``
function, which the two-argument form calls to hand a library
the entry points of the run-time system.

.. _sec-ffibuild:

4.7 Builds with and without libffi
----------------------------------

``configure`` looks for libffi with pkg-config, then in
Homebrew's directories, and builds the interface in when it
finds the library. Three options change that:

.. code-block:: sh

   ./configure --disable-ffi          # leave the interface out
   ./configure --enable-ffi           # stop if libffi is missing
   ./configure --with-libffi=DIR      # libffi installed under DIR

A thin build (``--enable-thin``) leaves the interface out unless
``--enable-ffi`` is given. The summary that ``configure`` prints
has a line for it.

A program asks at run time, or when it is translated:

.. code-block:: unicon

   if &features == "foreign function interface" then ...

   $ifdef _FFI
   ...
   $endif

In a build without libffi, ``loadfunc()`` with a prototype is
run-time error 121, and everything else in this report still
works: the two-argument ``loadfunc()``, arrays with C element
types, arrays outside the block region, and ``$C`` blocks
whose functions are all in the loadfunc convention.

Programs compiled by ``iconc`` link libffi, so the compiler's
packages depend on libffi's development files.

.. _sec-errno:

4.8 &errno
----------

After each call through a prototype, ``&errno`` holds what the
function left in C's ``errno``, or 0 if it left none: ``errno``
is set to 0 just before the call. A call that fails, as for a
NULL result, sets it too. Each thread has its own.

.. code-block:: unicon

   strtol := loadfunc("c", "strtol",
                      "long strtol(const char *, void *, int)")
   n := strtol("99999999999999999999", &null, 10)
   e := &errno            # ERANGE: the number is too big for a long

The next call through a prototype sets ``&errno`` again, so a
program copies it before it calls another C function, even one
that only gives it the value of ``ERANGE`` to compare with.

.. _sec-free:

4.9 Memory that C allocates
---------------------------

A ``char *`` result is copied into a string and the pointer is
forgotten. That is right for a pointer into C's own storage, as
``getenv()`` returns, and a leak for memory that the caller
must free, as ``strdup()`` returns. Such a function is declared
to return ``void *``, which keeps the pointer as an external
value. A one-line C function in a ``$C`` block reads the text,
and the library's own function frees the memory:

.. code-block:: unicon

   procedure main()
      local p
      p := strdup("hello")      # an external value
      write(cstr(p))            # hello
      free(p)
   end

   $C
   "c" { void *strdup(const char *), void free(void *) }
   char *cstr(void *p) { return p; }
   $Cend

``cstr()`` takes any pointer, since its parameter is ``void *``,
and its ``char *`` result is copied up to the first NUL. After
``free()``, the external value still holds the address, and
using it again is the same mistake that it is in C.

A program does not want to see the pointer at all. It wants a
string, the way ``getenv()`` gives one. A few more lines do the
work once, and the rest of the program calls a procedure that
returns a Unicon string. ``realpath()`` is such a function:
given NULL for its second argument, it returns the full path in
memory that the caller frees, or NULL if the file is not there.
It is POSIX; on Windows ``_fullpath(NULL, name, 0)`` does the
same.

.. code-block:: unicon

   procedure main()
      write(full_path("."))                   # /home/me/src
      write(full_path("nowhere") | "no such file")
   end

   # the pointer stays in here: copy the text, free the memory
   procedure full_path(name)
      local p, s
      p := realpath(name, &null) | fail     # a NULL result fails
      s := cstr(p)
      free(p)
      return s
   end

   $C
   #include <stdlib.h>
   "c" { void *realpath(const char *name, char *resolved),
         void free(void *p) }
   char *cstr(void *p) { return p; }
   $Cend

The same work can be done in C instead, by a function in the
loadfunc convention (:ref:`section 7.3 <sec-convention>`). It
copies the text into a Unicon string with ``alcstr()``, frees the
memory, and returns the string, so the program never holds the
pointer even for a moment:

.. code-block:: unicon

   $C
   #include <stdlib.h>
   #include <string.h>
   int full_path(int argc, descriptor argv[])
   {
      char *p, *s;
      word n;
      ArgString(1);
      if ((p = realpath(StringVal(argv[1]), NULL)) == NULL)
         Fail;
      n = strlen(p);
      s = alcstr(p, n);            /* a Unicon string */
      free(p);
      if (s == NULL)
         Error(306);
      RetAlcString(s, n);
   }
   $Cend

The first way keeps all of the C in prototypes; the second is
one call instead of three. ``tests/ffi/ffifree.icn`` does both.

.. _sec-varargs:

4.10 Variable arguments
-----------------------

A prototype that ends with ``...`` takes any number of arguments
after its parameters. C cannot say what types those are, so each
one gets its type from its value at the call:

.. list-table:: Arguments after the parameters
   :header-rows: 1

   * - Unicon value
     - C type
   * - an integer that fits in an ``int``
     - ``int``
   * - any other integer
     - ``long long``; error 101 if it does not fit
   * - a real
     - ``double``
   * - a string
     - ``char *``, a NUL-terminated copy
   * - ``&null`` or an external value
     - a pointer (``&null`` is NULL)

Anything else is error 123. These are the types that C itself
passes after the parameters, so a function reads them with
``va_arg(ap, int)``, ``va_arg(ap, long long)``,
``va_arg(ap, double)`` and ``va_arg(ap, char *)``.

.. code-block:: unicon

   printf := loadfunc("c", "printf", "int printf(const char *, ...)")
   printf("%d %lld %.2f %s\n", 3, 2^40, 2.5, "text")

The value decides, not the format: ``printf("%f\n", 1)`` passes an
``int`` where ``printf()`` reads a ``double``, as the same call
in C does, so what it writes is undefined (on x86-64, usually
``0.000000``); ``1.0`` or ``["double", 1]``, below, is right. The string ``"12"`` is a
``char *`` for ``%s``, never a number. Output that C writes
through ``stdout`` shares its buffer with ``write()``, so the two
come out in order. A call can have at most 32 arguments in all;
error 205 names the first one past that.

When the value's own type is not the one C reads, a list
``[type, value]`` names it. The type is written as in a
prototype, and the value is converted as for a parameter of that
type, with the promotions that C gives arguments after the
parameters: a ``float`` goes as a ``double``, and an integer
narrower than ``int`` as an ``int``. A pointer to numbers takes
an array or a list, which C may fill in, so ``sscanf()`` works:

.. code-block:: unicon

   sscanf := loadfunc("c", "sscanf", "int sscanf(const char *, const char *, ...)")
   n := array(1, 0, "int")
   x := array(1, 0.0, "double")
   sscanf("12 3.5", "%d %lf", ["int *", n], ["double *", x])
   write(n[1], " ", x[1])

writes ``12 3.5``. ``["double", 1]`` passes ``1.0``,
``["long", 5]`` passes a ``long`` for ``%ld``
on every platform, ``["unsigned", 4294967295]`` an ``unsigned
int`` for ``%u``, and ``["struct tm *", p]`` checks that the
external value ``p`` is a ``struct tm *``. A type that is not a
number, string or pointer type, such as a struct, is error 205,
and so is one that does not parse; a value that does not fit is
error 101 or 102. The form comes from Brian Tiffin's ``uniffi``
(:ref:`section 2 <sec-motivation>`), which wrote it ``[value,
TYPE]``; here the type comes first, as in a C cast.

.. _sec-structs:

4.11 Structures
---------------

A C struct is a record in Unicon. The prototype is followed by
the struct's layout, after a ``;``:

.. code-block:: unicon

   record point(x, y)

   procedure main()
      norm := loadfunc("./geo.so", "norm",
                       "double norm(struct point p); " ||
                       "struct point = 16 8 {double x 0 8, double y 8 8}")
      write(norm(point(3, 4)))
   end

writes ``5.0``. The layout is the struct's size and alignment,
then each field's C type, name, offset and size, which is what
``sizeof``, ``_Alignof`` and ``offsetof`` say about it. A
layout written by hand is right on one kind of machine only. A
``$C`` block writes it from the C header instead
(:ref:`section 7.5 <sec-structlines>`), and that is the way to
use structs. A prototype may give the layouts of several structs,
each after its own ``;``.

The record is the one named for the struct, or for the name
after ``as`` in ``struct point as pt = ...``. Its fields are
matched with the struct's by name:

- A field that is ``&null`` is 0, or NULL for a pointer, and so
  is a field of the struct that the layout does not list. C's
  changes to such a field are not seen.
- A number field takes what a number parameter of its type
  takes (error 101 or 102). A ``char *`` field is a string,
  copied for C and read back up to its first NUL, or ``&null``
  for NULL. A ``char`` *name* ``[]`` field holds a string that
  must fit with its NUL (error 205 if it does not). Any other
  pointer field is an external value; a field whose pointer
  C did not change keeps its external value.
- A layout cannot list a struct inside a struct, an array other
  than a ``char`` array, a union or a bit-field.

A parameter declared as a pointer to the struct takes the record,
which is copied into a C struct for the call and copied back
after it, unless the parameter is ``const``. It also takes an
external value of the struct's type, which goes to C as it is,
and ``&null``, which is NULL.

A parameter that is the struct itself takes the record, or
``&null`` for a struct of zeros, and is not copied back. libffi
must lay the struct out the way the C compiler did, so the
layout of a struct passed by value lists every field; one that
leaves a field out is error 205, ``a struct passed by value must
list all its fields``.

A struct result, or a pointer result, is a new record; a NULL
result fails. Its type is the program's record of that name if
it has every field of the layout, and otherwise a record type
of that name made at run time, which ``type()`` and field names
see the same way. A result such as ``localtime()``'s is copied
into the record at once. A pointer that the program must keep,
say to free it later, is declared without the layout, and then
it is an external value as before.

.. _sec-callbacks:

4.12 Pointers to functions
--------------------------

A parameter that is a pointer to a function takes a Unicon
procedure, and C calls the procedure through it. This is how
``qsort()`` from the C library sorts with a Unicon comparison:

.. code-block:: unicon

   $C
   "c" {
      void qsort(int base[], size_t n, size_t size,
                 int (*cmp)(const int *a, const int *b))
   }
   $Cend

   procedure main()
      L := [31, 4, 15, 9, 26, 5]
      qsort(L, *L, 4, by_last_digit)     # 4 is sizeof(int)
      every writes(!L, " ")
      write()
   end

   # by last digit, then by value
   procedure by_last_digit(a, b)
      return 0 ~= (a % 10 - b % 10) | a - b
   end

writes ``31 4 5 15 26 9``. The parameter is written as in C,
``T (*name)(params)``, or ``T name(params)``, which C takes to
mean the same; the names are optional. Its result and its
parameters have the types of :ref:`section 4.2 <sec-protos>`,
except that it cannot take ``...`` or another pointer to a
function, and cannot return an array. Those are error 205, and
so is a function that returns a pointer to a function.

The argument is a procedure, ``&null`` for NULL, or an external
value, which goes to C as it is. Anything else is error 106.

Each time C calls the procedure, C's arguments become Unicon
values as results do (:ref:`section 4.3 <sec-types>`), with two
differences: a pointer to a number is the number it points at,
as for ``qsort()`` above, and a NULL pointer is ``&null``. A
struct that C passes by pointer is a record, and after the
procedure returns, the record's fields are written back into C's
struct unless the parameter is ``const``. A field the procedure
left ``&null`` keeps C's value.

The procedure's result goes to C as an argument of the
function's result type would. A string or a struct pointer made
for C lasts until the call that passed the procedure returns. A
procedure for a ``void`` function may fail. When any other
procedure fails, the call ends with error 205, ``a procedure
that C called failed:`` and the procedure's name. A result of
the wrong type is error 101, 102, 103, 107 or 123, as for an
argument. A run-time error in the procedure stops the program, or,
under ``&error``, becomes a failure where it happens, as it
would anywhere else. After an error, C's calls through the pointer return zeros at once, and
the error is raised when C returns.

The pointer is good only until the call returns, and only on
the thread that made the call. C must not keep it. A library
that calls it from a thread of its own gets zeros, and the call
ends with error 205, ``C called a procedure from another
thread:`` and the procedure's name. A procedure that C calls
may itself call C with a procedure, to any depth, and C finds
``errno`` after it as it was before.

The thread, counted out for the call (:ref:`section 6
<sec-threads>`), is counted back in while the procedure runs
and out again when it returns to C.

.. _sec-arrays:

5. Arrays
=========

C libraries work on buffers of numbers. Unicon has had arrays
for some time: ``array(n, x)`` makes a list whose elements are
stored as one block of machine words (for an integer ``x``) or
of doubles (for a real ``x``). It works like a list, and it
turns into an ordinary list when a value of another type is
stored in it or when it changes size. This section describes
what was added so that C can use arrays without copying them.

5.1 Arrays made by array()
--------------------------

An array made by ``array()`` is no longer allocated in the
block region, whatever its size. It is allocated with
``malloc()`` and stays at one address for its whole life. The
collector marks it where it is and frees it when nothing refers
to it (:ref:`section 5.4 <sec-offheap>`).

Arrays made any other way stay in the block region and move
like other blocks: ``list(n, 0)``, ``list(n, 0.0)``,
``list(L)`` of numbers, and the sections, copies and results of
operations on arrays. A program that wants an array that C can
keep a pointer to makes it with ``array()``.

This is not visible from Unicon, except that collections no
longer copy such arrays. An array made by ``array()`` still
turns into a list when it must, unless it has a C element type.

.. _sec-typed:

5.2 Arrays with a C element type
--------------------------------

``array(n, x, ctype)`` makes an array of ``n`` elements with
initial value ``x``, each stored as the C number type that the
string ``ctype`` names: ``"uint8_t"``, ``"int16_t"``,
``"unsigned short"``, ``"float"``, ``"double"``, or any other
integer or real type that a prototype can have. A type that is
not a number type is error 205.

.. literalinclude:: utr31/typed.icn
   :language: unicon

::

    250 7 250 250   list of 4
   a[1] := 256: error 101, integer expected or out of range
   a[1] := "x": error 101
   put(a, 1): error 220, array in use by C or typed array cannot become a list
   b[1] := -1: error 101
   9 elements in the list
   18446744073709551615
   0.1000000014901161

The rules:

- Each element takes the size of its C type. An array of a
  million ``uint8_t`` takes a megabyte.
- An element reads as an integer or a real. A ``float`` reads as
  a real with the value the ``float`` has, as the last line
  shows.
- A store checks the value. One that is not a number of the
  type, or does not fit, is error 101, or 102 for ``float`` and
  ``double``. ``_Bool`` takes 0 and 1.
- The array never turns into a list. ``put()``, ``push()``,
  ``get()``, ``pop()``, ``pull()`` and everything else that
  would change its size or its layout is error 220.
- Sections and ``copy()`` keep the element type. Operations that
  build a new list from the elements, such as ``|||``,
  ``repl()`` and ``sort()``, give ordinary lists.
- The array lives outside the block region from the moment it is
  made, whatever its size. It never moves.

The last rule is the reason for the one before it. C may keep a
pointer to the elements of such an array, so the elements must
stay where they are and stay what they are. An array made with
an explicit type is always a typed array, even for ``"double"``
and ``"int64_t"``, whose layout a plain array already has; so
``array(n, 0.0, "double")`` is how a program asks for doubles
that C can hold on to.

``type()`` of any array is ``"list"``.

.. _sec-arrayargs:

5.3 Arrays as arguments
-----------------------

A parameter ``T *`` or ``T[]`` of a number type takes a list or
an array. Whether C works on the Unicon data or on a copy
depends on what is passed.

**In place.** C gets the address of the elements themselves
when the array's elements already are what the parameter says:

- a plain array of reals for ``double``;
- a plain array of integers for a 64-bit integer type, signed
  or unsigned (on a 64-bit build);
- a typed array for a parameter of the same size and the same
  kind: both real, or both integer with the same signedness.
  ``_Bool`` matches only ``_Bool``.

Nothing is copied, and what C writes is in the array when the
call returns.

**Copied.** In every other case the elements are converted, one
by one, into a C array made for the call, and each is checked as
an argument of type ``T`` would be. After the call the C array
is converted back into the list or array it came from, unless
the parameter is ``const``. This covers every list, and arrays
whose element type differs from the parameter's.

.. literalinclude:: utr31/arrays.icn
   :language: unicon

::

   load averages: 3 reals
   0.75 * 2^6
    255 255 255 255 0 0 0 0

The second call is how a C function that returns a number
through a pointer is called: with a list or an array of one
element.

Four things follow from copying back:

- A list's elements become numbers of the C type. The list
  ``[1.5, 2, "3.5"]`` passed for ``double[]`` holds three reals
  afterwards.
- A value that C leaves and that does not fit the element type
  of a typed array is error 101 or 102, after the call.
- A plain array of integers passed for ``double[]`` or
  ``float[]`` takes back only whole numbers: a 2.5 from C is
  error 101, after the call. Pass an array of reals for a real
  parameter.
- A list or array passed for two parameters of one call gets
  two copies, and C does not see them as one array.

Unicon knows the length of the array it passes, but C does not,
and nothing checks how far C reads or writes. Passing the
length, as most C functions expect, is the program's job.

.. _sec-offheap:

5.4 Arrays outside the block region and the collector
-----------------------------------------------------

Blocks in the block region move when the region is collected.
Array blocks made by ``array()``, and all typed array blocks,
are outside it, in memory from ``malloc()``. The list header that
refers to an array block stays in the block region; only the
block of elements is outside.

A registry lists every array block outside the region. It is an
open-addressing hash table of block addresses, kept at most
half full, with the lowest and highest address beside it so
that most pointers are ruled out by two comparisons.

The collector treats a registered block the way it treats a
block of a region it is not collecting: it marks the block
where it is and follows the pointers in it. When marking is
done, ``offheap_sweep()`` walks the registry, frees every block
that was not marked, and clears the marks of the rest.

Memory outside the block region does not fill the region, so it
needs a trigger of its own. The run-time system counts the bytes
allocated outside the region since the last collection. When a
new array would take that count past the size of the current
block region, it collects first. A program that makes and drops
arrays with ``array()`` in a loop therefore collects about as
often as one that made them in the region.

If ``malloc()`` cannot provide the memory, the program stops
with error 307, as it does when the block region cannot grow.

.. _sec-threads:

6. Other threads during a call
==============================

With threads, a collection waits until every running thread has
stopped at a safe place. A thread inside a C function is not at
a safe place, so if it counted as running, a C call that takes
a second would hold up every thread that needs to collect for a
second.

So a call through a prototype counts the thread out for the
length of the call, as the run-time system does around its own
blocking system calls, and the other threads run and collect
without it.

.. literalinclude:: utr31/collect.icn
   :language: unicon

::

   collect() waited under 100 ms

This is safe because C holds nothing in the heap while it runs.
Strings are copied to C memory, pointers point to C memory, and
the result is built only after the thread is counted in again.
Blocks in the block region may move during the call, so arrays
are passed this way:

- An array made by ``array()`` goes to C in place when its
  element type matches. It is *held* for the call: it cannot be
  freed, and it cannot turn into a list. A thread that tries to
  make a held array a list, with ``put()`` for example, gets
  error 220. When the call returns the hold is released. If
  another thread is already turning the array into a list as the
  call starts, C gets the old array, which lives until the call
  ends, and what C writes to it is lost.
- An array made by ``list()`` whose type matches is copied, and
  copied back after the call.
- Lists and arrays of another element type are copied, as
  always.

So a program that hands C a lot of data makes it with
``array()``.

Counting a thread out and in again costs little: two million
calls to ``abs()`` take the same time either way.

A function in the loadfunc convention (:ref:`section 7.3
<sec-convention>`) works on Unicon values itself, so its thread
stays counted in. When it does something long that needs no
Unicon value, such as waiting for a device, it can step out of
the run-time system for that stretch with two ``icall.h``
macros:

.. code-block:: c

   int send_out(int argc, descriptor argv[])
   {
      long n;
      char *buf;
      ArgString(1);
      n = StringLen(argv[1]);
      if ((buf = malloc(n)) == NULL)
         Error(305);
      memcpy(buf, StringAddr(argv[1]), n);  /* the bytes, not a pointer */
      LeaveRuntime();
      send_to_device(buf, n);   /* no Unicon values in here */
      EnterRuntime();
      free(buf);
      RetArg(1);                /* argv[1] is where the string is now */
   }

Between the two, the function uses no descriptor, string or
block and calls nothing from ``icall.h``, since a collection may
move or free them. That includes a ``char *`` from
``StringAddr()`` or ``StringVal()``: it points into the string
region, which a collection moves, so the function copies the
bytes. After ``EnterRuntime()`` it reads its arguments again
from ``argv``, which the collector keeps up to date.

A second ``LeaveRuntime()`` does nothing, and a function that
returns without ``EnterRuntime()``, through ``Fail`` or
``Error()`` for example, is counted back in as it returns. In a
function bound through a C prototype the thread is already
counted out, so the two macros do nothing there.

.. _sec-cblocks:

7. $C blocks and inline C
=========================

A ``$C`` ... ``$Cend`` block stands between the declarations of
a program. It holds two kinds of things, in any order: declarations
of functions in libraries, and C source.

.. literalinclude:: utr31/inline.icn
   :language: unicon

::

   3.0 5.0
   4
    0 1 4 9 16 25
   3

.. _sec-declare:

7.1 Declaring library functions
-------------------------------

A line of the form

::

   library { prototype, prototype as name, ... }

declares functions in a shared library. Each becomes a Unicon
procedure with the function's name, or with the name after
``as``. ``as`` is for C names that would hide a Unicon function
or that are Unicon reserved words. The braces may span lines.

``getenv()`` and ``abs()`` are Unicon functions, and ``link`` is
a reserved word, so a program that wants the C library's
versions gives them other names:

.. code-block:: unicon

   procedure main()
      write(getenv("HOME"))      # Unicon's getenv()
      write(cgetenv("HOME"))     # the C library's
      write(cabs(-7))            # 7
      hardlink("notes.txt", "notes-link.txt") = 0 |
         stop("cannot link notes.txt")
   end

   $C
   "c" {
      char *getenv(const char *name) as cgetenv,
      int abs(int n) as cabs,
      int link(const char *old, const char *new) as hardlink
   }
   $Cend

Without ``as``, the declaration of ``abs`` would hide Unicon's
``abs()`` in the whole program, and nothing warns about it:

.. code-block:: unicon

   procedure main()
      write(abs(-2.5))           # 2, not 2.5: C's abs() takes an int
   end

   $C
   "c" { int abs(int n) }
   $Cend

A reserved word without ``as`` is refused when the program is
translated. ``"c" { int link(const char *old, const char *new) }``
gives

::

   File links.icn; Line 4 # $C: the C function link has the name of a Unicon reserved word; give it another with "as name"

A library with a directory or a suffix is written as it is:
``./mylib.so { ... }``. A bare name is quoted: ``"m" { ... }``.
Any name may be quoted.

The preprocessor does not interpret the prototypes. It takes the
function name out of each one and emits a procedure that calls
``loadfunc()`` with the library, the name and the prototype's
text. The declaration of ``dist`` in the example becomes this
procedure, shown here on several lines:

.. code-block:: unicon

   procedure dist(__a[]); static __f; local __t;
      initial { __t := 1
         __f := loadfunc("m", "hypot", "double hypot(double x, double y)") }
      if /__t then
         /__f := loadfunc("m", "hypot", "double hypot(double x, double y)")
      return (\__f | fail) ! __a; end

So the library is opened at the first call, not when the program
starts. A program that never calls the function never needs the
library, and a bad prototype is a run-time error at the first
call. The ``initial`` clause makes threads that call the function
for the first time at once wait for one load. Under error
conversion the call fails, and every later call tries the load
again and reports the error again.

7.2 C functions in the source
-----------------------------

Everything in the block that is not a library declaration is C.
Each function defined there that is not ``static`` becomes a
procedure, bound by the header it was defined with. ``static``
functions, variables, types, ``#include`` and ``#define`` lines
are C's own business.

The parameters and results follow
:ref:`section 4.3 <sec-types>`, because the binding is an
ordinary ``loadfunc()`` call with the header as the prototype.
A function whose header the prototype parser does not take,
such as one with a ``union`` parameter by value, compiles, but
the first call from Unicon is error 205. Make such a function
``static`` if it is only for C.

The C sees no headers that it does not include. The types of
``<stdint.h>`` are known to the prototype parser but not to the
C compiler until the block includes that header.

``#include "file"`` finds files beside the Unicon source file.

A C function with the name of a Unicon reserved word, such as
``next`` or ``end``, cannot become a procedure. The translator
says so; make it ``static`` and call it from another function,
or, for a library function, give it another name with ``as``
(:ref:`section 7.1 <sec-declare>`). This block

.. code-block:: unicon

   $C
   int next(int n) { return n + 1; }
   $Cend

is refused with

::

   File count.icn; Line 2 # $C: the C function next has the name of a Unicon reserved word; make it static and call it from another

and this one works, with ``next_of(41)`` returning 42 in
Unicon:

.. code-block:: unicon

   $C
   static int next(int n) { return n + 1; }
   int next_of(int n) { return next(n); }
   $Cend

Since the directives are handled in the preprocessor, and
turning a block into procedures no longer compiles anything,
tools that only preprocess a program see the procedures too.
The parser library that the language server uses had a stub
that dropped ``$C`` blocks; it is gone.

.. _sec-convention:

7.3 The loadfunc convention
---------------------------

A function defined as

.. code-block:: c

   int f(int argc, descriptor argv[])

(or with ``descriptor *argv`` or ``dptr argv``) is bound with
the two-argument ``loadfunc()``. It gets the Unicon values
themselves and uses the macros of ``icall.h``, which the
translator includes ahead of the file's C when any function
needs it. ``count()`` in the example above is one.

This is the way out for C that the prototype layer cannot
express: a function that takes any number of arguments, takes
or returns a list, fails, or raises a Unicon run-time error.
``icall.h`` is now installed with Unicon, and its ``IListVal``
and ``RListVal`` macros take typed arrays as well as lists and
plain arrays. Its ``LeaveRuntime()`` and ``EnterRuntime()`` let
other threads collect during a long wait (:ref:`section 6
<sec-threads>`).

.. _sec-cfiles:

7.4 C files in $include
-----------------------

``$include`` decides by the name's extension: a file whose name
ends in ``.c`` or ``.h`` is C. No new directive is needed, and
nothing has to guess from a file's text which language it is in.

``$include "file.c"`` reads a C file as if its text stood in a
``$C`` block at that line: each function in it that is not
``static`` becomes a procedure, and the file is compiled with
the program's other C.

``$include "file.h"`` defines the header's constants. Each
``#define`` whose value is one literal (an integer in any C base,
a real, a string or a character) or a constant defined before it,
and each ``enum`` member, becomes a symbol as if by ``$define``.
A character becomes its code. A name the program has already
defined keeps the program's value, so a program can override a
header. Only the named header is read, not the headers it
includes, and anything under ``#if``, ``#ifdef`` or ``#ifndef``
is left out, except the header's include guard, because the
translator cannot know which way the C compiler would take them.
Expressions such as ``(A + 1)``, casts and macros with arguments
are left out too, and so is an enum member whose value is one of
them, and the members after it until one with a literal value.

When the ``.c`` file of the same name is beside the header, the
header is also C that is kept as a module: each function
prototype in it becomes a procedure, and the ``.c`` file is
compiled into the program's library. Functions of the ``.c``
file that the header does not declare are not bound. A header
with no ``.c`` file beside it gives only its constants, so a
library's installed header can be read for them: it is looked
for beside the source file, then where ``$include`` looks, then
in ``CPATH``, ``C_INCLUDE_PATH`` and the usual include
directories.

.. literalinclude:: utr31/stats.h
   :language: c

.. literalinclude:: utr31/cinclude.icn
   :language: unicon

::

   2.666666666666667
    12.5 37.5 50.0 (at most 1024 values)

``mean()`` is declared ``const``, so the list it gets is not
copied back; ``normalize()`` is not, so the list comes back with
C's values.

The file is looked for beside the Unicon source file, then
where ``$include`` looks. In a header, ``extern``, ``inline``,
``__attribute__((...))`` and ``extern "C"`` guards are skipped,
and a pointer to a function, or a function that returns one, is
not bound.

.. _sec-structlines:

7.5 Struct lines
----------------

A line of its own in a ``$C`` block such as

::

   struct tm (tm_year, tm_mon, tm_mday) as date

declares the record ``date(tm_year, tm_mon, tm_mday)`` for
``struct tm`` (without ``as``, a record named ``tm``) and gives
its layout to every function in the source file, after the
line, that takes or returns the struct or a pointer to it. The
line is not C, and the C compiler never sees it.

.. literalinclude:: utr31/structs.icn
   :language: unicon

::

   1798191000
   weekday 5, day 359 of the year
   2027-1-1

``timegm()`` fills in the weekday and the day of the year, and
the record gets them back because its parameter is a pointer.
``gmtime_r()`` returns the pointer it was given, so its result
is a second record with the same fields. ``time_t *`` is a
pointer to a number, so it takes a list.

For each struct line the translator adds a small C function to
the program's library. It reports ``sizeof`` and ``_Alignof``
of the struct and, for each field, ``offsetof``, ``sizeof`` and
a type, which C11's ``_Generic`` picks out of the number types,
``char *``, ``void *`` and ``char`` arrays. The struct must be
defined in the block or in a header that the block includes.
A field whose type is none of these is error 205, ``field type
not supported``, at the first call of a function that uses the
struct, and a bit-field does not compile.

A struct line comes before the functions that use it, including
the prototypes of a header named by ``$include``. A record name that is
also the name of a bound function, as with ``struct stat`` and
``stat()``, needs ``as``. Here both get other names, the record
because Unicon has a ``stat()`` of its own and the C function
because the record would otherwise take its name:

.. code-block:: unicon

   procedure main()
      local st
      st := statinfo()
      if cstat("notes.txt", st) = 0 then
         write("notes.txt has ", st.st_size, " bytes")
      write(stat("notes.txt").size)      # Unicon's stat(), the same
   end

   $C
   #include <sys/stat.h>
   struct stat (st_size, st_mode) as statinfo
   "c" { int stat(const char *path, struct stat *buf) as cstat }
   $Cend

Without the first ``as``, the record ``stat`` and the procedure
``stat`` are the same name, and the translator reports
``"stat": inconsistent redeclaration``. With only ``as cstat``,
the record ``stat`` hides Unicon's ``stat()``, and
``stat("notes.txt")`` makes a record instead of reading the
file's status.

.. _sec-howbuilt:

7.6 How the C is built
----------------------

All the C of one Unicon source file goes into one shared
library, named after the file: ``prog.icn`` gives
``prog-c.so``, or ``prog-c.dll`` on Windows. The translator
builds it after it has preprocessed the file, whether it is
making an executable or only a ``.u`` file with ``-c``. The
library goes in the directory of the program: the current
directory, or the directory of the ``-o`` argument.

The C compiler is the one named by the environment variable
``CC``, or else the compiler that built Unicon, which
``&features`` records. For the example above, on Linux, the
command is this, with the directory of ``icall.h`` shortened:

.. code-block:: sh

   gcc -shared -O2 -fPIC -o inline-c.so /tmp/uni11844798.c -lm \
       -I. -I.../uni/icall

The temporary file holds the C of the file's blocks, each
behind a ``#line`` directive, so the C compiler reports an
error at its line of the Unicon source. Here line 7 of
``bad.icn`` is a line of a ``$C`` block (gcc's output,
shortened):

::

   bad.icn: In function 'twice':
   bad.icn:7:15: error: 'm' undeclared (first use in this function)
       7 |    return 2 * m;
         |               ^
   bad.icn: the C in $C did not compile

The translator stops when the C does not compile.

**Libraries.** The C is linked against every library that the
file's ``$C`` blocks name by a bare name. A declaration with
nothing in the braces is enough: ``"z" {}`` lets the C call
zlib, for which the command gains ``-lz``. That library's
development files must be installed, since the linker wants
the header and the unversioned ``libz.so``. The math library is
always linked.

**Undefined functions.** On Linux, FreeBSD, NetBSD and
DragonFly the library is linked with ``-Wl,-z,defs``, so a C function that is called but
defined nowhere is a link error at translate time and not a
failure at the first call. The option is left out when the C
uses the run-time system (a function in the loadfunc
convention, or a ``.c`` or ``.o`` file named in a declaration),
because ``iconx`` provides those functions when the library is
loaded. On macOS such C is linked with ``-undefined
dynamic_lookup`` for the same reason, and Homebrew's and
MacPorts' ``include`` and ``lib`` directories are searched.

**Object and C files.** A declaration may name a ``.c`` or
``.o`` file in place of a library, as the first ``$C`` did:
``vsum.o { double vec1_sum(const double[], int) }``. The file
is compiled or linked into the program's library, and the
function is bound by its prototype. A relative name is looked
up beside the source file, or else in the current directory,
where an out-of-tree build makes its object files. The examples of the first
``$C`` in ``uni/cint``, such as ``test3.icn``, are written
this way and run once their object files are compiled.

**At run time** the program looks for ``prog-c.so`` in its own
directory (:ref:`section 4.6 <sec-libs>`). The program and its
library are installed together.

The library is rebuilt each time the file is translated. The
same shared library serves the interpreter and ``iconc``.

7.7 Translator errors
---------------------

.. list-table:: Messages for $C and C files
   :header-rows: 1

   * - Message
     - Cause
   * - ``$C: unfinished C code block``
     - no ``$Cend``
   * - ``$C: missing } after "lib"``
     - a declaration that does not close
   * - ``$C: expected a C prototype: ...``
     - an entry of a declaration that is not a prototype
   * - ``$C: expected "as name" after ...``
     - text after a prototype that is not ``as`` and a name
   * - ``$C: the C function next has the name of a Unicon reserved word; ...``
     - a function that cannot become a procedure under its own name
   * - ``$C: the field next has the name of a Unicon reserved word``
     - a struct line that lists a field a record cannot have
   * - ``$C: the record end has the name of a Unicon reserved word; ...``
     - a struct line whose record needs ``as``
   * - ``$C: struct s lists a twice``
     - a field named twice in a struct line
   * - ``$C: a second struct line for struct s``
     - two struct lines for one struct in a source file
   * - ``$include: cannot open "file"``
     - the file was not found
   * - ``$include: no function prototypes or constants in "file.h"``
     - a header beside its C file with nothing to bind or define
   * - ``$include: no constants in "file.h" and no "file.c" beside it``
     - a header that gives nothing
   * - ``file: the C in $C did not compile``
     - the C compiler or the linker reported an error

.. _sec-examples:

8. Worked examples
==================

``uni/cint`` has seven programs, one for each way of using the
interface and one for a Raspberry Pi. ``make`` there builds them
and ``make run`` runs all but the last. The excerpts below show the part of each that matters;
a few long lines are broken to fit the page.

8.1 sysinfo: C library calls, nothing compiled
----------------------------------------------

Four functions of the C library, bound by prototype. The host
name comes back in a buffer that C fills, an array of ``char``;
the load averages come back in an array of doubles that goes to
C in place.

.. code-block:: unicon

   gethostname := loadfunc("c", "gethostname",
                           "int gethostname(char name[], size_t len)")
   getloadavg := loadfunc("c", "getloadavg",
                          "int getloadavg(double avg[], int n)")
   ...
   buf := array(256, 0, "char")           # C writes the name into it
   gethostname(buf, *buf) = 0 | stop("gethostname failed")
   name := ""
   every i := 1 to *buf do name ||:= char(0 ~= buf[i]) | break

   load := array(3, 0.0)                  # an array of doubles goes in place
   if getloadavg(load, 3) = 3 then
      write("load      ", load[1], " ", load[2], " ", load[3])

``char name[]`` is an array of bytes; ``char *name`` would be a
string, which C cannot write into.

::

   pid       885
   host      vm
   load      0.03564453125 0.0283203125 0.00244140625
   errno 1   Operation not permitted
   errno 2   No such file or directory
   errno 3   No such process

8.2 zcrc: zlib through declarations
-----------------------------------

A ``$C`` block declares five functions of zlib :cite:`zlib` and
compiles nothing. Strings are the input bytes. The output
buffer is an array of ``unsigned char``, and the length that
``compress2()`` reads and writes through a pointer is an array
of one ``unsigned long``.

.. code-block:: unicon

   $C
   "z" {
      char *zlibVersion(void),
      unsigned long crc32(unsigned long crc, const char *buf, unsigned len),
      unsigned long compressBound(unsigned long n),
      int compress2(unsigned char dest[], unsigned long destlen[],
                    const char *src, unsigned long n, int level) as zcompress,
      ...
   }
   $Cend
   ...
   s := repl("Unicon calls C. ", 4096)
   dest := array(compressBound(*s), 0, "unsigned char")
   dlen := array(1, *dest, "unsigned long")      # in: room, out: bytes used
   zcompress(dest, dlen, s, *s, 9) = 0 | stop("compress failed")
   write(*s, " bytes compress to ", dlen[1])

::

   zlib 1.3
   cbd591e7  zcrc.icn
   65536 bytes compress to 171
   round trip ok

8.3 sqlmini: SQLite without a line of C
---------------------------------------

SQLite :cite:`SQLite` hands out its handles through pointer
parameters: ``sqlite3_open(const char *, sqlite3 **)``. A
prototype cannot say that C fills in a pointer
(:ref:`section 11 <sec-limits>`). The program declares the
handle as an integer the size of a pointer and receives it in
an array of one ``intptr_t``:

.. code-block:: unicon

   $C
   "sqlite3" {
      char *sqlite3_libversion(void),
      int sqlite3_open(const char *file, intptr_t db[]),
      int sqlite3_close(intptr_t db),
      char *sqlite3_errmsg(intptr_t db),
      int sqlite3_prepare_v2(intptr_t db, const char *sql, int n,
                             intptr_t stmt[], void *tail),
      int sqlite3_step(intptr_t stmt),
      char *sqlite3_column_text(intptr_t stmt, int col),
      ...
   }
   $Cend
   ...
   h := array(1, 0, "intptr_t")
   sqlite3_open(":memory:", h) = 0 | stop("cannot open database")
   db := h[1]

This works, and it gives up the type check: ``db`` is a plain
integer. Two lines of C in the block, a function that calls
``sqlite3_open()`` and returns the ``sqlite3 *``, would keep
it.

``sqlite3_column_text()`` returns NULL for an SQL NULL, so the
call fails and the program writes a default:
``left(sqlite3_column_text(st, i) | "NULL", 10)``.

::

   SQLite 3.45.1
   Icon      1977
   Unicon    1999

8.4 zpack: inline C linked against a library
--------------------------------------------

Here the C in the block calls zlib itself. The ``"z"``
declaration in the same block is what puts ``-lz`` on the
link line.

.. code-block:: unicon

   $C
   #include <stdlib.h>
   #include <zlib.h>
   "z" {
      const char *zlibVersion(void)
   }

   /* the bytes that s packs to, or -1 */
   long packed_size(const char *s, long n)
   {
      uLongf out = compressBound(n);
      Bytef *buf = malloc(out);
      int rc;
      if (buf == NULL)
         return -1;
      rc = compress(buf, &out, (const Bytef *)s, n);
      free(buf);
      return rc == Z_OK ? (long)out : -1;
   }
   $Cend

::

   zlib 1.3
   7 bytes pack to 15
   16000 bytes pack to 75
   1019 bytes of a file pack to 550

8.5 ringstat: C keeps a pointer
-------------------------------

C attaches to a Unicon array once and writes samples into it on
every later call. The array has a C element type, so it never
moves, however many collections happen in between.

.. code-block:: unicon

   $C
   #include <math.h>
   static double *ring;
   static int size, at;

   void ring_attach(double buf[], int n) { ring = buf; size = n; at = 0; }

   /* store n samples of a slow sine wave plus a ramp */
   void ring_feed(int n)
   {
      static long tick;
      for (; n > 0; n--, tick++) {
         ring[at] = sin(tick * 0.05) + tick * 0.001;
         at = (at + 1) % size;
         }
   }
   $Cend

   procedure main()
      local buf, i, sum, hi
      buf := array(64, 0.0, "double")     # stays where it is, always
      ring_attach(buf, *buf)
      every i := 1 to 5 do {
         ring_feed(200)
         every 1 to 2000 do list(50)      # make garbage: collections happen
         collect()
         ...

::

   round 1: mean 0.709 max 1.157
   round 2: mean 0.082 max 1.29
   round 3: mean 0.505 max 1.531
   round 4: mean 1.158 max 1.786
   round 5: mean 0.374 max 1.254

With ``array(64, 0.0)`` in place of the typed array, a
collection could move the 64 doubles, and C would go on writing
to where they had been. The program must also keep ``buf``
alive for as long as C uses it: the collector frees an array
that Unicon no longer refers to, whatever C remembers.

The same pattern serves audio buffers and vertex arrays.

8.6 mandel: a C function on several threads
-------------------------------------------

The inner loop is C; threads, rows and output are Unicon. Each
thread computes every fourth row. A thread that is
computing in C does not hold up a collection in the others.

.. code-block:: unicon

   # rows k, k+n, k+2n, ... : each thread stores into its own slots of rows
   procedure band(k, n, w, h)
      local y, row
      every y := k to h - 1 by n do {
         row := array(w, 0, "unsigned char")
         mandel_row(row, w, -2.2, 3.2 / w, -1.2 + 2.4 * y / (h - 1), 60)
         rows[y + 1] := row
         }
   end

Each row is a typed array, so it is outside the block region
and C fills it in place even though the others may collect.
``./mandel 56 15 4`` prints:

::

                                      ....
                                    ...#@.:
                               .......@@@:.... ..
                             ...:@@@@@@@@@@@@@@@.
                   ..........@@@@@@@@@@@@@@@@@@@@+
                 ...@@@@@@@@:@@@@@@@@@@@@@@@@@@@@.
       @@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@+..
                 ...@@@@@@@@:@@@@@@@@@@@@@@@@@@@@.
                   ..........@@@@@@@@@@@@@@@@@@@@+
                             ...:@@@@@@@@@@@@@@@.
                               .......@@@:.... ..
                                    ...#@.:
                                      ....

8.7 gpioblink: GPIO with libgpiod v2
------------------------------------

libgpiod :cite:`libgpiod` drives the GPIO lines of Linux boards
such as the Raspberry Pi through the kernel's character devices.
Version 2 of its interface is a set of opaque objects: a chip, the
settings of a line, a line configuration, a request for lines, and
a buffer of edge events. A ``$C`` block declares the functions,
and nothing is compiled. Each object comes back as a typed
external value, a NULL result fails, and the enums are ints. The
program repeats the values it uses with ``$define``, so that it
builds where ``gpiod.h`` is not installed; where it is,
``$include "gpiod.h"`` defines them all (:ref:`section 7.4
<sec-cfiles>`).

.. code-block:: unicon

   $C
   "gpiod" {
      struct gpiod_chip *gpiod_chip_open(const char *path),
      int gpiod_line_config_add_line_settings(struct gpiod_line_config *c,
         const unsigned int offsets[], size_t n,
         struct gpiod_line_settings *s),
      int gpiod_line_request_wait_edge_events(
         struct gpiod_line_request *r, int64_t timeout_ns),
      ...
   }
   $Cend
   ...
   chip := gpiod_chip_open(chipname) | stop(chipname, ": ", strerror(&errno))
   ...
   every 1 to secs * 4 do {
      gpiod_line_request_set_value(req, led, on := 1 - on)
      if gpiod_line_request_wait_edge_events(req, 250000000) > 0 then {
         n := gpiod_line_request_read_edge_events(req, buf, 16)
         every i := 0 to n - 1 do {
            e := gpiod_edge_event_buffer_get_event(buf, i)
            ...

The LED on line 17 blinks twice a second, and the wait for the
button's edges is the delay. Other threads run while it waits. The line offsets go to C as a list,
which becomes an ``unsigned int`` array for the call. When the
request fails, the program keeps ``&errno`` before the calls that
free the settings, since they may change it.

Unlike the other examples, this one was not run on hardware for
this report. Its prototypes and enum values were checked against
``gpiod.h`` of libgpiod 2 (C API 2.2.1), and the program was run,
interpreted and compiled, against that libgpiod built from
source: it binds, reports the library's version, and reports a
missing chip through ``&errno``. The machine had no GPIO chip,
so the blinking and the button events were run against a
stand-in library with the same functions instead, which checked
the calls, the conversions and the cleanup.

.. _sec-impl:

9. Implementation notes
=======================

**The prototype parser.** ``uffi_parse()`` in
``src/common/uffi.c`` splits the prototype into tokens and reads
a result type, an optional name, and the parameters. Each type
becomes a ``struct uffi_type``: a kind (void, integer, real,
string, array, pointer), a size in bytes, and flags for
unsigned, real, ``const`` and ``_Bool``; a pointer also has its
type name. A struct with a layout is a ``struct uffi_struct``
that lists each field's name, offset, size and type, and keeps
its record constructor once it has been found. The whole
prototype is a ``struct uffi_sig``. The
same parser reads the element type of ``array(n, x, ctype)``,
so the two can never disagree about what a type name means.

``uffi_prep()`` turns the signature into libffi's call
description once, when the function is loaded.
``uffi_call()`` makes the call. Between the run-time system and
``uffi.c`` every value travels in a union as a 64-bit integer,
a double or a pointer; ``uffi_call()`` narrows each argument to
its C width and widens the result. ``src/h/uffi.h`` mentions no
libffi type, so the run-time system is compiled without
libffi's header.

**The procedure.** ``loadfunc()`` builds its procedure block as
it always did. The block has a slot that holds the address of
the C function; for a prototype binding it holds the signature
instead, with a flag beside it that says which. The glue
routine that every loaded function is called through looks at
the flag and either calls the function or hands the signature
and the arguments to ``ffi_dispatch()``. Signatures, like the
procedure blocks, are never freed.

**The call.** ``ffi_dispatch()`` works in a fixed order, because
nothing may allocate in the heap between taking the address of
an array's elements and the return of the C function:

1. Convert every argument. This may allocate, so no address of
   heap data is taken yet. Strings are copied to C memory.
   Arrays that can go in place are only noted.
2. Look at the noted arrays again. Converting a later argument
   can collect, and another thread may meanwhile have turned an
   array into a list. Such an argument gets a copy after all,
   which can collect again, so the check repeats until it finds
   nothing.
3. Take the addresses of the arrays that go in place. Hold
   those outside the block region and copy the others.
4. Call the function with the thread counted out.
5. Release the holds, copy arrays back, and only then build the
   result.

Another thread may change a copied array during the call; C's
values go back into as many elements as it then has.

**Pointers.** The external value for a pointer has three words:
a mark that says the interface made it, the address, and the
address of the type name in the signature it came from.

**Pointers to functions.** For each procedure among the
arguments, ``ffi_dispatch()`` makes a libffi closure from the
signature of the parameter, which was prepared when the function
was loaded, and passes the closure's code address. When C calls
it, an entry point in ``uffi.c`` saves ``errno``, hands the C
arguments to ``ffi_callback()`` in the run-time system, and
stores the result the way libffi expects, widened to a full
word for small integers. ``ffi_callback()`` checks the thread,
puts the arguments on the tended list, and calls the procedure
with ``calliconproc()``, the routine through which signal
handlers and patterns already call procedures. The first error is kept for
the end of the call, and the closures are freed when the call
returns.

``calliconproc()`` used one buffer for its instructions per
program, or per thread, and left the traceback's record of the
current call pointing at the procedure it had called. A call
back that called C with another procedure overwrote the buffer,
and an error after a call back gave a traceback that failed. It
now keeps the buffer on its own stack and puts that record back.

**Arrays.** An array block has a new word, the element kind: 0
for the old arrays of words and doubles, else the element size
with flags for unsigned, real and ``_Bool``. Elements of typed
arrays are read and stored through two routines, ``arr_get()``
and ``arr_set()``. Code that walks the elements of a list
directly, as ``sort()`` does, first replaces a typed array by a
list of its values.

**A fix on the way.** The compiler's glue for loaded functions
left the result where the procedure had been in the argument
list. A call that was resumed, inside ``every`` or with a
generator for an argument, then called the result of the first
call and stopped with error 106. The glue now puts the
procedure back. The glue is shared, so the two-argument form
had the same fault. Two faults in arrays
were fixed as well: ``set(A)`` of an array took no elements,
and a compiled ``p ! A`` passed no arguments.

.. _sec-portability:

10. Portability
===============

What is in place:

**libffi everywhere.** ``configure`` finds libffi through
pkg-config, in Homebrew's directories, or where
``--with-libffi`` says. The CI jobs for Linux, Alpine, macOS,
FreeBSD, Haiku and Windows install it and then check that the
build has the interface, so a ``configure`` that misses the
library fails the job. The Debian, RPM and Arch packages build
with it. A program can ask whether its Unicon has the interface:

.. code-block:: unicon

   if not (&features == "foreign function interface") then
      stop("this Unicon was built without libffi")

**Windows.** Unicon is linked statically on Windows, and libffi
with it, from the MSYS2 package.

**Library names.** The search for bare names is written for each
family of systems (:ref:`section 4.6 <sec-libs>`), so one source
file names the same library everywhere:

.. code-block:: unicon

   $C
   "z" { char *zlibVersion(void) }
   $Cend

finds ``libz.so.1`` on a Linux without the zlib development
package, ``libz.dylib`` on macOS and ``zlib1.dll`` on Windows,
with no ``$ifdef`` in the program.

**Link flags.** The translator's C build uses ``-fPIC`` and
``-Wl,-z,defs`` on Linux and the BSDs but OpenBSD,
``-undefined dynamic_lookup`` and Homebrew's directories on
macOS, and ``icall.c`` on Windows for C in the loadfunc
convention. ``-z defs`` is why a misspelled function is caught
when the program is translated:

.. code-block:: unicon

   $C
   int twice(int n) { return dobule(n); }
   $Cend

On Linux the C compiler warns about ``dobule`` and the linker
stops with ``undefined reference to `dobule'``; the translator
then reports ``the C in $C did not compile``. On macOS and
OpenBSD the library builds, and the mistake shows only when
``twice()`` is called, as the system loader's own error.

What is not done yet:

**Compiler paths with spaces on Windows.** The translator puts
the compiler's name on the command line as it is, so

.. code-block:: sh

   CC="C:/Program Files/LLVM/bin/clang.exe" unicon prog.icn

runs a command named ``C:/Program``, which does not exist. Until
this is fixed, put the compiler's directory on ``PATH`` and give
``CC`` the bare name:

.. code-block:: sh

   PATH="/c/Program Files/LLVM/bin:$PATH" CC=clang unicon prog.icn

**The run-time system from inline C on Windows.** A DLL cannot
call into ``iconx`` by name. C in the loadfunc convention
reaches the run-time system through a table that ``icall.c``
fills in, and the table lacks the functions behind ``IListVal``
and ``RListVal``. Inline C that uses prototypes only is not
affected. Of these two functions, which add up a list of
integers, the first works everywhere but Windows and the second
everywhere:

.. code-block:: unicon

   procedure main()
      L := [3, 4, 5]
      write(sum(L))          # 12, not on Windows yet
      write(sum2(L, *L))     # 12 everywhere
   end

   $C
   #include <stdlib.h>

   /* the loadfunc convention: IListVal calls into the run-time system */
   int sum(int argc, descriptor argv[])
   {
      int n, i, *a;
      long s = 0;
      ArgList(1);
      n = ListLen(argv[1]);
      a = malloc(n * sizeof(int));
      IListVal(argv[1], a);
      for (i = 0; i < n; i++) s += a[i];
      free(a);
      RetInteger(s);
   }

   /* a prototype: the list arrives as a C array */
   long sum2(const int a[], int n)
   {
      long s = 0;
      while (n-- > 0) s += a[n];
      return s;
   }
   $Cend

**Machines with no C compiler.** A program with inline C needs a
compiler every time it is translated, even when its
``prog-c.so`` was built elsewhere and copied beside it:

.. code-block:: sh

   $ unicon prog.icn          # on a machine without cc
   sh: 1: cc: not found
   prog.icn: the C in $C did not compile

There is no way yet to translate against the existing
``prog-c.so``. Programs that only declare library functions
never needed a compiler, so a library declaration with ``as``
names, like the first example of
:ref:`section 7.1 <sec-declare>`, translates on such a machine.

**32-bit Windows.** Calls use the platform's default calling
convention. On 32-bit x86 Windows most of the system's own
functions use another one, ``stdcall``, and a prototype cannot
ask for it. This declaration works on 64-bit Windows, where
there is one calling convention, and corrupts the stack on
32-bit Windows:

.. code-block:: unicon

   $C
   "user32" { int MessageBoxA(void *w, const char *text,
                              const char *title, unsigned type) }
   $Cend

On 32-bit Windows, a wrapper in the block includes
``<windows.h>``, so the C compiler calls the function the right
way, and Unicon calls the wrapper:

.. code-block:: unicon

   $C
   #include <windows.h>
   int message_box(const char *text, const char *title)
   {
      return MessageBoxA(NULL, text, title, MB_OK);
   }
   $Cend

The wrapper needs a C compiler, and it was not run for this
report.

.. _sec-limits:

11. Limits
==========

A prototype cannot express everything a C header can. Most of
what follows has a way around it: a few lines of C in a ``$C``
block that wrap the function, and that Unicon calls instead.

**No array results.** A function that returns ``int *`` or
``double *`` must be declared to return ``void *``, and then
Unicon cannot read the elements. Declared as it is, it is error
205 at the first call:

::

   Run-time error 205
   a function cannot return an array (in int *first_primes(int n))

A wrapper copies the elements into an array that Unicon passes
in:

.. code-block:: unicon

   procedure main()
      local a
      a := array(5, 0, "int")
      primes(a, *a)
      every writes(!a, " ")     # 2 3 5 7 11
      write()
   end

   $C
   static int table[] = {2, 3, 5, 7, 11, 13, 17, 19};
   static const int *prime_table(void) { return table; }

   void primes(int out[], int n)
   {
      const int *p = prime_table();
      int i;
      for (i = 0; i < n && i < 8; i++) out[i] = p[i];
   }
   $Cend

**No pointer filled in by C.** A parameter such as ``char **``
or ``sqlite3 **`` can be declared and can be passed NULL, but
Unicon has no way to make room for C to store a pointer.
``strtol()`` reports where the number ended through such a
parameter; Unicon can pass ``&null`` there, and a wrapper turns
the pointer into an offset when it is wanted:

.. code-block:: unicon

   procedure main()
      local used
      write(strtol("42 apples", &null, 10))    # 42
      used := array(1, 0, "int")
      write(parse("0x1F rest", 16, used), " used ", used[1])  # 31 used 4
   end

   $C
   #include <stdlib.h>
   "c" { long strtol(const char *s, char **end, int base) }

   long parse(const char *s, int base, int used[])
   {
      char *end;
      long v = strtol(s, &end, base);
      used[0] = (int)(end - s);
      return v;
   }
   $Cend

For a handle, an array of one ``intptr_t`` receives the address
as an integer, as ``sqlmini`` does with ``sqlite3_open()``
(:ref:`section 8.3 <sec-examples>`).

**Strings stop at NUL.** A ``char *`` argument is cut at its
first NUL byte as far as C can tell, and a ``char *`` result is
copied up to its first NUL. C cannot write into a string
argument: it gets a copy. Binary data goes in and out in arrays
of ``unsigned char``:

.. code-block:: unicon

   procedure main()
      local s, b, i
      s := "ab\x00cd"
      write(strlen(s))                # 2: C stops at the NUL
      b := array(*s, 0, "uint8_t")
      every i := 1 to *s do b[i] := ord(s[i])
      write(crc32(0, b, *b))          # 4149218125, all five bytes
   end

   $C
   "c" { unsigned long strlen(const char *s) }
   "z" { unsigned long crc32(unsigned long crc,
                             const unsigned char buf[], unsigned len) }
   $Cend

**A char * result is not freed.** The result is copied and the
pointer forgotten, so ``"c" { char *strdup(const char *s) }``
leaks every copy that ``strdup()`` makes. Declare such a
function to return ``void *`` and free the memory in the
program, as :ref:`section 4.9 <sec-free>` shows.

**At most 32 parameters.** A longer prototype is error 205,
``too many parameters``. A wrapper can take the arguments in an
array and pass them on one by one.

**No long double and no complex types.** ``"m" { long double
expl(long double x) }`` is error 205, ``long double is not
supported``. A wrapper computes in ``long double`` and returns a
``double``:

.. code-block:: unicon

   $C
   #include <math.h>
   double exp_ld(double x) { return (double)expl((long double)x); }
   $Cend

**Libraries are never unloaded, and bindings are never freed.**
Each call of the three-argument ``loadfunc()`` parses the
prototype and makes a new procedure, so a program binds a
function once and keeps the procedure:

.. code-block:: unicon

   every x := !data do
      write(loadfunc("m", "cbrt", "double cbrt(double)")(x))  # a binding per value

   cbrt := loadfunc("m", "cbrt", "double cbrt(double)")      # one binding
   every x := !data do write(cbrt(x))

A ``$C`` declaration does this by itself: it binds at the first
call and keeps the procedure (:ref:`section 7.1 <sec-declare>`).

**Nothing checks C.** A wrong prototype, a length that is too
long, or a pointer used after it was freed crashes the program
or corrupts its memory, as it would in C. Here the length is
wrong, and ``memset()`` writes far past the end of the array:

.. code-block:: unicon

   $C
   "c" { void *memset(unsigned char buf[], int c, unsigned long n) }
   $Cend
   ...
   b := array(4, 0, "uint8_t")
   memset(b, 255, 4096)       # 4096 bytes into a 4-byte array

.. _sec-testing:

12. Testing and status
======================

12.1 The test suite
-------------------

``tests/ffi`` has 22 programs with expected output. They are
built against a test library, ``ffitest.c``, and are skipped
with a message in a build without the interface.

.. list-table:: Tests in tests/ffi
   :header-rows: 1

   * - Test
     - What it covers
   * - ``ffitypes``
     - integers of every width at their limits, ``_Bool``, reals, mixed and ten-parameter calls, strings (UTF-8, NULL both ways), ``void``, extra arguments, generator arguments
   * - ``ffierrors``
     - twenty-five bad prototypes and layouts with their reasons; wrong and out-of-range arguments
   * - ``ffiptr``
     - typed pointers, NULL results, the wrong pointer type, ``void *`` both ways
   * - ``ffiarrays``
     - arrays in place, lists copied in and back, ``const``, narrower element types, bad elements
   * - ``ffityped``
     - typed arrays in place and copied, values that do not fit on the way back, ``_Bool`` against ``uint8_t``, values too big for a ``float``
   * - ``ffipinned``
     - C keeps a pointer into arrays made by ``array()`` through collections
   * - ``ffithreadgc``
     - other threads collect during a call; a held array gives error 220; arrays made by ``list()`` are copied back
   * - ``ffithreads``
     - four threads call the same bound functions
   * - ``ffierrno``
     - ``&errno`` after calls that set ``errno``, leave it alone, and fail
   * - ``ffifree``
     - a ``void *`` result read through a C helper and freed
   * - ``ffivarargs``
     - ``...``: ``int`` and ``long long`` at their edges, reals, strings, NULL, ``[type, value]`` lists with promotions, typed pointers and ``sscanf()`` into an array and a list, wrong and out-of-range values
   * - ``ffistruct``
     - structs by value and by pointer, results, ``as``, ``const``, a field the struct does not list, ``char`` arrays, ``void *`` fields, a layout written by hand, wrong records and field values
   * - ``fficallback``
     - procedures as pointers to functions: ``qsort()``, every argument and result kind, struct pointers written back, NULL, nesting, a collection while C holds an array, failures and wrong results
   * - ``fficbthread``
     - a procedure called from a thread that C started
   * - ``ffilibc``
     - glibc and libm by file name, ``FILE *`` (Linux only)
   * - ``ffibare``, ``ffidotted``
     - bare library names; a dotted name with two versions, of which the newer must be chosen
   * - ``cdecl``
     - ``$C`` declarations, ``as``, a ``.c`` entry
   * - ``cinline``
     - inline C, ``static``, two blocks in one file, the loadfunc convention, ``#include`` beside the source
   * - ``cinclude``
     - ``$include`` of a ``.c`` file and of headers with and without a ``.c`` file; constants from ``#define`` and ``enum``
   * - ``cthreadgc``
     - ``LeaveRuntime()`` and ``EnterRuntime()``: other threads collect during a wait in the loadfunc convention, and the argument is read again after
   * - ``cerrors``
     - the translator's messages
   * - ``cdemos``
     - the ``ringstat`` and ``mandel`` examples, cut down to output that is the same everywhere

Arrays are also tested where libffi is not needed:
``tests/general/bigarray`` (arrays from ``array()`` and
``list()``, error 220, memory given back), ``tests/general/typedarray`` (every element type at its
limits, sections, copies, and the operations that give lists)
and ``tests/thread/arrayq`` (the message queue operators on
arrays).

12.2 What has been checked where
--------------------------------

For this report the 22 tests of ``tests/ffi`` were run on
Ubuntu 24.04 (x86_64, gcc 13.3, libffi from the distribution),
with the interpreter and with the compiler (``unicon -C -fa``).
All pass in both. Six of the seven examples of ``uni/cint``
were built and run there, and their output is in
:ref:`section 8 <sec-examples>`; ``gpioblink`` ran against libgpiod
with no GPIO chip, and against a stand-in library
(:ref:`section 8.7 <sec-examples>`).

Everything else is for CI to check: the other Linux
distributions, Alpine on x86 and emulated riscv64, macOS on
Intel and ARM, FreeBSD, Haiku, Windows (UCRT64), arm64 under the
thread stress job, and the thread sanitizer build. The macOS
BSD and Haiku jobs skip ``ffilibc``, which names glibc's
libraries. The Windows jobs skip it too, and ``cinline``,
``cerrors`` and ``fficbthread``: ``cinline`` needs the missing
part of the run-time table (:ref:`section 10 <sec-portability>`),
``cerrors`` runs the translator through ``sh``, and
``fficbthread`` starts a POSIX thread. Builds without threads
skip ``fficbthread`` too.

.. _sec-future:

13. Future work
===============

**Callbacks that outlive the call.** A GUI or audio library
keeps a function pointer and calls it later, often from a thread
of its own. That needs a pointer that lives until the program
frees it, and a way to run the procedure on a Unicon thread,
for instance through a message queue.

**More in structures.** A layout could hold a struct inside a
struct, an array of numbers, or a union, and a list of records
could stand for an array of structs.

**Pointer results as arrays and out-parameters.** A way to
receive a pointer through a parameter with its type kept, and
to read the elements behind a pointer result, would remove the
two workarounds of :ref:`section 11 <sec-limits>`.

**Constants.** A ``$C`` block cannot see the ``#define`` and
``enum`` constants of a header. A program repeats them with
``$define``, as ``sqlmini`` does.

**Windows.** Quoting the compiler's path, completing the table
that gives inline C the run-time system, and a calling
convention word for 32-bit builds
(:ref:`section 10 <sec-portability>`).

**Translating without a compiler.** A mode in which the
translator uses a ``prog-c.so`` that is already there, and does
not rebuild it, would let a program with inline C be translated
on a machine without a C compiler. A check of the C text
against the one the library was built from would also save the
rebuild on every translation.

**Inline C inside compiled programs.** Under ``iconc`` the C of
a ``$C`` block could be compiled into the executable. The
shared library works there today.

Acknowledgments
===============

This interface stands on the work of others. U. Batchu
designed the first ``$C`` interface. Kostas N. Oikonomou, who
joined Bell Labs in 1982 and was at AT&T Labs Research from
2003 to 2020, rebuilt it as ``cip.nw``, gave ``$C`` the form
it still has, and is one of the authors of ``icall.h`` with
Gregg Townsend and others; his contributions to Unicon also
include additions to the IPL's ``strings`` and ``io``
procedures and the ``pqueue`` and ``doptions`` packages of
``uni/lib``, and the preface of *Programming with Unicon*
:cite:`Jeffery:PwU` says of him and Phillip Thomas that "in
many ways this is their book". Brian Tiffin called C from
Unicon through libffi years before this interface, in his book
*Unicon Programming*, and the lists that give an argument after
``...`` its C type come from his ``uniffi``. Don Ward wrote the ``sqlite``, ``SHA``
and ``bitman`` plugins, is one of the authors of ``icall.h``,
and has worked with libgpiod v2; this interface was influenced
by his work and what it needed. Anthony Green and the other
authors of libffi :cite:`libffi` did the hard part for every
platform.

References
==========

.. bibliography:: utr31.bib
