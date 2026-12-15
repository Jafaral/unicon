:title: Selectable Random Number Engines in Unicon
:author: Jafar Al-Gharaibeh
:trnumber: 32
:date: November 2026
:copyright: 2026, Jafar Al-Gharaibeh
:abstract: Unicon's random operator ?x has always drawn from one
   31-bit linear congruential generator whose state is the keyword
   &random. This report describes how a program selects a
   different generator, an engine, for ?x. Engines are crypto
   handles opened with mode "e?". Assigning one to &random makes
   ?x draw from it in the current thread, assigning an integer or
   string seeds it, and assigning &null returns to the built-in
   generator. &random remains an integer. The report covers the
   available engines, seeding, saving and restoring state, threads,
   errors and tests, engines that a program supplies in C, and the
   design questions that are still open.
:keywords: Unicon, random numbers, &random, random operator, PRNG,
   CSPRNG, SplitMix64, OpenSSL, runtime, technical report.
:docclass: report

.. _sec-intro:

1. Introduction
===============

``?x`` produces a random element of ``x``: an integer in ``1..n`` for
``?n``, a real in ``[0,1)`` for ``?0``, and a character, element or
field for a string, cset, list, set, table or record. All of these
draw from one generator, by default a small built-in one.

This report describes how a Unicon program chooses the generator
behind ``?x``. A generator that can be chosen is called an *engine*.
An engine is a crypto handle opened with mode ``e?`` (UTR 27), and it
is put to work by assigning it to ``&random``:

.. code-block:: unicon

   r := open("splitmix64", "e?")
   &random := r             # ?x now draws from r
   &random := 2026          # seed r
   roll := ?6
   &random := &null         # back to the built-in generator

Four kinds of assignment do all the work:

.. list-table::
   :header-rows: 1

   * - Assignment
     - Effect
   * - ``&random := r``
     - Install engine ``r`` for ``?x`` in the current thread
   * - ``&random := i``
     - Seed the generator in use with the integer ``i``
   * - ``&random := s``
     - Seed the generator in use with the string ``s``
   * - ``&random := &null``
     - Return to the built-in generator

``&random`` is still an integer whenever it is read. A program that
never assigns a handle to ``&random`` behaves as it always has.

:ref:`Section 2 <sec-background>` describes the built-in generator and
the work that led to this design. Sections 3 to 7 describe engines and
how ``&random`` selects, seeds and reports them.
:ref:`Section 8 <sec-threads>` covers threads,
:ref:`section 9 <sec-errors>` errors, and
:ref:`section 10 <sec-open>` the questions that are not settled. Tests
and examples close the report.

.. _sec-background:

2. Background
=============

.. _sec-builtin:

2.1 The built-in generator
--------------------------

The built-in generator is a linear congruential generator. Its whole
state is the integer value of ``&random``. Assigning an integer to
``&random`` seeds it, and reading ``&random`` gives its current state,
so a sequence can be replayed:

.. code-block:: unicon

   saved := &random
   x := ?1000               # draw some numbers
   &random := saved
   x = ?1000                # succeeds: the same number again

Each thread has its own ``&random``. Its initial value comes from the
operating system (``getentropy``, ``arc4random_buf``, ``/dev/urandom``
or ``RtlGenRandom``), or from the clock if the system offers none, so
different runs draw different numbers unless the program seeds
``&random`` itself.

The generator has two limits. Its state is 31 bits, so it has at most
``2^31`` distinct sequences and ``?n`` can reach at most ``2^31``
distinct values however large ``n`` is. Its low bits are weak, as in
every power-of-two linear congruential generator. It suits games and
quick simulations. It does not suit statistics-heavy work, and it must
never produce secrets: anyone who sees a few outputs can compute the
rest.

.. _sec-pr200:

2.2 PR #200: loadable generator libraries
-----------------------------------------

