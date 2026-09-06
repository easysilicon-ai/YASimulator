// DESCRIPTION: Verilator: Property if/case pass and cover action outcomes
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define checkd(got, expected) \
  if ((got) !== (expected)) begin \
    $error("got=%0d expected=%0d", (got), (expected)); \
  end

module t;
  logic clk = 0;
  int cyc = 0;
  int if_pass = 0;
  int if_fail = 0;
  int if_cover = 0;
  int case_pass = 0;
  int case_fail = 0;
  int case_cover = 0;
  int not_pass = 0;
  int not_fail = 0;
  int not_cover = 0;
  logic [1:0] selector;
  logic neg_window = 0;

  initial $assertvacuousoff(0);
  always #1 clk = !clk;

  always_comb begin
    if (cyc == 9) selector = 1;
    else if (cyc == 11) selector = 2;
    else selector = 0;
  end

  // The true and false branches have different completion times. Only the selected branch may
  // execute an action, and a false outer antecedent must not execute a nonvacuous pass action.
  assert property (@(posedge clk)
                   (cyc == 2) |-> if (1'b1) 1'b1 ##1 (cyc == 3) else 1'b0)
    if_pass++;
  else if_fail++;
  assert property (@(posedge clk)
                   (cyc == 4) |-> if (1'b0) 1'b0 else (1'b1 ##2 (cyc == 6)))
    if_pass++;
  else if_fail++;
  cover property (@(posedge clk)
                  (cyc == 2) |-> if (1'b1) 1'b1 ##1 (cyc == 3) else 1'b0)
    if_cover++;
  cover property (@(posedge clk)
                  (cyc == 4) |-> if (1'b0) 1'b0 else (1'b1 ##2 (cyc == 6)))
    if_cover++;

  // Negation complements the selected branch's complete outcome. In particular, original
  // failure becomes a nonvacuous pass, while original success becomes failure.
  assert property (@(posedge clk) disable iff (cyc != 2)
                   not (if (1'b1) 1'b0 else 1'b1))
    not_pass++;
  else not_fail++;
  cover property (@(posedge clk) disable iff (cyc != 2)
                  not (if (1'b1) 1'b0 else 1'b1))
    not_cover++;
  assert property (@(posedge clk) disable iff (cyc != 3)
                   not (if (1'b1) 1'b1 else 1'b0))
    not_pass++;
  else not_fail++;

  // Preserve the failure endpoint until the selected delayed branch completes, then complement
  // it. The next attempt has a false implication antecedent: its original vacuous success must
  // become failure, not a nonvacuous pass. neg_window changes only on negedge so it cannot
  // asynchronously cancel the endpoint before Observed processing.
  assert property (@(posedge clk) disable iff (!neg_window)
                   not ((cyc == 4) |-> if (1'b1) (1'b1 ##1 1'b0) else 1'b1))
    not_pass++;
  else not_fail++;
  cover property (@(posedge clk) disable iff (!neg_window)
                  not ((cyc == 4) |-> if (1'b1) (1'b1 ##1 1'b0) else 1'b1))
    not_cover++;

  // A selected branch failure produces exactly one failure outcome.
  assert property (@(posedge clk)
                   (cyc == 12) |-> if (1'b1) 1'b1 ##1 1'b0 else 1'b1)
    if_pass++;
  else if_fail++;

  // Two different case attempts end on the same tick. Their pass/cover outcomes must remain
  // distinct rather than collapsing into one terminal bit.
  assert property (@(posedge clk) (cyc == 8 || cyc == 9 || cyc == 11) |->
                   case (selector)
                     2'b00: 1'b1 ##2 (cyc == 10);
                     2'b01: 1'b1 ##1 (cyc == 10);
                   endcase)
    case_pass++;
  else case_fail++;
  cover property (@(posedge clk) (cyc == 8 || cyc == 9 || cyc == 11) |->
                  case (selector)
                    2'b00: 1'b1 ##2 (cyc == 10);
                    2'b01: 1'b1 ##1 (cyc == 10);
                  endcase)
    case_cover++;

  // A separate case verifies that an explicit default is selected and retains its own delayed
  // outcome. The no-default attempt above at the same selector value remains vacuous/silent.
  assert property (@(posedge clk) (cyc == 11) |->
                   case (selector)
                     2'b00: 1'b0;
                     2'b01: 1'b0;
                     default: 1'b1 ##1 (cyc == 12);
                   endcase)
    case_pass++;
  else case_fail++;
  cover property (@(posedge clk) (cyc == 11) |->
                  case (selector)
                    2'b00: 1'b0;
                    2'b01: 1'b0;
                    default: 1'b1 ##1 (cyc == 12);
                  endcase)
    case_cover++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 4) neg_window = 1;
    else if (cyc == 6) neg_window = 0;
    if (cyc == 15) begin
      `checkd(if_pass, 2);
      `checkd(if_fail, 1);
      `checkd(if_cover, 2);
      `checkd(not_pass, 2);
      `checkd(not_fail, 2);
      `checkd(not_cover, 2);
      `checkd(case_pass, 3);
      `checkd(case_fail, 0);
      `checkd(case_cover, 3);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
