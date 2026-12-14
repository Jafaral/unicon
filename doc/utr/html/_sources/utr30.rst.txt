:title: Selectable Random Number Engines in Unicon
:author: Jafar Al-Gharaibeh
:trnumber: 30
:date: November 2026
:copyright: 2026, Jafar Al-Gharaibeh
:abstract: Unicon's random operator ``?x`` and its seed ``&random`` have
   always been driven by one 31-bit linear congruential generator. This
   report describes how a program selects a different generator, an
   *engine*, without new functions or keywords and without changing
   what ``&random`` is. Engines are crypto handles opened with
   ``op=rand``; assigning one to ``&random`` makes ``?x`` draw from it
   in the current thread, assigning an integer or string seeds it, and
   assigning ``&null`` returns to the built-in generator. ``&random``
   remains an integer. The report also records the design questions
   that are still open, chiefly whether engines can be loaded from
   shared libraries.
:keywords: Unicon, random numbers, &random, random operator, PRNG,
   CSPRNG, SplitMix64, OpenSSL, runtime, technical report.
:docclass: report

.. _sec-intro:

1. Introduction
===============

``?x`` produces a random element of ``x``: an integer in ``1..n`` for
``?n``, a real in ``[0,1)`` for ``?0``, a character, element or field
for a string, cset, list, set, table or record. Every one of these
draws from the same generator, a linear congruential generator whose
whole state is the integer value of ``&random``. Assigning
``&random`` seeds it; reading ``&random`` gives its current state, so

.. code-block:: unicon

   saved := &random
   ...                      # draw some numbers
   &random := saved         # and replay them

replays a sequence. The initial value comes from the operating system
(``getentropy``, ``arc4random_buf``, ``/dev/urandom`` or
``RtlGenRandom``) rather than the clock, so different runs draw
different numbers unless the program seeds ``&random`` itself.

The generator has two well-known limits. Its state is 31 bits, so it
has at most ``2^31`` distinct sequences and ``?n`` can reach at
most ``2^31`` distinct values whatever ``n`` is; and its low bits
are weak, as in every power-of-two LCG. It is fine for games and
quick simulations and unsuitable for statistics-heavy work. It must
never produce secrets: anyone who sees a few outputs can compute the
rest.

PR #200 (Don Ward) addressed this with loadable generator libraries
and a ``&random`` whose value became the loaded generator's state, a
list. That design changed the type of ``&random`` and exposed the
live state through ordinary values, which broke the save-and-restore
idiom above in several ways. This report keeps the goal of PR #200, a
choice of generators behind ``?x``, and reaches it through mechanisms
Unicon already has.

1.1 Requirements
----------------

* Programs that do not ask for anything new behave exactly as before:
  the same seeds give the same sequences, and ``&random`` is an
  integer.
* A program can choose a modern generator for ``?x``, seed it
  repeatably, and choose a cryptographically secure one when it
  needs to.
* Generators are values the program can hold, so several can be in
  use at once and each can also be read as a byte stream.
* Nothing in the design is specific to one generator or one user.
* No new built-in functions or keywords.

.. _sec-engines:

2. Engines Are Crypto Handles
=============================

UTR 27 introduced ``op=rand`` crypto handles, which produce random
bytes. The ``open()`` target names the source, and the source decides
their strength:

.. code-block:: unicon

   r := open("default", "e", "op=rand")
   key := reads(r, 32)

Any such handle is an *engine*. It owns its state, so a program can
hold several engines, including several of the same kind, and read
bytes from any of them with ``read()`` and ``reads()`` whether or not
it drives ``?x``.

.. list-table:: Built-in engines
   :header-rows: 1

   * - Target
     - Source
     - Seedable
     - ``&random`` tracks state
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
   * - ``ctr-drbg``, ``hash-drbg``, ``hmac-drbg``, ``seed-src``, ...
     - A private OpenSSL 3 ``EVP_RAND`` instance
     - no
     - no
   * - ``splitmix64``
     - SplitMix64 (64-bit builds)
     - yes
     - yes

``splitmix64`` is the one built-in engine meant for repeatable
sequences: 64 bits of state, period ``2^64``, passes BigCrush, and
every 64-bit value is a valid seed. It exists only in 64-bit builds,
so a program that uses it does not run on a 32-bit build. The others
are secure sources; they are seeded by the operating system and cannot
be made to repeat. The names that go to OpenSSL (``ctr-drbg`` and the
rest) need OpenSSL 3.