Don Ward's PR #200, loadable random number generator libraries,
inspired this work. PR #200 showed what a choice of generators behind
``?x`` gives Unicon programs, with libraries for Rabbit, RANLUX++, the
GSL collection and the Mersenne Twister. PR #200 also showed that
users can add generators of their own without rebuilding Unicon.

PR #200 defined a compact library interface for this purpose. A
generator library supplies six entry points: ``startRng``,
``putSeed``, ``getRandomFpt``, ``getRandomBits``, ``getRandomInt`` and
``getErrorText``.

This report pursues the same goals on top of crypto handles. Engines
written in C by the program (:ref:`section 3.3 <sec-custom>`) follow
the model of PR #200's library interface, and a Rabbit engine written
that way reproduces the output of PR #200's Rabbit generator exactly
(:ref:`section 11 <sec-tests>`).

.. _sec-engines:

3. Engines
==========

3.1 Opening an engine
---------------------

Mode ``e?`` of UTR 27, the short form of ``e`` with ``op=rand``, opens
crypto handles that produce random bytes. The ``open()`` target names
the source:

.. code-block:: unicon

   r := open("default", "e?")
   key := reads(r, 32)

Every such handle is an engine. A handle owns its state, so a program
can hold several engines, including several of the same kind. Source
names are case-insensitive.

.. list-table:: Engines
   :header-rows: 1

   * - Target
     - Source
     - Can be seeded
     - ``&random`` is its state
   * - ``default``
     - OpenSSL's shared DRBG (``RAND_bytes``)
     - no
     - no
   * - ``os``
     - The operating system's CSPRNG
     - no
     - no
   * - ``rdrand``, ``rdseed``
     - The x86-64 instructions, raw
     - no
     - no
   * - ``ctr-drbg``, ``hash-drbg``, ``hmac-drbg``, ``seed-src`` and
       other OpenSSL names
     - A private OpenSSL 3 ``EVP_RAND`` instance
     - no
     - no
   * - ``splitmix64``
     - SplitMix64 (64-bit builds)
     - yes
     - yes
   * - Any name, with ``provider=custom``
     - C functions in the program (:ref:`section 3.3 <sec-custom>`)
     - yes
     - no

``splitmix64`` is the one engine meant for repeatable sequences. It
has 64 bits of state and period ``2^64``, it passes BigCrush, and
every 64-bit value is a valid seed. It is fast and it is not secure.
Opened without ``seed=``, it starts from a seed supplied by the
operating system. It exists only in 64-bit builds; on a 32-bit build
``open()`` fails with error text 1311.

The other engines are secure sources. They are seeded by the
operating system or by OpenSSL and cannot be made to repeat. The names
that go to OpenSSL need OpenSSL 3. An unknown name, or a source this
machine lacks, fails ``open()`` with error text 1311.

Unicon's own names come before OpenSSL's. ``provider=`` names where
the target is looked up: ``unicon`` for Unicon's own engines,
``openssl`` for OpenSSL's ``EVP_RAND`` names, ``custom`` for an engine
written in C in the program, and any other value for one OpenSSL
provider, such as ``fips``.
``r["provider"]`` reports which one supplied the engine (UTR 27).

.. code-block:: unicon

   r := open("ctr-drbg", "e?", "provider=fips")

Engines exist only in builds with OpenSSL, because crypto handles do
(:ref:`section 10.2 <sec-noopenssl>`).

.. _sec-handle:

3.2 Operations on the handle
----------------------------

An engine handle supports the following operations, whether or not it
is installed in ``&random``.

.. list-table::
   :header-rows: 1

   * - Operation
     - Result
   * - ``reads(r, n)``, ``read(r)``
     - ``n`` random bytes, or 32 for ``read()``, as UTR 27 describes
   * - ``r["source"]``
     - The engine's name. For an OpenSSL source it is OpenSSL's
       spelling, such as ``CTR-DRBG``
   * - ``r["state"]``
     - The engine's state, an integer, for an engine whose whole state
       is one integer (``splitmix64``). Fails for the other engines
   * - ``Attrib(r, "seed=" || s)``
     - Seeds the engine with ``s``, which is read as a string seed is
       in :ref:`section 5.1 <sec-seedforms>`
   * - ``open(name, "e?", "seed=" || s)``
     - Opens the engine and seeds it with ``s``

