// DESCRIPTION: Verilator: SVA first_match antecedent with finite ranged consequence
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  bit clk = 0;
  int cyc = 0;

  wire start_pass = cyc == 1;
  wire endpoint_pass = cyc == 3 || cyc == 5;
  wire done_pass = cyc == 5;
  wire start_fail = cyc == 10;
  wire endpoint_fail = cyc == 12 || cyc == 14;
  wire done_fail = 1'b0;
  wire start_overlap = cyc == 22 || cyc == 23;
  wire endpoint_overlap = cyc == 25;
  wire done_overlap = cyc == 26;

  int pass_pass = 0;
  int fail_pass = 0;
  int pass_fail = 0;
  int fail_fail = 0;
  int pass_overlap = 0;
  int fail_overlap = 0;
  int selected_sum = 0;
  int origin_sum = 0;

  function void record_pass(int selected);
    selected_sum += selected;
  endfunction

  function void record_overlap(int origin);
    origin_sum += origin;
  endfunction

  property p_pass;
    int selected;
    first_match(start_pass ##[1:$] endpoint_pass, selected = cyc)
        |=> ##[0:3] (done_pass, record_pass(selected));
  endproperty
  assert property (@(posedge clk) p_pass)
    pass_pass++;
  else fail_pass++;

  property p_fail;
    first_match(start_fail ##[1:$] endpoint_fail) |=> ##[0:3] done_fail;
  endproperty
  assert property (@(posedge clk) p_fail)
    pass_fail++;
  else fail_fail++;

  property p_overlap;
    int origin = cyc;
    first_match(start_overlap ##[1:$] endpoint_overlap)
        |=> ##[0:2] (done_overlap, record_overlap(origin));
  endproperty
  assert property (@(posedge clk) p_overlap)
    pass_overlap++;
  else fail_overlap++;

  initial begin
    $assertvacuousoff;
    while (cyc != 32) @(negedge clk);
    `checkd(pass_pass, 1);
    `checkd(fail_pass, 0);
    `checkd(selected_sum, 3);
    `checkd(pass_fail, 0);
    `checkd(fail_fail, 1);
    `checkd(pass_overlap, 2);
    `checkd(fail_overlap, 0);
    `checkd(origin_sum, 45);
    $write("*-* All Finished *-*\n");
    $finish;
  end

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;
endmodule
