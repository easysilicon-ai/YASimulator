// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// nexttime/s_nexttime runtime alignment, nesting, actions, and disable iff.

// verilog_format: off
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); $stop; end while (0)
// verilog_format: on

module t (
    input clk
);

  localparam int TICKS = 2;

  int cyc = 0;
  bit data = 0;
  bit disable_now = 0;

  int next0_pass = 0;
  int next0_fail = 0;
  int ref0_pass = 0;
  int ref0_fail = 0;
  int next1_pass = 0;
  int next1_fail = 0;
  int ref1_pass = 0;
  int ref1_fail = 0;
  int next2_pass = 0;
  int next2_fail = 0;
  int ref2_pass = 0;
  int ref2_fail = 0;
  int nested_pass = 0;
  int nested_fail = 0;
  int ref3_pass = 0;
  int ref3_fail = 0;
  int strong_pass = 0;
  int strong_fail = 0;
  int weak_pass = 0;
  int weak_fail = 0;
  int disabled_fail = 0;

  always @(negedge clk) begin
    data = ((cyc % 3) != 1);
    disable_now = (cyc == 6);
  end

  assert property (@(posedge clk) nexttime [0] data)
    next0_pass++;
  else next0_fail++;
  assert property (@(posedge clk) (1'b1 ##0 data))
    ref0_pass++;
  else ref0_fail++;

  assert property (@(posedge clk) nexttime data)
    next1_pass++;
  else next1_fail++;
  assert property (@(posedge clk) (1'b1 ##1 data))
    ref1_pass++;
  else ref1_fail++;

  assert property (@(posedge clk) nexttime [TICKS] data)
    next2_pass++;
  else next2_fail++;
  assert property (@(posedge clk) (1'b1 ##TICKS data))
    ref2_pass++;
  else ref2_fail++;

  assert property (@(posedge clk) nexttime [2] nexttime data)
    nested_pass++;
  else nested_fail++;
  assert property (@(posedge clk) (1'b1 ##3 data))
    ref3_pass++;
  else ref3_fail++;

  // When the required tick exists, strong and weak forms have identical results.
  assert property (@(posedge clk) s_nexttime [0] 1'b1);
  assert property (@(posedge clk) (cyc < 8) |-> s_nexttime [2] data)
    strong_pass++;
  else strong_fail++;
  assert property (@(posedge clk) (cyc < 8) |-> nexttime [2] data)
    weak_pass++;
  else weak_fail++;

  // The pending obligation is killed before its required tick.
  assert property (@(posedge clk) disable iff (disable_now) (cyc == 5) |->
                   s_nexttime [2] 1'b0)
  else disabled_fail++;

  // Exercise a property operand rather than only a boolean leaf.
  assert property (@(posedge clk) (cyc < 8) |-> nexttime [2] always [0:1] 1'b1);

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 14) begin
      `checkd(next0_pass, ref0_pass);
      `checkd(next0_fail, ref0_fail);
      `checkd(next1_pass, ref1_pass);
      `checkd(next1_fail, ref1_fail);
      `checkd(next2_pass, ref2_pass);
      `checkd(next2_fail, ref2_fail);
      `checkd(nested_pass, ref3_pass);
      `checkd(nested_fail, ref3_fail);
      `checkd(strong_pass, weak_pass);
      `checkd(strong_fail, weak_fail);
      `checkd(disabled_fail, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

endmodule
