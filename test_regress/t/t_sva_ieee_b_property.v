// DESCRIPTION: Verilator: IEEE 1800 SVA property-operator matrix B tests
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
  int fail100 = 0;
  int hit101 = 0;
  int fail102 = 0;
  int fail103 = 0;
  int fail104 = 0;
  int fail105 = 0;
  int hit106 = 0;
  int hit107 = 0;
  int hit108 = 0;
  int nonvacuous109 = 0;
  int pass110 = 0;
  int fail110 = 0;
  int fail111 = 0;
  int fail112 = 0;
  int hit113 = 0;
  int hit114 = 0;

  initial $assertvacuousoff;

  property prop_sva100(bit trigger, bit result);
    trigger |-> result;
  endproperty

  property prop_sva101_inner;
    (cyc == 2) |-> ##1 (cyc == 3);
  endproperty

  property prop_sva101_mid(property nested);
    nested;
  endproperty

  property prop_sva101_outer(property nested);
    prop_sva101_mid(nested);
  endproperty

  // SVA-100: Two property instances have independent actual arguments.
  a_sva100_pass: assert property (@(posedge clk) prop_sva100(cyc == 1, 1'b1))
  else $error("SVA-100 passing instance failed");
  a_sva100_fail: assert property (@(posedge clk) prop_sva100(cyc == 1, 1'b0))
  else fail100++;

  // SVA-101: A property actual is forwarded through two declaration levels.
  a_sva101: assert property (@(posedge clk) prop_sva101_outer(prop_sva101_inner))
  else $error("SVA-101 nested property formal failed");

  // SVA-102: One finite sequence completes and one exhausts.
  a_sva102_pass: assert property (@(posedge clk)
                                 (cyc == 2) |-> ##2 (cyc == 4))
  else $error("SVA-102 finite sequence pass failed");
  a_sva102_fail: assert property (@(posedge clk)
                                 (cyc == 2) |-> ##2 1'b0)
  else fail102++;

  // SVA-103: Negation flips true/false outcomes; false triggers remain vacuous.
  a_sva103_pass: assert property (@(posedge clk) (cyc == 3) |-> not 1'b0)
  else $error("SVA-103 false negation failed");
  a_sva103_fail: assert property (@(posedge clk) (cyc == 3) |-> not 1'b1)
  else fail103++;

  // SVA-104: Left-only, right-only, and both disjunctions pass; neither fails.
  a_sva104_l: assert property (@(posedge clk) (cyc == 4) |-> (1'b1 or 1'b0))
  else $error("SVA-104 left-only failed");
  a_sva104_r: assert property (@(posedge clk) (cyc == 4) |-> (1'b0 or 1'b1))
  else $error("SVA-104 right-only failed");
  a_sva104_b: assert property (@(posedge clk) (cyc == 4) |-> (1'b1 or 1'b1))
  else $error("SVA-104 both failed");
  a_sva104_n: assert property (@(posedge clk) (cyc == 4) |-> (1'b0 or 1'b0))
  else fail104++;

  // SVA-105: Both conjunction operands pass, then each fails independently.
  a_sva105_b: assert property (@(posedge clk) (cyc == 5) |-> (1'b1 and 1'b1))
  else $error("SVA-105 both-pass failed");
  a_sva105_l: assert property (@(posedge clk) (cyc == 5) |-> (1'b0 and 1'b1))
  else fail105++;
  a_sva105_r: assert property (@(posedge clk) (cyc == 5) |-> (1'b1 and 1'b0))
  else fail105++;

  // SVA-106: Both property-if branches are selected by separate attempts.
  a_sva106_a: assert property (@(posedge clk)
                              (cyc == 6) |-> if (1'b1) 1'b1 else 1'b0)
  else $error("SVA-106 true branch failed");
  a_sva106_b: assert property (@(posedge clk)
                              (cyc == 7) |-> if (1'b0) 1'b0 else 1'b1)
  else $error("SVA-106 false branch failed");
  always @(posedge clk) if (cyc == 6 || cyc == 7) hit106++;

  // SVA-107: Overlapped implication checks the antecedent endpoint.
  a_sva107: assert property (@(posedge clk) (cyc == 8) |-> (cyc == 8))
  else $error("SVA-107 overlapped implication failed");
  c_sva107: cover property (@(posedge clk) (cyc == 8) |-> (cyc == 8)) hit107++;

  // SVA-108: Nonoverlapped implication starts on the next tick.
  a_sva108: assert property (@(posedge clk) (cyc == 8) |=> (cyc == 9))
  else $error("SVA-108 nonoverlapped implication failed");
  c_sva108: cover property (@(posedge clk) (cyc == 8) |=> (cyc == 9)) hit108++;

  // SVA-109: A false antecedent is vacuous and never reaches this cover.
  c_sva109: cover property (@(posedge clk) (cyc == 100) |-> 1'b1)
    nonvacuous109++;

  // SVA-110: A two-endpoint antecedent creates two consequent outcomes.
  a_sva110: assert property (@(posedge clk)
                            ((cyc == 10) ##[1:2] 1'b1) |-> (cyc == 11))
    pass110++;
  else fail110++;

  // SVA-111: Property implies follows Boolean implication truth values.
  a_sva111_pass: assert property (@(posedge clk)
                                 (cyc == 12) |-> (1'b0 implies 1'b0))
  else $error("SVA-111 vacuous implication failed");
  a_sva111_fail: assert property (@(posedge clk)
                                 (cyc == 12) |-> (1'b1 implies 1'b0))
  else fail111++;

  // SVA-112: Property iff passes for equal and fails for unequal outcomes.
  a_sva112_pass: assert property (@(posedge clk)
                                 (cyc == 13) |-> (1'b1 iff 1'b1))
  else $error("SVA-112 equality failed");
  a_sva112_fail: assert property (@(posedge clk)
                                 (cyc == 13) |-> (1'b1 iff 1'b0))
  else fail112++;

  // SVA-113: #-# starts the right property at the left endpoint.
  a_sva113: assert property (@(posedge clk)
                            (cyc == 14) |-> ((cyc == 14) #-# (cyc == 14)))
  else $error("SVA-113 followed-by failed");
  c_sva113: cover property (@(posedge clk)
                           (cyc == 14) |-> ((cyc == 14) #-# (cyc == 14))) hit113++;

  // SVA-114: #=# starts the right property on the following tick.
  a_sva114: assert property (@(posedge clk)
                            (cyc == 14) |-> ((cyc == 14) #=# (cyc == 15)))
  else $error("SVA-114 nonoverlapped followed-by failed");
  c_sva114: cover property (@(posedge clk)
                           (cyc == 14) |-> ((cyc == 14) #=# (cyc == 15))) hit114++;

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 3) hit101++;
  end

  always @(negedge clk) begin
    if (cyc == 20) begin
      `checkd(fail100, 1);
      `checkd(hit101, 1);
      `checkd(fail102, 1);
      `checkd(fail103, 1);
      `checkd(fail104, 1);
      `checkd(fail105, 2);
      `checkd(hit106, 2);
      `checkd(hit107, 1);
      `checkd(hit108, 1);
      `checkd(nonvacuous109, 0);
      `checkd(pass110, 1);
      `checkd(fail110, 1);
      `checkd(fail111, 1);
      `checkd(fail112, 1);
      `checkd(hit113, 1);
      `checkd(hit114, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
