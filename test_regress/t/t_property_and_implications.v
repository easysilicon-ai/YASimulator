// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Exact outcomes for a property conjunction whose operands are implications.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);

  bit a = 0, b = 0, c = 0, d = 0;
  bit p0 = 0, p1 = 0, p2 = 0, q0 = 0, q1 = 0, q2 = 0;
  int pass_hits = 0, fail_hits = 0;
  int pass3_hits = 0, fail3_hits = 0;

  assert property (@(posedge clk) (a |-> 1'b1 ##1 b) and(c |-> 1'b1 ##2 d))
    pass_hits++;
  else fail_hits++;

  assert property (@(posedge clk)
                   (p0 |-> 1'b1 ##1 q0) and
                   ((p1 |-> 1'b1 ##2 q1) and (p2 |-> 1'b1 ##3 q2)))
    pass3_hits++;
  else fail3_hits++;

  initial begin
    $assertpasson;
    $assertvacuousoff;

    repeat (2) @(negedge clk);

    // Both operands succeed.  The conjunction cannot pass until the later
    // endpoint of the right operand.
    a = 1;
    c = 1;
    @(negedge clk);
    a = 0;
    c = 0;
    b = 1;
    `checkd(pass_hits, 0);
    `checkd(fail_hits, 0);
    @(negedge clk);
    b = 0;
    d = 1;
    `checkd(pass_hits, 0);
    `checkd(fail_hits, 0);
    @(negedge clk);
    d = 0;
    `checkd(pass_hits, 1);
    `checkd(fail_hits, 0);

    repeat (2) @(negedge clk);

    // A failure in the left operand determines the conjunction immediately;
    // the still-pending right operand must not cause a duplicate outcome.
    a = 1;
    c = 1;
    @(negedge clk);
    a = 0;
    c = 0;
    @(negedge clk);
    `checkd(pass_hits, 1);
    `checkd(fail_hits, 1);
    d = 1;
    @(negedge clk);
    d = 0;
    `checkd(pass_hits, 1);
    `checkd(fail_hits, 1);

    repeat (2) @(negedge clk);

    // The left operand succeeds, but the later right endpoint fails.
    a = 1;
    c = 1;
    @(negedge clk);
    a = 0;
    c = 0;
    b = 1;
    @(negedge clk);
    b = 0;
    `checkd(pass_hits, 1);
    `checkd(fail_hits, 1);
    @(negedge clk);
    `checkd(pass_hits, 1);
    `checkd(fail_hits, 2);

    repeat (2) @(negedge clk);
    `checkd(pass_hits, 1);
    `checkd(fail_hits, 2);

    // Consecutive starts remain independent.  On the same endpoint tick the older attempt
    // passes while the newer attempt fails its left operand.
    a = 1;
    c = 1;
    @(negedge clk);
    b = 1;
    a = 1;
    c = 1;
    @(negedge clk);
    b = 0;
    a = 0;
    c = 0;
    d = 1;
    @(negedge clk);
    d = 0;
    `checkd(pass_hits, 2);
    `checkd(fail_hits, 3);

    // A nested three-operand conjunction uses one attempt record for every
    // direct implication, not a module-shared done bit for each AST node.
    p0 = 1;
    p1 = 1;
    p2 = 1;
    @(negedge clk);
    p0 = 0;
    p1 = 0;
    p2 = 0;
    q0 = 1;
    @(negedge clk);
    q0 = 0;
    q1 = 1;
    `checkd(pass3_hits, 0);
    `checkd(fail3_hits, 0);
    @(negedge clk);
    q1 = 0;
    q2 = 1;
    `checkd(pass3_hits, 0);
    `checkd(fail3_hits, 0);
    @(negedge clk);
    q2 = 0;
    `checkd(pass3_hits, 1);
    `checkd(fail3_hits, 0);

    repeat (2) @(negedge clk);

    // The middle branch fails at its own endpoint.  The still-pending third
    // branch must not create a later duplicate outcome.
    p0 = 1;
    p1 = 1;
    p2 = 1;
    @(negedge clk);
    p0 = 0;
    p1 = 0;
    p2 = 0;
    q0 = 1;
    @(negedge clk);
    q0 = 0;
    @(negedge clk);
    `checkd(pass3_hits, 1);
    `checkd(fail3_hits, 1);
    q2 = 1;
    @(negedge clk);
    q2 = 0;
    `checkd(pass3_hits, 1);
    `checkd(fail3_hits, 1);

    repeat (2) @(negedge clk);
    `checkd(pass_hits, 2);
    `checkd(fail_hits, 3);
    `checkd(pass3_hits, 1);
    `checkd(fail3_hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