On ``splitmix64`` the bytes that ``reads()`` produces are the engine's
words in little-endian order. Each call consumes whole words, so
``reads(r, 3)`` advances the engine by one word.

``read()``, ``reads()`` and ``seed=`` act on the same state that
``?x`` uses when the handle is installed. If the handle is installed
in the current thread, ``&random`` follows them.

Like the other ``Attrib()`` settings of crypto handles,
``Attrib(r, "seed=" || s)`` produces ``s`` when the engine takes the
seed. On an engine that cannot be seeded, ``open()`` with ``seed=`` and
``Attrib()`` with ``seed=`` fail and leave the engine as it is. Both
set ``&errornumber`` and ``&errortext`` to 1319. The other attributes
of an ``e?`` handle are fixed by ``open()``; setting one with
``Attrib()`` fails with 1316.

.. code-block:: unicon

   r := open("splitmix64", "e?", "seed=2026")
   write(r["source"], " ", r["state"])     # splitmix64 2026
   Attrib(r, "seed=" || r["state"])        # no change; produces "2026"
   Attrib(open("os", "e?"), "seed=1") |
      write(&errortext)                    # cannot be seeded

.. _sec-custom:

3.3 Engines written in C
------------------------

With ``provider=custom``, ``open()`` takes its target as the name of
an engine written in C in the program itself, in ``$C`` blocks or in
files that ``$cinclude`` binds (UTR 31). The engine is a set of C
functions whose names start with the engine's name. ``open()`` finds
them among the program's global procedures, as ``proc()`` finds a
procedure, and the runtime then calls them directly.

.. list-table:: Functions of an engine named NAME
   :header-rows: 1

   * - Function
     - Purpose
   * - ``size_t NAME_size(void)``
     - Required. The size of the engine's state in bytes, from 1 to
       ``2^30``
   * - ``uint64_t NAME_next(void *s)``
     - The next 64-bit word. An engine has ``NAME_next`` or
       ``NAME_next32``
   * - ``uint32_t NAME_next32(void *s)``
     - The next 32-bit word, for an engine without ``NAME_next``. A
       64-bit word is two calls, the first giving its low half
   * - ``void NAME_seed(void *s, uint64_t v)``
     - Seeds the engine with an integer. An engine has ``NAME_seed``,
       ``NAME_seedbytes`` or both
   * - ``void NAME_seedbytes(void *s, const char *b, size_t n)``
     - Seeds the engine with ``n`` bytes
   * - ``double NAME_real(void *s)``
     - Optional. A real in ``[0,1)``, which ``?x`` then uses as
       :ref:`section 7 <sec-draws>` describes

``s`` is the engine's state: ``NAME_size()`` bytes, zero-filled, that
``open()`` allocates for each handle. Only the engine's functions read
it, so the parameter may be declared as any pointer type, such as
``uint64_t *``. The state is cleared and freed with the handle.

On a 32-bit build each result of ``NAME_next`` supplies two words,
the low half first, so ``reads()`` produces the same bytes as on a
64-bit build.

``NAME_seed`` may take a ``uint32_t`` instead. ``NAME_seed`` and
``NAME_seedbytes`` may return ``int``: any value other than 0 refuses
the seed, with the result described for an engine that cannot be
seeded (:ref:`section 5.3 <sec-unseedable>`). ``NAME_seedbytes`` may omit
``n`` and take a NUL-terminated string; a seed that contains a NUL
byte is then refused.

Seeds reach the engine as follows:

* An integer goes to ``NAME_seed``. An engine without ``NAME_seed``
  receives the integer's decimal digits through ``NAME_seedbytes``, so
  ``&random := 42`` and ``&random := "42"`` give it the same seed.