``r["source"]`` names an engine, as for any ``op=rand`` handle; for an
OpenSSL source it is OpenSSL's spelling, such as ``CTR-DRBG``.
``r["state"]`` is the engine's state, an integer, for an engine whose
whole state is one integer (``splitmix64``); for the others it fails.
``Attrib(r, "seed=" || s)`` seeds an engine whether or not it is
installed, and ``open()`` takes ``seed=`` too; ``s`` is read as a
string seed is in :ref:`sec-random`. Seeding an engine that cannot be
seeded this way fails with error text 1319, as other crypto handle
settings do. ``read()``, ``reads()`` and
``seed=`` on one handle draw from, and change, the same state that
``?x`` uses when the handle is installed.

.. code-block:: unicon

   r := open("splitmix64", "e", "op=rand", "seed=2026")
   Attrib(r, "seed=" || r["state"])    # no change

.. _sec-random:

3. ``&random`` Selects and Seeds
================================

The engine behind ``?x`` is chosen by assigning to ``&random``. What
the assignment does depends on the type of the value assigned, and
each case keeps the meaning ``&random`` has today: *assigning to
``&random`` seeds the generator in use*.

.. list-table::
   :header-rows: 1

   * - Assignment
     - No engine installed
     - Engine ``r`` installed
   * - ``&random := r``
     - install ``r``
     - replace it with ``r``
   * - ``&random := 42``
     - seed the built-in generator (as before)
     - seed ``r`` with the integer; error 1319 if ``r`` cannot be
       seeded
   * - ``&random := "..."``
     - as before: ``"123"`` seeds with 123, ``"abc"`` is an error
     - ``"123"`` seeds ``r`` with 123; any other string seeds it with
       its bytes; error 1319 if ``r`` cannot be seeded
   * - ``&random := &null``
     - no effect (formerly error 101)
     - uninstall ``r``; the built-in generator resumes where it was

Installing an engine affects only the current thread; see
:ref:`sec-threads`.

With an engine installed, a string is first converted to an integer,
as for the built-in generator, so ``&random := "123"`` and
``&random := 123`` give the same sequence. A string that does not
convert, or converts to an integer too large for a word, seeds the
engine with its bytes, so a hex key such as ``"9f86d081884c7d65"`` is
used as bytes. A string that reads as a number is converted, however
it is written: ``" 42"``, ``"42.0"``, ``"4.2e1"`` and ``"16r2A"`` all
seed with 42, and ``"3.7"`` with 3. A key that must be used as bytes
should therefore not look like a number. Other types (reals, csets)
are converted to an integer as they are today.

Assigning a seed to an engine that cannot be seeded is run-time error
1319, with the engine as the offending value. A seed is nearly always
a statement of its own, where a failure would go unnoticed and a
program that expects repeatability would silently not get it. As with
any run-time error, setting ``&error`` turns it into failure.

The value of ``&random := r`` is ``&random`` afterwards, an integer,
not ``r``.

``splitmix64`` takes an integer seed as its state. A string seed is
folded into the state eight bytes at a time (little-endian, the last
chunk zero-padded), each chunk mixed with SplitMix64's output
function, and the length is mixed in last, so ``"a"`` and ``"a\0"``
differ; the same string always gives the same state.

Reversible assignment undoes all of this. When ``&random <- x`` or
``&random <-> y`` is resumed, the engine that was installed before,
the built-in generator's state and ``&random`` all come back. An
engine installed both before and after gets its old state back if it
can be seeded, as the built-in generator does, even if other threads
drew from it meanwhile; draws already taken are not returned to a
secure source. A swap with ``&random`` that would raise 1319 because
the engine cannot be seeded raises it before either variable changes;
one
that meets a closed engine or a value of the wrong type raises the
error as an assignment would.

.. _sec-reading:

4. Reading ``&random``
======================

``&random`` is always an integer.

* With no engine installed it is the built-in generator's state, as
  before.
* With an engine whose state is a single integer (``splitmix64``) it
  is that engine's state, and it follows every draw. Saving it and
  assigning it back resumes the sequence exactly, as with the
  built-in generator. The state is a signed word, so it is negative
  half the time.
* With any other engine it keeps the built-in generator's state at
  the time the engine was installed, since such an engine cannot be
  seeded. Saving and assigning back is meaningful only for an engine
  whose ``r["state"]`` succeeds.

