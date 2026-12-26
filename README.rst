..
   SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
   SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

Welcome to YAS 1.0
==================

YAS (Yi's Agentic Simulator) is an open-source compiled RTL simulator for
Verilog and SystemVerilog. It develops the compiler and simulation runtime
needed to run both RTL designs and substantial SystemVerilog verification
environments, including UVM 1.2, SystemVerilog Assertions (SVA), four-state
logic, constrained random stimulus, and functional coverage.

`ranxi <https://github.com/Ranxi>`_ maintains YAS at EasySilicon. YAS
builds on `Verilator <https://verilator.org/>`_ and is developed
independently. Both simulators compile the design into C++ for native
execution. See the `citation metadata <CITATION.cff>`_ to cite this
release.

What YAS Adds Beyond Verilator
==============================

The following are the main areas of functionality and compatibility work
beyond YAS's inherited Verilator baseline.

UVM 1.2 verification environments
---------------------------------

YAS supports running UVM 1.2 testbenches, with compiler and runtime
extensions for the language features exercised by UVM and commercial
verification IP:

- Class inheritance, parameterized classes, virtual methods,
  factory-created objects, and the type and scope resolution required by
  UVM packages.
- Component hierarchies, configuration and resource databases, sequences,
  sequencers, drivers, monitors, and transaction-level communication.
- Blocking class tasks, process context, nested ``fork``/``join``
  execution, event waits, and process termination. These are needed for
  concurrent UVM phases, traffic generators, and completion handling.
- DPI integration and the generated calling conventions needed to connect
  SystemVerilog verification code to native support libraries.

The work includes fixes for interactions between these features: virtual
task overrides that suspend, class members carrying four-state values, and
process context that must survive generated-function splitting.

SystemVerilog Assertions
------------------------

YAS extends temporal assertion compilation with an NFA-based lowering pass
that turns multi-cycle sequences and properties into executable state and
match logic. The supported forms include cycle delays and delay ranges,
repetitions, implication, sequence combinations, ``first_match``, and
``throughout``. Supported ``intersect`` and ``within`` forms also receive
dedicated lowering.

Assertion support covers clock selection, sampled-value functions,
``disable iff`` handling, assertion action blocks, and assertion coverage.
YAS also adds handling for four-state sampled expressions and
sequence-event interactions. Regression tests exercise both successful
matches and failing assertions, including end-of-simulation behavior for
strong properties.

Four-state simulation
---------------------

The optional ``--fourstate`` mode carries ``0``, ``1``, ``X``, and ``Z``
through the compiler and runtime. YAS adds four-state representations,
expression lowering, assignment handling, and event dependencies so that
unknown and high-impedance values can affect simulation behavior.

This work extends into verification data structures and interfaces:

- Packed and unpacked values, class members, arrays, queues, and
  dynamically indexed reads and writes.
- Casts, comparisons, conditional expressions, and conversions between
  two-state and four-state types.
- Supported resolved-net and multiple-driver cases, including tri-state
  interfaces and propagation across hierarchy.
- Assertions, randomization, functional coverage, value formatting, and
  waveform output that must preserve or interpret unknown bits correctly.

Four-state support remains experimental and requires explicit enablement.
Two-state simulation is the default. See the command reference for
supported combinations and current restrictions.

Constrained random stimulus
---------------------------

YAS improves the constraint and randomization paths used by UVM sequences
and VIP configuration objects. This includes finite-domain sampling, inline
constraints, nested objects and arrays, and interactions with typed and
four-state data.

The implementation also addresses failed-randomization rollback and the
ordering of randomization callbacks. These details matter when a testbench
retries randomization or relies on object state established by its
callbacks.

Functional coverage
-------------------

YAS extends coverage beyond RTL instrumentation with SystemVerilog
``covergroup``, ``coverpoint``, and ``cross`` compilation and runtime
support. The implementation includes automatic and explicit bins, supported
transition bins, wildcard bins, ignored and illegal bins, and coverage
options.

Additional work handles coverage sampling from class-based testbenches,
four-state bin matching, instance and type coverage accounting, and
coverage data collection and merging. These capabilities allow
VIP-generated traffic to contribute functional coverage alongside code and
assertion coverage.

Optional UVM library compilation reuse
--------------------------------------

YAS provides optional reuse of generated C++ library objects, including
stable parts of UVM 1.2. ``--output-groups-library <numfiles>`` separates
eligible library code into reusable compilation groups and a library
archive.

The object cache checks generated sources, compiler identity, compilation
options, platform, and dependency contents before reusing an object. Code
specialized for a particular testbench or VIP remains separate when it
cannot be safely shared. Compatible installations can also supply a
read-only UVM 1.2 seed cache.

This facility is disabled by default. Use a positive group count to enable
it, or ``--output-groups-library 0`` to disable it explicitly. It reuses
native compilation results; SystemVerilog parsing, elaboration, and C++
generation still run unless the unchanged-input shortcut applies.

Compilation and simulation engineering
--------------------------------------

YAS includes improvements to incremental generated builds, four-state
lowering scalability, and the scheduling and execution paths exercised by
large UVM environments. These changes are developed together with focused
regression tests for the affected language and runtime behavior.

Generated multithreaded models also offer the optional runtime argument
``+verilator+mtasks+serial``. It executes the complete MTask dependency
graph in topological order on the evaluation thread, allowing workloads
with high thread-coordination overhead to use serial graph execution.
Parallel graph execution remains the default.

Performance depends on the design, verification environment, compiler
options, and available hardware. Compilation reuse and scheduling options
should be evaluated against the same workload and simulation configuration.

Build and Usage
===============

Build from the source tree:

.. code-block:: bash

   autoconf
   ./configure --enable-ccwarn
   make -j8
   bin/verilator --version

For compatibility with existing projects, executable names, generated
runtime APIs, and many options retain their historical spellings, including
``verilator``, ``verilator_bin``, and ``verilated*``. These names are also
used by YAS's build scripts and documentation.

The compiler and simulation runtime report YAS 1.0. The
``VERILATOR_VERSION_INTEGER`` macro, ``find_package(verilator)``, and
``pkg-config --modversion verilator`` retain the upstream API level of
5.051 for existing build scripts.

For example, compile a SystemVerilog testbench with timing and assertions:

.. code-block:: bash

   bin/verilator --binary --timing --assert --top-module tb tb.sv
   ./obj_dir/Vtb

Add ``--fourstate`` when the testbench requires YAS's experimental
four-state mode. UVM and VIP projects also need their package files,
include paths, DPI libraries, and project-specific options; use their
integration instructions.

Documentation and Development
=============================

- `Installation and dependencies <docs/guide/install.rst>`_
- `Compiler command reference <docs/guide/exe_verilator.rst>`_
- `Simulation runtime <docs/guide/simulating.rst>`_
- `Language support and restrictions <docs/guide/languages.rst>`_
- `Coverage processing <docs/guide/exe_verilator_coverage.rst>`_
- `Compiler internals <docs/internals.rst>`_
- `OpenNoC simulation <examples/opennoc/README.rst>`_
- `Contribution guidelines <docs/CONTRIBUTING.rst>`_

Some inherited documentation still uses the Verilator name. For
YAS-specific behavior, use the source and documentation in this repository
together. Bug reports should include the YAS revision, compiler and runtime
options, and a reproducer where possible.

Acknowledgments
===============

YAS 1.0 (27 December 2026) is a modified version of `Verilator commit
3dbfa7708
<https://github.com/verilator/verilator/commit/3dbfa7708f15c5840230bb9176d60a235be4d4d3>`_.
We thank Wilson Snyder and the `Verilator contributors
<docs/guide/contributors.rst>`_ for the compiler, runtime, tests, and
documentation. The `upstream contributor list <docs/CONTRIBUTORS>`_ and
original copyright notices are preserved.

Open License
============

YAS retains the copyright and license notices of its Verilator foundation,
including Copyright 2003-2026 Wilson Snyder, and the notices accompanying
individual files.

YAS is free software, distributed under the GNU Lesser General Public
License Version 3 or the Perl Artistic License Version 2.0, as specified by
the applicable file notices. See the `LGPL and GPL texts <LICENSE>`_ and
the `Artistic License 2.0 <LICENSES/Artistic-2.0.txt>`_ for details.
