// DESCRIPTION: Verilator: IEEE 1800 SVA sequence-operator matrix B tests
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

module t (
    input clk
);
  int cyc = 0;
  int hit81 = 0;
  int hit83 = 0;
  int hit85 = 0;
  int fail86 = 0;
  int hit87 = 0;
  int hit88 = 0;
  int fail89 = 0;
  int hit90 = 0;

  sequence seq_sva090_a(int n);
    cyc == n ##1 cyc == n + 1;
  endsequence

  sequence seq_sva090_b(int n);
    seq_sva090_a(n) ##1 cyc == n + 2;
  endsequence

  sequence seq_sva090_c(int n);
    seq_sva090_b(n) ##1 cyc == n + 3;
  endsequence

  // SVA-081: Only the second sequence-or branch matches.
  a_sva081: assert property (@(posedge clk)
                            (cyc == 1) |-> ((1'b0 ##1 1'b0) or
                                           ((cyc == 1) ##1 (cyc == 2))))
  else $error("SVA-081 right branch did not match");

  // SVA-083: first_match selects the earliest endpoint from ##[1:3].
  c_sva083: cover sequence (@(posedge clk)
                            first_match((cyc == 1) ##[1:3] 1'b1))
    hit83++;

  // SVA-085: The guard remains true throughout the finite sequence.
  c_sva085: cover sequence (@(posedge clk)
                            1'b1 throughout ((cyc == 1) ##2 (cyc == 3)))
    hit85++;

  // SVA-086: The guard drops at the internal sample and fails once.
  a_sva086: assert property (@(posedge clk)
                            (cyc == 1) |->
                            ((cyc != 2) throughout (1'b1 ##2 1'b1)))
  else fail86++;

  // SVA-087: A short sequence is wholly contained in a longer sequence.
  c_sva087: cover property (@(posedge clk)
                            (cyc == 1) |->
                            (((cyc == 2) ##1 (cyc == 3)) within
                             ((cyc == 1) ##3 (cyc == 4))))
    hit87++;

  // SVA-088: Inner sequence begins and ends on the outer boundaries.
  c_sva088: cover property (@(posedge clk)
                            (cyc == 1) |->
                            (((cyc == 1) ##3 (cyc == 4)) within
                             ((cyc == 1) ##3 (cyc == 4))))
    hit88++;

  // SVA-089: The inner sequence escapes the enclosing endpoint.
  a_sva089: assert property (@(posedge clk)
                            (cyc == 1) |->
                            (((cyc == 2) ##3 (cyc == 5)) within
                             ((cyc == 1) ##3 (cyc == 4))))
  else fail89++;

  // SVA-090: Three named subsequences forward one parameter.
  c_sva090: cover sequence (@(posedge clk) seq_sva090_c(1)) hit90++;

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 2) hit81++;
  end

  always @(negedge clk) begin
    if (cyc == 9) begin
      `checkd(hit81, 1);
      `checkd(hit83, 1);
      `checkd(hit85, 1);
      `checkd(fail86, 1);
      `checkd(hit87, 1);
      `checkd(hit88, 1);
      `checkd(fail89, 1);
      `checkd(hit90, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
