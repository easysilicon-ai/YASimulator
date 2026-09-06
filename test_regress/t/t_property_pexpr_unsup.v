// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  bit  a;
  bit  b;
  bit  c;
  int cyc = 0;

  always @(posedge clk) begin
    cyc <= cyc + 1;
  end

`ifdef PARSING_TIME
  // NOTE this grammar hasn't been checked with other simulators,
  // is here just to avoid uncovered code lines in the grammar.
  property p_until;
    a until b;
  endproperty

  property p_suntil;
    a s_until b;
  endproperty

  property p_untilwith;
    a until_with b;
  endproperty

  property p_suntilwith;
    a s_until_with b;
  endproperty

  property p_poundminuspound1;
    a #-# b;
  endproperty

  property p_poundeqpound;
    a #=# b;
  endproperty

  property p_accepton;
    accept_on (a) b;
  endproperty

  property p_syncaccepton;
    sync_accept_on (a) b;
  endproperty

  property p_rejecton;
    reject_on (a) b;
  endproperty

  property p_syncrejecton;
    sync_reject_on (a) b;
  endproperty

`endif

  // Keep this nested declaration form in the parser-coverage test. Runtime truth and EOS
  // behavior for the same recursive outcome tree are covered by t_property_binary_liveness.v.
  assert property (@(posedge clk)
                   (s_eventually a) iff
                   ((s_eventually b) iff (s_eventually c)));

  always @(posedge clk) begin
    if (cyc == 10) begin
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
