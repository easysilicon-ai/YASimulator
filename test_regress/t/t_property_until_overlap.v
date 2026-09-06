// DESCRIPTION: Verilator: overlapping strong-until attempt multiplicity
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
  bit trig_done = 0;
  bit trig_eos = 0;
  bit p = 1;
  bit q_done = 0;
  bit q_eos = 0;
  int pass_done = 0;
  int fail_done = 0;

  always #1 clk = !clk;

  initial $assertvacuousoff;

  // Two adjacent starts remain distinct even though both reach q_done on the
  // same sampled tick.
  assert property (@(posedge clk) trig_done |-> p s_until q_done)
    pass_done++;
  else
    fail_done++;

  // Two unfinished starts must each deliver the user failure action at EOS.
  assert property (@(posedge clk) trig_eos |-> p s_until q_eos)
  else $display("EOS_MULTI");

  always @(posedge clk) begin
    cyc <= cyc + 1;
    trig_done <= 0;
    trig_eos <= 0;
    case (cyc)
      0, 1: trig_done <= 1;
      2: q_done <= 1;
      3: begin
        q_done <= 0;
        trig_eos <= 1;
      end
      4: trig_eos <= 1;
      7: begin
        `checkd(pass_done, 2);
        `checkd(fail_done, 0);
        $write("*-* All Finished *-*\n");
        $finish;
      end
      default: ;
    endcase
  end
endmodule
