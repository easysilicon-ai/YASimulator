// DESCRIPTION: Verilator: IEEE 1800 SVA linear sequence-or payload tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  int cyc = 0;
  int branch_hits = 0;
  int branch_calls = 0;
  int branch_sum = 0;

  function void record_branch(input int value);
    branch_calls++;
    branch_sum += value;
  endfunction

  // A delayed left branch and a same-start right branch finish together at cycle 2. Each
  // endpoint must retain its own property-local value and independently start the consequent.
  property prop_sva094;
    int selected;
    @(posedge clk)
      ((((cyc == 1) ##1 (cyc == 2)), selected = 1) or
       ((cyc == 2), selected = 2)) |->
          ##1 ((cyc == 3), record_branch(selected));
  endproperty
  cover property (prop_sva094) branch_hits++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 7) begin
      if (branch_hits != 2 || branch_calls != 2 || branch_sum != 3) begin
        $error("linear sequence-or payload: hits=%0d calls=%0d sum=%0d",
               branch_hits, branch_calls, branch_sum);
        $stop;
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