Earlier drafts let reading ``&random`` produce a string snapshot for
engines with larger state, or fail for engines whose state cannot be
exported. Neither is possible without changing dereferencing, which
cannot fail and must not allocate, in every part of the runtime that
reads a variable. An engine with larger state saves and restores it
through its handle instead (:ref:`sec-open`).

For the built-in generator and ``splitmix64`` the integer is
maintained as draws happen, so reading ``&random`` costs nothing
extra, and ``?x`` with no engine installed costs one test.

.. _sec-draws:

5. How ``?x`` Uses an Engine
============================

The built-in generator keeps its historical mapping, a real in
``[0,1)`` scaled by ``n``, so every existing sequence is unchanged.
For an engine:

* ``?n`` draws a full word and rejects the lowest
  ``2^w mod n`` values, so every value in ``1..n`` is
  equally likely for any ``n``;
* ``?0`` uses the top 53 bits of a word as the fraction of a real
  (on a 32-bit platform, 27 and 26 bits of two words);
* strings, csets, lists, sets, tables and records use ``?n`` on their
  size;
* large-integer ``?n`` builds its digits from successive reals, as
  before, so it is not exactly uniform.

Engines that produce bytes (all the secure sources) supply words from
their byte stream, one source call per word, so ``?x`` on them is far
slower than on the built-in generator or ``splitmix64``: they are for
programs that need unpredictable draws, not fast ones. In one
measurement on x86-64 Linux, twenty million ``?100`` took 0.7 seconds
with the built-in generator, 1.1 with ``splitmix64``, 7 with ``os``
and 17 with ``default``. If an engine cannot deliver, ``?x`` signals
run-time error 1318.

.. _sec-threads:

6. Threads and Co-expressions
=============================

The installed engine is per thread, like ``&random`` itself. A new
thread starts on the engine its creator had installed when it started
the thread (``thread`` or ``spawn()``), so a program that chose a secure source keeps it in every
thread it starts. Its built-in generator gets its own fresh seed,
which it resumes from if it assigns ``&null``. A thread whose creator
had no engine starts on the built-in generator. Draws from a shared
handle are serialized, and their interleaving is unspecified; a
thread that wants a repeatable stream of its own installs its own
handle, as in

.. code-block:: unicon

   t := thread {
      &random := open("splitmix64", "e", "op=rand", "seed=" || n)
      work()
      }

A shared handle must stay open while other threads draw from it:
closing it, like closing any crypto handle that another thread is
using, is an error in the program.

Co-expressions that share a thread share its engine, exactly as they
share ``&random``.

``keyword("random", ce)`` gives the ``&random`` variable of ``ce``'s
thread. Assigning to it in the current thread is the same as assigning
to ``&random``. Assigning an integer to another thread's, for
debugging and monitoring, changes only the integer, and a draw from an
engine installed there replaces it.

In the interpreter, a ``trap()`` handler runs between instructions, in
whichever thread reaches an instruction boundary first, so its ``?x``
and ``&random := n`` act on that thread's engine. Programs compiled
with iconc, and concurrent builds without C11 atomics, run a handler
as soon as the signal arrives, which can be in the middle of a draw:
there a handler should draw only from the built-in generator or
``splitmix64``, because the OpenSSL sources cannot be entered again
while a draw is under way, and such a draw may fail with error 1318.

.. _sec-errors:

7. Errors
=========

.. list-table::
   :header-rows: 1

   * - Code
     - Raised when
   * - 101
     - Assigning a value that is neither a handle, ``&null``, a
       string, nor convertible to an integer (unchanged); in a build
       without OpenSSL, assigning any file
   * - 1316
     - Assigning a file that is not an open ``op=rand`` handle, or
       drawing from or seeding the installed handle after it was
       closed (the offending value is then the handle)
   * - 1318
     - The installed engine cannot produce bytes
   * - 1319
     - Assigning a seed to ``&random`` while the installed engine cannot
       be seeded (the offending value is the handle). ``Attrib()`` and
       ``open()`` with ``seed=`` fail instead and set ``&errortext``

.. _sec-open:

8. Open Questions
=================

These are not decided and are not implemented.

8.1 Loadable engines
--------------------