* A string goes to ``NAME_seedbytes`` unchanged. An engine without
  ``NAME_seedbytes`` receives the integer the string converts to, or
  else the string folded to 64 bits, through ``NAME_seed``. An engine
  that has both receives a string that converts to an integer through
  ``NAME_seed``, as :ref:`section 5.1 <sec-seedforms>` describes for
  other engines.
* An engine that has not been seeded before its first draw is seeded
  with bytes from the operating system.

A name of the form ``pkg::NAME`` opens an engine whose functions are
declared in package ``pkg``. ``r["source"]`` is the target as given,
and ``r["provider"]`` is ``custom``.

When a function is missing or its prototype does not match,
``open()`` fails with ``&errortext`` 1311 and a detail that names the
function, for example ``no C function mt_next`` or ``mt_next is not
uint64_t mt_next(void *)``. A Unicon procedure with an engine
function's name is not accepted in its place.

Every call into an engine holds one lock, so a handle that several
threads share takes each step of the engine once
(:ref:`section 8 <sec-threads>`). Engines written in C need both
OpenSSL and the foreign function interface in the build.

A complete engine, xorshift64*:

.. code-block:: unicon

   procedure main()
      &random := open("xs", "e?", "provider=custom", "seed=1") |
         stop(&errortext)
      every 1 to 5 do writes(?6, " ")
      write()
   end

   $C
   #include <stdint.h>
   #include <stddef.h>

   size_t xs_size(void) { return sizeof(uint64_t); }
   void xs_seed(uint64_t *s, uint64_t v) { *s = v ? v : 1; }
   uint64_t xs_next(uint64_t *s)
   {
      uint64_t x = *s;
      x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
      *s = x;
      return x * 0x2545F4914F6CDD1DULL;
   }
   $Cend

Two complete engines are among the foreign function interface
examples (UTR 31, section 8.8): ``mtengine``, the 64-bit Mersenne
Twister, and ``rabbitengine``, the Rabbit stream cipher of PR #200's
rngRbt plugin, which gives the same draws as that plugin.

PR #200's six entry points correspond to these functions:
``startRng`` to ``NAME_size`` and the allocation of the state,
``putSeed`` to ``NAME_seed`` and ``NAME_seedbytes``,
``getRandomBits`` and ``getRandomInt`` to ``NAME_next``, and
``getRandomFpt`` to ``NAME_real``. ``getErrorText`` has no
counterpart, because the runtime reports errors through
``&errortext``.

.. _sec-selecting:

4. Selecting an Engine
======================

``&random := r`` installs the engine ``r``. From then on, every form
of ``?x`` in the current thread draws from ``r``. If another engine
was installed, ``r`` replaces it; the replaced engine keeps its own
state in its handle.

``&random := &null`` removes the installed engine. The built-in
generator resumes where it was when the first engine was installed:
its state is set aside while engines are in use and is not disturbed
by them. With no engine installed, ``&random := &null`` has no effect.

.. code-block:: unicon

   &random := 5
   &random := r             # the built-in generator is set aside at 5
   every 1 to 10 do ?100    # draws from r
   &random := &null
   write(&random)           # 5

The value of the expression ``&random := r`` is ``&random`` after the
assignment, which is an integer, not ``r``.

``r`` must be an open ``e?`` handle. Any other file, or a closed
handle, is run-time error 1316.

Installing an engine affects only the current thread and the threads
it starts afterwards (:ref:`section 8 <sec-threads>`). The installed
engine is kept alive by ``&random``: a program does not need to keep
the handle in a variable of its own.

.. _sec-seeding:

5. Seeding
==========

Assigning an integer or a string to ``&random`` seeds the generator in
use. With no engine installed that is the built-in generator, and the
assignment behaves as it always has. With an engine installed, the
seed goes to the engine.

