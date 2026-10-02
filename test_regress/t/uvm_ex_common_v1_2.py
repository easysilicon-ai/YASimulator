# DESCRIPTION: Verilator: UVM 1.2 official example regression table/runner
# pylint: disable=R0913,R0914
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

# Shared runner for the frozen official UVM 1.2 example regression
# (see t/uvm/v1_2/source.json).  Example sources come from the sibling
# uvm-1.2 checkout referenced by source.json "local_source_tree".

import os
import re


def examples_tree(test):
    # test.root is relative to the driver working directory; resolve to an
    # absolute path so os.path.isabs() tests on derived paths work
    return os.path.abspath(os.path.join(test.root, "..", "uvm-1.2"))


def examples_available(test):
    return os.path.isdir(os.path.join(examples_tree(test), "examples"))


def make_example(name,
                 subdir,
                 files,
                 incdirs=None,
                 runsets=None,
                 exp_fatals=0,
                 defines=None,
                 vflags=None,
                 coverage=False):
    return {
        "name": name,
        "subdir": subdir,
        "files": files,
        "incdirs": incdirs or [],
        "runsets": runsets or [""],
        "exp_fatals": exp_fatals,
        "defines": defines or [],
        "vflags": vflags or [],
        "coverage": coverage,
    }


def run_examples(test, examples, use_dpi):
    tree = examples_tree(test)
    exroot = os.path.join(tree, "examples")
    packed = ("t/uvm/uvm_pkg_all_v1_2_dpi.svh" if use_dpi else "t/uvm/uvm_pkg_all_v1_2_nodpi.svh")
    # Developers can rerun only named failures without rebuilding every example in the table.
    # CI leaves this unset and always exercises the complete list.
    requested = set(filter(None, os.getenv("VERILATOR_UVM_EXAMPLES", "").split(',')))
    for ex in examples:
        if requested and ex["name"] not in requested:
            continue
        src = os.path.join(exroot, ex["subdir"])
        mdir = os.path.join(test.obj_dir, ex["name"])
        prefix = "V" + ex["name"].replace("-", "_")
        incdirs = (["+incdir+t/uvm", "+incdir+" + src, "+incdir+" + tree + "/src"] +
                   ["+incdir+" + d for d in ex["incdirs"]])
        srcfiles = [f if os.path.isabs(f) else os.path.join(src, f) for f in ex["files"]]
        # The packed library must be compiled before the example sources:
        # several examples `include "uvm_pkg.sv", which the packed file
        # neutralizes via the UVM_PKG_SV include guard only when parsed
        # first.  driver.py places v_flags2 ahead of top_filename on the
        # command line, so the packed file rides at the end of the flags.
        flags = ([
            "--binary",
            test.build_jobs_groups,
            "--CFLAGS -O0",
            "-Wno-fatal",
            "-Wno-TIMESCALEMOD",
        ] + ex["defines"] + ex["vflags"] + incdirs + ["-Mdir", mdir, "--prefix", prefix, packed])
        if use_dpi:
            flags += ["--vpi", "t/uvm/v1_2/dpi/uvm_dpi.cc"]
        test.compile(top_filename=srcfiles[0], v_other_filenames=srcfiles[1:], v_flags2=flags)
        # driver.py caches file contents per filename, and every example
        # reuses vlt_compile.log, so read the compile log directly
        with open(test.compile_log_filename, encoding="latin-1") as fh:
            clog = fh.read()
        if re.search(r"%(Error|Warning)-(UNSUPPORTED|CONSTRAINTIGN|COVERIGN)", clog, re.MULTILINE):
            test.error("forbidden diagnostic in " + test.compile_log_filename)
        for runi, runset in enumerate(ex["runsets"]):
            runlog = os.path.join(mdir, "vlt_sim" + str(runi) + ".log")
            runflags = ["+UVM_NO_RELNOTES"] + runset.split()
            coverage_file = os.path.join(mdir, "coverage" + str(runi) + ".dat")
            if ex["coverage"]:
                runflags.append("+verilator+coverage+file+" + coverage_file)
            test.execute(executable=os.path.join(mdir, prefix),
                         all_run_flags=runflags,
                         logfile=runlog)
            test.file_grep(runlog, r"UVM_ERROR\s*:\s*0")
            test.file_grep(runlog, r"UVM_FATAL\s*:\s*" + str(ex["exp_fatals"]))
            if ex["coverage"]:
                test.file_grep(coverage_file, "\\x01t\\x02covergroup")
