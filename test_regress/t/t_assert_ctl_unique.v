// DESCRIPTION: Verilator: Assertion control for unique, unique0, and priority checks

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  localparam int ON = 3;
  localparam int OFF = 4;
  localparam int UNIQUE = 32;
  localparam int UNIQUE0 = 64;
  localparam int PRIORITY = 128;

  initial begin
    // UNIQUE requires exactly one true branch. The first violation is suppressed.
    $assertcontrol(OFF, UNIQUE);
    unique if (1'b0) $write("BAD_UNIQUE_BRANCH\n");
    $assertcontrol(ON, UNIQUE);
    unique if (1'b0) $write("BAD_UNIQUE_BRANCH\n");

    // UNIQUE0 permits no match, but still rejects overlapping true branches.
    $assertcontrol(OFF, UNIQUE0);
    unique0 if (1'b1) ; else if (1'b1) $write("BAD_UNIQUE0_BRANCH\n");
    $assertcontrol(ON, UNIQUE0);
    unique0 if (1'b1) ; else if (1'b1) $write("BAD_UNIQUE0_BRANCH\n");

    // PRIORITY case requires at least one matching item. The first violation is suppressed.
    $assertcontrol(OFF, PRIORITY);
    priority case (1'b0)
      1'b1: $write("BAD_PRIORITY_BRANCH\n");
    endcase
    $assertcontrol(ON, PRIORITY);
    priority case (1'b0)
      1'b1: $write("BAD_PRIORITY_BRANCH\n");
    endcase

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