.. list-table::
   :header-rows: 1

   * - Assignment
     - No engine installed
     - Engine ``r`` installed
   * - ``&random := 42``
     - Seed the built-in generator
     - Seed ``r`` with 42; error 1319 if ``r`` cannot be seeded
   * - ``&random := "123"``
     - Seed the built-in generator with 123
     - Seed ``r`` with 123; error 1319 if ``r`` cannot be seeded
   * - ``&random := "abc"``
     - Error 101
     - Seed ``r`` with the bytes of the string; error 1319 if ``r``
       cannot be seeded

.. _sec-seedforms:

5.1 Integer and string seeds
----------------------------

With an engine installed, a string is first converted to an integer,
as for the built-in generator. ``&random := "123"`` and
``&random := 123`` therefore give the same sequence.

A string that does not convert, or that converts to an integer too
large for a word, seeds the engine with its bytes. A hex key such as
``"9f86d081884c7d65"`` is used as bytes.

Any string that reads as a number is converted, however it is written.
``" 42"``, ``"42.0"``, ``"4.2e1"`` and ``"16r2A"`` all seed with 42,
and ``"3.7"`` seeds with 3. A key that must be used as bytes should
therefore not look like a number.

Values of other types are converted to an integer as they are for the
built-in generator: a real is truncated, and a value that does not
convert, including a large integer, is error 101.

5.2 Seeding ``splitmix64``
--------------------------

``splitmix64`` takes an integer seed as its state. Seed 0 produces the
published SplitMix64 sequence, whose first word is
``16rE220A8397B1DCDAF``.

A string seed is folded into the state eight bytes at a time,
little-endian, with the last chunk zero-padded. Each chunk is mixed
with SplitMix64's output function, and the length is mixed in last, so
``"a"`` and ``"a\0"`` give different states. The same string always
gives the same state.

.. _sec-unseedable:

5.3 Engines that cannot be seeded
---------------------------------

``splitmix64`` is the only engine that can be seeded. Assigning a seed
to ``&random`` while any other engine is installed is run-time error
1319, *random source cannot be seeded*, with the engine handle as the
offending value.

This is an error rather than a failure because a seed is nearly always
a statement of its own. A failure there would go unnoticed, and a
program that expects a repeatable sequence would silently not get one.
As with any run-time error, setting ``&error`` converts it to failure:

.. code-block:: unicon

   &random := open("os", "e?")
   &error := 1
   if not (&random := 42) then
      write("not seeded: ", &errortext)

Seeding through the handle follows the convention of crypto handle
settings instead (:ref:`section 3.2 <sec-handle>`): ``open()`` and
``Attrib()`` with ``seed=`` fail and set ``&errornumber`` and
``&errortext`` to 1319, without a run-time error.

.. _sec-reading:

6. Reading and Restoring State
==============================

6.1 The value of ``&random``
----------------------------

``&random`` is always an integer.

* With no engine installed it is the built-in generator's state.
* With an engine whose state is a single integer (``splitmix64``) it
  is that engine's state, and it follows every draw. The state is a
  signed word, so it is negative about half the time.
* With any other engine it is the state of the built-in generator that
  was set aside, and it does not change as the engine draws.

For the built-in generator and ``splitmix64`` the integer is
maintained as draws happen, so reading ``&random`` costs nothing
extra.

6.2 Saving and restoring
------------------------

With the built-in generator or ``splitmix64`` in use, saving
``&random`` and assigning it back resumes the sequence exactly:

.. code-block:: unicon

   &random := open("splitmix64", "e?", "seed=2026")
   saved := &random
   x := ?1000
   &random := saved
   x = ?1000                # succeeds: the same number again

The same can be done through the handle, with ``r["state"]`` and
``Attrib(r, "seed=" || state)``, whether or not ``r`` is installed.

With a secure engine installed there is no state to save. Reading
``&random`` still succeeds, but assigning the value back is a seed and
raises error 1319.

With an engine written in C installed, assigning the value back
seeds the engine with it, which does not resume its sequence.