PR #200's central aim was to let users add generators (Rabbit,
RANLUX++, the GSL collection, the Mersenne Twister) without rebuilding
Unicon. The design above leaves a single place for that: another source
of ``op=rand`` engines next to the built-in ones and OpenSSL's. Two
routes exist.

* **OpenSSL providers.** OpenSSL 3 loads ``EVP_RAND`` implementations
  from providers; anything a provider adds is already reachable by
  name. Writing a provider is heavier than PR #200's six-function
  interface, and it requires OpenSSL 3.
* **A Unicon engine interface.** A versioned table of entry points,
  close to PR #200's (``startRng``, ``putSeed``, ``getRandomFpt``,
  ``getRandomBits``, ``getRandomInt``, ``getErrorText``), with per-handle state owned by
  the engine, explicit state export and import as bytes, ``dlopen``
  with ``RTLD_NOW``, and engines identified by name. PR #200's
  libraries would port almost unchanged.

The alternative is to build chosen generators into the runtime and
add no loading mechanism at all. GSL cannot be built in: it is GPL.

8.2 Engine-supplied mappings
----------------------------

Some generators produce reals natively (RANLUX, many GSL generators),
and PR #200's libraries supply their own real (``getRandomFpt``),
which ``?x`` scales. Reproducing a PR #200 sequence exactly requires
that mapping, not the unbiased one of :ref:`sec-draws`. An engine
interface would let an engine supply a native real, used by ``?x`` in
place of the word-based mapping.

8.3 State of larger engines
---------------------------

Engines whose state does not fit an integer need another way to save
and restore it: ``r["state"]`` producing a string, and
``Attrib(r, "state=" || s)`` restoring it. The string would carry the
engine's name, a length and a checksum, so a state from one engine is
rejected by another.

8.4 Engines without OpenSSL
---------------------------

``op=rand`` handles exist only in builds with OpenSSL, because crypto
handles do. ``os``, ``rdrand``, ``rdseed`` and ``splitmix64`` need
nothing from OpenSSL and could be offered in every build.

8.5 Optimizing compiler
-----------------------

The type abstraction of ``&random`` stays *integer*, so ``iconc``
needs no change for reading it. Its type inference for
``&random := r`` treats the assignment as converting ``r`` to an
integer; the run-time behavior is correct, but ``iconc`` does not know
that ``&random`` may hold a handle's effect.

.. _sec-tests:

9. Acceptance Tests
===================

* Every seeded sequence of the built-in generator is unchanged, for
  every form of ``?x`` including large integers.
* ``splitmix64`` reproduces the published test vector, and
  ``saved := &random; ...; &random := saved`` resumes it exactly.
* Installing, replacing and uninstalling engines; the built-in
  generator resumes after uninstalling.
* Seeding a secure engine through ``&random`` is error 1319; a string seed is the integer it
  converts to, or else its bytes; ``Attrib(r, "seed=...")`` and
  ``r["state"]`` agree with ``&random``.
* ``?n`` is unbiased under an engine for ``n`` that fits a word;
  ``?0`` is in ``[0,1)``.
* A new thread starts on its creator's engine, or on the built-in
  generator with its own seed if its creator had none.
* Engines reproduce published reference output where it exists.
  ``tests/rand/pr200-rabbit.out`` records PR #200's Rabbit generator
  for six seeds; a Rabbit engine must reproduce it byte for byte.

.. _sec-examples:

10. Examples
============

A repeatable simulation:

.. code-block:: unicon

   sim := open("splitmix64", "e", "op=rand", "seed=2026")
   &random := sim
   every 1 to 1000 do roll := ?6
   &random := &null
   close(sim)

Checkpoint and resume:

.. code-block:: unicon

   saved := &random
   x := ?1000
   &random := saved
   x = ?1000                           # succeeds: same number

Secure choices, such as a password from a word list:

.. code-block:: unicon

   sec := open("os", "e", "op=rand")
   &random := sec
   pw := ""
   every 1 to 6 do pw ||:= ?words
   &random := &null                    # back to the built-in generator
   close(sec)

For one expression only, reversible assignment puts the previous
engine back when it is done:

.. code-block:: unicon

   (&random <- sec) & (pw := ?words) & &fail

Several engines at once:

.. code-block:: unicon

   sim := open("splitmix64", "e", "op=rand")
   sec := open("default", "e", "op=rand")
   &random := sim
   nonce := reads(sec, 12)             # bytes from another engine
