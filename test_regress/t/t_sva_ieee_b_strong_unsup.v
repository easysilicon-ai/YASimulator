// DESCRIPTION: Verilator: IEEE 1800 SVA-126 strong sequence behavior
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
  int hit126 = 0;

  initial forever #1 clk = ~clk;

  // SVA-126: The cover proves the antecedent tick was reached; the strong
  // sequence started there cannot finish before EOS and must fail exactly once.
  a_sva126_eos: assert property (@(posedge clk)
                                strong((cyc != 4) or
                                       ((cyc == 4) ##5 1'b1)))
  else $display("SVA126_STRONG_EOS_FAIL");

  // Two starts remain pending at EOS. Each process-backed attempt must execute its own action;
  // a set-valued OR or one assertion-wide pending bit would emit only once.
  a_sva126_overlap: assert property (@(posedge clk)
                                    strong((cyc < 4) or
                                           ((cyc >= 4) ##5 1'b1)))
  else $display("SVA126_OVERLAP_EOS_FAIL");

  // Killing the only pending attempt must unregister it from EOS accounting. $assertkill also
  // leaves this named assertion disabled, preventing a replacement attempt on the next clock.
  a_sva126_killed: assert property (@(posedge clk)
                                   strong((cyc != 4) or
                                          ((cyc == 4) ##5 1'b1)))
  else $display("SVA126_KILLED_BAD");
  c_sva126_start: cover property (@(posedge clk) cyc == 4) hit126++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 5) $assertkill(0, a_sva126_killed);
  end

  always @(negedge clk) begin
    if (cyc == 6) begin
      `checkd(hit126, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
