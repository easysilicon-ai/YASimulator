// DESCRIPTION: Verilator: strong and weak sequence end-of-simulation behavior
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
  logic clk = 0;
  int cyc = 0;
  int strong_pass = 0;
  int weak_pass = 0;
  event once_e;
  event three_e;
  event nested_e;

  always #5 clk = !clk;

  // A single unfinished strong sequence has exactly one EOS failure.  The weak
  // form has no EOS failure.
  assert property (@(once_e) strong (1'b1 ##2 1'b1))
  else $display("STRONG_ONCE_EOS");
  assert property (@(once_e) weak (1'b1 ##2 1'b1))
  else $display("WEAK_ONCE_BAD");

  // Three starts produce one completed attempt and two unfinished attempts.
  // This checks both normal completion and EOS attempt multiplicity.
  assert property (@(three_e) strong (1'b1 ##2 1'b1))
    strong_pass++;
  else $display("STRONG_THREE_EOS");
  assert property (@(three_e) weak (1'b1 ##2 1'b1))
    weak_pass++;
  else $display("WEAK_THREE_BAD");
  // A prefix rejection is final immediately and must not remain in the EOS
  // pending count.  The cycle value distinguishes the immediate and EOS fires.
  assert property (@(three_e) strong ((cyc != 2) ##2 1'b1))
  else $display("STRONG_MIXED_FAIL cyc=%0d", cyc);

  // The recursive finite endpoint producer has two suspended starts at EOS.
  // Each suspended attempt executes the user action independently.
  assert property (@(nested_e)
      strong ((((1'b1 ##[3:4] 1'b1) and
                (1'b1 ##[3:4] 1'b1)) intersect
               (1'b1 ##[3:4] 1'b1))))
  else $display("STRONG_NESTED_EOS");

  always @(posedge clk) begin
    cyc++;
    if (cyc == 1) ->once_e;
    if (cyc <= 3) ->three_e;
    if (cyc <= 2) ->nested_e;
    if (cyc == 4) begin
      `checkd(strong_pass, 1);
      `checkd(weak_pass, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