``&random`` reports only a state that is one integer. How an engine
with larger state would save and restore it is an open question
(:ref:`section 10.1 <sec-bigstate>`).

.. _sec-reversible:

6.3 Reversible assignment and swaps
-----------------------------------

Reversible assignment undoes everything it changed. When
``&random <- x`` or ``&random <-> y`` is resumed, the engine that was
installed before, the state of the built-in generator and the value of
``&random`` all come back.

An engine that is installed both before and after gets its old state
back if it can be seeded, as the built-in generator does, even if
other threads drew from it in the meantime. Draws already taken from a
secure source are not returned to it.

A swap, ``:=:`` or ``<->``, that would raise error 1319 raises it
before either operand changes. A swap that meets a closed engine or a
value of the wrong type raises its error as the corresponding
assignment would; if ``&random`` is the right operand, the left
operand has been assigned by then.

.. _sec-draws:

7. How ``?x`` Draws
===================

The built-in generator keeps its historical mapping, a real in
``[0,1)`` scaled by ``n``, so every existing seeded sequence is
unchanged. With an engine installed:

* ``?n`` draws a full word and rejects the lowest ``2^w mod n``
  values, where ``w`` is the word size, so every value in ``1..n`` is
  equally likely for any ``n`` that fits a word;
* ``?0`` uses the top 53 bits of a word as the fraction of a real (on
  a 32-bit platform, 27 and 26 bits of two words);
* strings, csets, lists, sets, tables and records use the mapping of
  ``?n`` on their size;
* large-integer ``?n`` builds its digits from successive reals, as it
  does for the built-in generator, so it is not exactly uniform.

An engine written in C that supplies ``NAME_real``
(:ref:`section 3.3 <sec-custom>`) keeps its own mapping: ``?0`` is
its real, and ``?n`` and the structure forms scale that real by ``n``
as the built-in generator scales its own. A real outside ``[0,1)`` is
run-time error 1318.

``splitmix64`` computes each word directly. The secure sources supply
words from their byte stream, one source call per word, so ``?x`` on
them is far slower. They are for programs that need unpredictable
draws, not fast ones. In one measurement on x86-64 Linux, twenty
million ``?100`` took 0.7 seconds with the built-in generator, 1.1
with ``splitmix64``, 7 with ``os`` and 17 with ``default``.

With no engine installed, the only cost of this design to ``?x`` is
one test per draw.

If the installed engine cannot deliver, ``?x`` is run-time error 1318.
If its handle has been closed, ``?x`` is run-time error 1316.

.. _sec-threads:

8. Threads and Co-expressions
=============================

The installed engine is per thread, like ``&random`` itself.

A new thread starts on the engine its creator had installed when it
started the thread, with ``thread`` or ``spawn()``. A program that
chose a secure source therefore keeps it in every thread it starts.
The new thread's built-in generator gets a fresh seed of its own, and
the thread resumes from that seed if it assigns ``&null``. A thread
whose creator had no engine starts on the built-in generator.

The creator and the new thread share one handle, and so one state.
Draws from a shared handle are safe, and their interleaving between
threads is unspecified. On ``splitmix64`` and on engines written in C
each draw takes its own step of the engine, so the threads together draw exactly the values one
thread would draw from the same seed, in some order. A thread that
wants a repeatable stream of its own installs its own handle:

.. code-block:: unicon

   t := thread {
      &random := open("splitmix64", "e?", "seed=" || n)
      work()
      }

A shared handle must stay open while other threads draw from it.
Closing it, like closing any crypto handle that another thread is
using, is an error in the program.

Co-expressions that run in one thread share its engine, exactly as
they share ``&random``.

``keyword("random", ce)`` gives the ``&random`` variable of ``ce``'s
thread. For the current thread, assigning to it is the same as
assigning to ``&random``. For another thread, used for debugging and
monitoring, only an integer can be assigned, and it changes only that
thread's integer: it does not install, remove or seed an engine there,
and the next draw from a ``splitmix64`` engine installed there
replaces it.

