..
   SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
   SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

OpenNoC on YAS
==============

Run from a built YAS source tree with Python 3.8 or later, GNU Make and a
C++20 compiler. The example expects a separate checkout of OpenNoC. It was
tested with the ``formal`` branch at
``f2bf4beb53bf40633b9e7b1da9bac4c72ef60291``.

.. code-block:: bash

   export OPENNOC_ROOT=/path/to/OpenNoC
   make -C examples/opennoc
   python3 examples/opennoc/run.py "$OPENNOC_ROOT" --fourstate
   python3 examples/opennoc/run.py "$OPENNOC_ROOT" --top tb_rni --serial-axi

The default command builds and runs both original testbenches. The script
selects this checkout's ``bin/verilator``, ``bin/verilator_bin`` and
runtime headers explicitly. It prints the binary and version at startup.
Build YAS again after changing compiler sources.

Inputs and checks
-----------------

The runner reads ``rtl/file_list_tb.f`` from OpenNoC, with timing and
assertions enabled. The original Makefile uses VCS. A YAS ``--pipe-filter``
removes the stray backslash before ``ERROR TIMEOUT`` in ``tb_rni.sv`` and
translates its two FSDB calls to standard VCD tasks. Tracing also adds a
VCD dump block to ``tb_hnf``. No OpenNoC files are modified. The bind
monitors only read DUT ports.

- ``tb_hnf`` runs with ``TB_INFO`` for detailed comparison messages. All
  136 case files must match the testbench manifest. Each case must finish
  in order and report matching SF status, L3 status, L3 data and SN data.
  The runner reconstructs 633 RN flits from the case files, including
  148 requests. It checks each channel in order at the HNF boundary,
  accounting for the testbench's ID substitutions. The SN model generates
  the remaining traffic. All 830 transfers count toward the channel totals.
- ``tb_rni`` uses ``ASSERT_CHECKER_ON`` and must report
  ``test_result:PASSED``. The monitor checks 27 read bursts and 27 write
  bursts, IDs, beat counts, LAST and response codes. The runner checks all
  241 AXI read data beats against the testbench's fixed CHI data pattern,
  all 242 AXI write stimulus beats and 27 write responses. It matches
  36 ReadOnce and 36 WriteUniquePtl requests with CHI responses by
  transaction ID, checks data beat positions and counts credit returns.
  These checks reflect the supplied parameters and traffic. They do not
  establish full CHI or AXI protocol compliance.

At link shutdown, ``tb_rni.sv`` drives ``RXDATFLITV`` from two processes.
The shutdown process requests 15 credit returns while the idle read driver
continues clearing the same signal on rising edges. The runner requires
all 15 returns to reach the RNI. The order between these processes is
unspecified, so a simulator can print ``PASSED`` while missing those returns.

``--serial-axi`` sets OpenNoC's ``AW_AFTER_AR_EN``. The first write waits
for the testbench's ``AR_SIM_DONE`` flag. The last read responses can still
overlap writes. In this revision the four paired-read sequences in
``tb_rni.sv`` can sample one ``RLAST`` twice. Manually disabling
``AW_TEST_EN`` can therefore start link shutdown early and trigger the
RXDAT L-Credit assertion. For a separate read-only experiment, wait for
a new rising clock edge between the first and second completion checks in
each pair. The runner keeps the original stimulus and timing unchanged.

Two other switches in this OpenNoC revision require care. When both
``AR_TEST_EN`` and ``AW_TEST_EN`` are disabled, the testbench starts credit
returns before link initialization. This triggers the RXDAT L-Credit
assertion. With ``HNF_DELAY_ONE_CYCLE`` enabled, the L3 write data arrives
one clock after its write enable in case 11. The original L3 data check
then fails. Both configurations are disabled in the supplied sources.

The default build keeps the design's width, latch and other warnings in
``verilation.log`` with ``-Wno-fatal``. Simulation errors, timeouts, missing
results and mismatches return a nonzero exit status.

Performance and logs
--------------------

.. code-block:: bash

   python3 examples/opennoc/run.py "$OPENNOC_ROOT" -j 8 --repeat 5
   python3 examples/opennoc/run.py "$OPENNOC_ROOT" --top tb_hnf --trace

``-j`` controls build jobs. Simulation uses one thread by default.
``--threads N`` changes simulation parallelism. ``--native`` requests ``-O3
-march=native`` for the generated C++. Use the default two-state mode for
fast runs and the experimental ``--fourstate`` mode for X/Z checks.
``--trace`` records a VCD at depth two.

Each configuration has a separate directory under
``examples/opennoc/obj_dir`` or ``--work-dir``. The directory contains
``command.txt``, ``build.log``, the compiled model and ``run-N.log`` files.
``verilation.log`` retains the last full translation log across cache hits.
A new invocation reuses unchanged builds and replaces logs of the same
name. The reported median measures process startup through simulation exit,
including monitor output. It excludes the build and Python log checks. The
default timeout is 60 seconds per simulation.

Repeated runs must agree on the cycle, channel and recorded fields of every
transfer. To compare a different configuration against a previous run, save
the monitored logs as ``tb_hnf.log`` and ``tb_rni.log`` and pass their
directory with ``--compare``. Use the same AXI stimulus mode for both runs.

.. code-block:: bash

   mkdir -p /tmp/opennoc-logs
   for top in tb_hnf tb_rni; do
       cp "examples/opennoc/obj_dir/${top}-2state-t1/run-1.log" "/tmp/opennoc-logs/${top}.log"
   done
   python3 examples/opennoc/run.py "$OPENNOC_ROOT" --fourstate --compare /tmp/opennoc-logs
