// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t (
  input clk,
  input clk2,
  input a
);
  sequence s_local(local input bit captured);
    @(posedge clk) captured;
  endsequence

  sequence s_source;
    @(posedge clk) a;
  endsequence

`ifdef TEST_METHOD_ARGS
  initial begin
    if (s_source().triggered(1'b1)) $display("BAD");
    if (s_source().matched(1'b1)) $display("BAD");
  end
`elsif TEST_MATCHED_UNCLOCKED
  initial begin
    if (s_source.matched) $display("BAD");
  end
`else
  initial begin
    if (s_local(a).triggered) $display("BAD");
  end

  a_matched_sampled: assert property (@(posedge clk2) $sampled(s_source.matched));
  a_matched_past: assert property (@(posedge clk2) $past(s_source.matched));
`endif
endmodule
