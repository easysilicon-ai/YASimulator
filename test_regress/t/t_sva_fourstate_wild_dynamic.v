// DESCRIPTION: Verilator: Dynamic four-state wildcard equality in SVA
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  int phase = 0;
  logic [3:0] lhs;
  logic [3:0] rhs;
  logic [64:0] wide_lhs;
  logic [64:0] wide_rhs;
  int rhs_calls = 0;
  int eq_hits = 0;
  int neq_hits = 0;
  int eq_unknown_hits = 0;
  int neq_unknown_hits = 0;

  function automatic logic [3:0] dynamic_rhs();
    rhs_calls++;
    return rhs;
  endfunction

  c_eq: cover property (@(posedge clk) lhs ==? rhs) eq_hits++;
  c_neq: cover property (@(posedge clk) lhs !=? rhs) neq_hits++;
  c_eq_unknown: cover property (@(posedge clk) $isunknown(lhs ==? rhs))
    eq_unknown_hits++;
  c_neq_unknown: cover property (@(posedge clk) $isunknown(lhs !=? rhs))
    neq_unknown_hits++;

  always #1 clk = ~clk;

  initial begin
    // Both X and Z bits in a runtime RHS are don't-care bits.
    lhs = 4'b1010;
    rhs = 4'bx0z0;
    if ((lhs ==? rhs) !== 1'b1) $stop;
    if ((lhs !=? rhs) !== 1'b0) $stop;

    // An unknown LHS bit in a cared position makes the result unknown.
    lhs = 4'b1x10;
    rhs = 4'bz010;
    if ((lhs ==? rhs) !== 1'bx) $stop;
    if ((lhs !=? rhs) !== 1'bx) $stop;

    // A known mismatch dominates an unknown in another cared position.
    lhs = 4'b1x11;
    if ((lhs ==? rhs) !== 1'b0) $stop;
    if ((lhs !=? rhs) !== 1'b1) $stop;

    // Lowering value and unknown masks must not evaluate a dynamic RHS twice.
    lhs = 4'b1010;
    rhs = 4'bx0z0;
    rhs_calls = 0;
    if ((lhs ==? dynamic_rhs()) !== 1'b1) $stop;
    if (rhs_calls != 1) $stop;

    // Exercise the same rules across the scalar/wide representation boundary.
    wide_lhs = '0;
    wide_rhs = '0;
    wide_rhs[64] = 1'bx;
    wide_rhs[32] = 1'bz;
    if ((wide_lhs ==? wide_rhs) !== 1'b1) $stop;
    if ((wide_lhs !=? wide_rhs) !== 1'b0) $stop;
    wide_lhs[7] = 1'bx;
    if ((wide_lhs ==? wide_rhs) !== 1'bx) $stop;
    if ((wide_lhs !=? wide_rhs) !== 1'bx) $stop;
    wide_lhs[0] = 1'b1;
    if ((wide_lhs ==? wide_rhs) !== 1'b0) $stop;
    if ((wide_lhs !=? wide_rhs) !== 1'b1) $stop;

    // Drive three assertion samples: match, unknown, and known mismatch.
    phase = 1;
    lhs = 4'b1010;
    rhs = 4'bx0z0;
    @(negedge clk);
    phase = 2;
    lhs = 4'b1x10;
    rhs = 4'bz010;
    @(negedge clk);
    phase = 3;
    lhs = 4'b1x11;
    @(negedge clk);

    if (phase != 3) $stop;
    if (eq_hits != 1) $stop;
    if (neq_hits != 1) $stop;
    if (eq_unknown_hits != 1) $stop;
    if (neq_unknown_hits != 1) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