In the interpreter, a ``trap()`` handler runs between instructions, in
whichever thread reaches an instruction boundary first, so ``?x`` and
``&random := n`` in a handler act on that thread's engine. Programs
compiled with ``iconc``, and concurrent builds without C11 atomics,
run a handler as soon as the signal arrives, which can be in the
middle of a draw. There a handler should draw only from the built-in
generator or ``splitmix64``, because the OpenSSL sources cannot be
entered again while a draw is under way.

.. _sec-errors:

9. Errors
=========

.. list-table::
   :header-rows: 1

   * - Code
     - Raised when
   * - 101
     - Assigning to ``&random`` a value that is neither a handle,
       ``&null``, a string, nor convertible to an integer; with no
       engine installed, a string that does not convert to an integer.
       In a build without OpenSSL, assigning any file
   * - 1316
     - Assigning a file that is not an open ``e?`` handle (the
       offending value is that file); seeding through ``&random``
       after the installed handle was closed (the offending value is
       the handle); drawing with ``?x`` after the installed handle was
       closed (no offending value)
   * - 1318
     - The installed engine cannot produce bytes, or an engine written
       in C produced a real outside ``[0,1)``
   * - 1319
     - Assigning a seed to ``&random`` while the installed engine
       cannot be seeded (the offending value is the handle)

These are run-time errors, and ``&error`` converts them to failure.

Operations on the handle itself do not raise these errors. They set
``&errornumber`` and ``&errortext`` instead: 1311 when ``open()``
meets an unknown or unavailable source or an engine written in C with
a missing or mistyped function, 1316 for an ``Attrib()``
setting other than ``seed=``, 1318 when ``read()`` or ``reads()``
cannot get bytes from the source, and 1319 for ``seed=`` on an engine
that cannot be seeded.

.. _sec-open:

10. Open Questions
==================

The following are not decided and are not implemented.

.. _sec-bigstate:

10.1 State of larger engines
----------------------------

Today ``r["state"]`` exists only for ``splitmix64``, whose state is
one integer. Engines written in C have no way to export their state. Engines whose state does not fit an integer need another
way to save and restore it. One proposal is for ``r["state"]`` to
produce a string and ``Attrib(r, "state=" || s)`` to restore it, with
the string carrying the engine's name, a length and a checksum so that
a state from one engine is rejected by another.

.. _sec-noopenssl:

10.2 Engines without OpenSSL
----------------------------

``e?`` handles exist only in builds with OpenSSL, because crypto
handles do. ``os``, ``rdrand``, ``rdseed`` and ``splitmix64`` use
nothing from OpenSSL and could be offered in every build.

10.3 Optimizing compiler
------------------------

For type inference in ``iconc``, ``&random`` stays an integer and an
assignment to it has no effect on types. The procedures that bind an
engine's C functions are reached only by name, from the runtime;
``iconc`` keeps every procedure named in an ``invocable``
declaration, as the procedures of ``$C`` are, and infers their types
as if the runtime called them. The run-time code is shared with the interpreter. The tests of
engines written in C run in the compiler's test runs; the other engine
tests are not yet part of them, and the timing of
``trap()`` handlers differs under ``iconc``
(:ref:`section 8 <sec-threads>`).

.. _sec-tests:

11. Acceptance Tests
====================

``tests/crypto/engine.icn`` checks the following against
``tests/crypto/stand/engine.std``:

* ``splitmix64`` reproduces the published test vector for seed 0, and
  ``&random`` follows ``reads()``.
* Engines can be installed, replaced and removed, and the built-in
  generator resumes where it was.
* ``saved := &random; ...; &random := saved`` resumes ``splitmix64``
  exactly, for ``?n``, ``?0``, strings, lists and large integers.
* A string seed is the integer it converts to, or else its bytes.
  ``Attrib(r, "seed=...")`` and ``r["state"]`` agree with ``&random``.
* Under an engine, ``?n`` and ``?0`` stay in range and ``?3`` is
  balanced.
