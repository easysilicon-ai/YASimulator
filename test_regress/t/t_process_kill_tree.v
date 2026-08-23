// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// process::kill() terminates the process and all its sub-processes
// (IEEE 1800-2023 9.7); killing a finished process is a no-op for the
// process itself but still terminates its running descendants.

module t;

  bit child_fired;
  bit grandchild_fired;
  bit sub_fired;
  process parent;
  process child;
  process fin;
  process sub;

  initial begin
    // Parent blocks forever; child and grandchild would fire later
    fork
      begin
        parent = process::self();
        fork
          begin
            child = process::self();
            fork
              #30 grandchild_fired = 1;
            join_none
            #20 child_fired = 1;
          end
        join_none
        wait (0);
      end
    join_none

    // Branch that finishes immediately but leaves a running descendant
    fork
      begin
        fin = process::self();
        fork
          begin
            sub = process::self();
            #50 sub_fired = 1;
          end
        join_none
      end
    join_none

    wait (parent != null);
    wait (child != null);
    wait (fin != null);
    wait (sub != null);
    #1;
    if (fin.status() != process::FINISHED) $stop;

    parent.kill();
    fin.kill();
    #1;

    if (parent.status() != process::KILLED) $stop;
    if (child.status() != process::KILLED) $stop;
    // Kill of a finished process leaves its own state untouched
    if (fin.status() != process::FINISHED) $stop;
    if (sub.status() != process::KILLED) $stop;

    #100;
    if (child_fired) $stop;
    if (grandchild_fired) $stop;
    if (sub_fired) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