* Seeding a secure engine through ``&random`` is error 1319 with the
  handle as the offending value. ``Attrib()`` and ``open()`` with
  ``seed=`` fail with 1319 without a run-time error, and ``Attrib()``
  produces the seed when the engine takes it.
* Wrong files and closed handles raise 1316.
* Resumed ``<-`` and ``<->`` restore the generator, and swaps that
  would raise 1319 change neither operand.
* An engine held only by ``&random`` survives garbage collection.
* A co-expression draws from its thread's engine. A new thread starts
  on its creator's engine, or on the built-in generator if its creator
  had none.

``tests/thread/tengine.icn`` has four threads draw from one shared
``splitmix64`` handle at once. Sorted, their draws are exactly those
one thread makes from the same seed.

The seeded sequences of the built-in generator are checked by the
existing tests of ``?x``, whose expected output has not changed.

``tests/rand/pr200-rabbit.out`` records the output of PR #200's Rabbit
generator for six seeds, produced by ``tests/rand/pr200-rabbit.icn``
on a build of PR #200.

The tests of engines written in C, in ``tests/ffi``, run both
interpreted and compiled with ``iconc``:

* ``randcustom`` (64-bit builds): a Mersenne Twister engine
  (MT19937-64) reproduces the published first output for seed 5489,
  and draws through ``?x``, ``Attrib()`` and ``&random`` agree. Engines with only
  ``NAME_next32`` or only ``NAME_seedbytes`` receive words and seeds
  as :ref:`section 3.3 <sec-custom>` describes, and missing or
  mistyped functions, and Unicon procedures in their place, are
  rejected with the function named.
* ``randrabbit``: a Rabbit engine (RFC 4503) with its own reals
  reproduces ``tests/rand/pr200-rabbit.out`` exactly for all six
  seeds.
* ``randcthread``: three threads and the main one draw from one
  shared Mersenne Twister handle. Sorted, their draws are exactly
  those one thread makes from the same seed.
* ``randpkg``: an engine declared in a package opens as
  ``pkg::NAME`` and not as ``NAME``.
* ``randcerr``: an engine's real outside ``[0,1)`` is error 1318, and
  a refused seed is error 1319 (interpreter only).

.. _sec-examples:

12. Examples
============

A repeatable simulation:

.. code-block:: unicon

   sim := open("splitmix64", "e?", "seed=2026")
   &random := sim
   every 1 to 1000 do roll := ?6
   &random := &null
   close(sim)

Checkpoint and resume:

.. code-block:: unicon

   &random := open("splitmix64", "e?")
   saved := &random
   x := ?1000
   &random := saved
   x = ?1000                           # succeeds: the same number

Secure choices, such as a password from a word list:

.. code-block:: unicon

   sec := open("os", "e?")
   &random := sec
   pw := ""
   every 1 to 6 do pw ||:= ?words
   &random := &null                    # back to the built-in generator
   close(sec)

For one expression only, reversible assignment puts the previous
generator back when the expression is done:

.. code-block:: unicon

   (&random <- sec) & (pw := ?words) & &fail

Several engines at once:

.. code-block:: unicon

   sim := open("splitmix64", "e?")
   sec := open("default", "e?")
   &random := sim
   nonce := reads(sec, 12)             # bytes from another engine

A seed that the generator in use may not accept:

.. code-block:: unicon

   procedure seed(n)
      &error := 1
      if &random := n then &error := 0
      else write(&errout, "seed ignored: ", &errortext)
   end

.. _sec-ack:

13. Acknowledgments
===================

Don Ward's work on loadable random number generators in PR #200
inspired this design. PR #200 made the case for choosing the generator
behind ``?x`` and for letting users add generators without rebuilding
Unicon. PR #200 also defined the compact library interface that
engines written in C follow (:ref:`section 3.3 <sec-custom>`), and
PR #200's Rabbit generator provides the reference output that the
Rabbit engine in the tests reproduces.
