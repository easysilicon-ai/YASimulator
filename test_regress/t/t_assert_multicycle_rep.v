// DESCRIPTION: Verilator: finite repetition of a multi-cycle sequence
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);

  int cyc = 0;
  int antecedent_pass = 0;
  int antecedent_fail = 0;
  int consequent_pass = 0;
  int consequent_fail = 0;
  int direct_pass = 0;
  int cover_hits = 0;
  int payload_pass = 0;
  int payload_fail = 0;

  wire rep_a = cyc == 1 || cyc == 3 || cyc == 5;
  wire rep_b = cyc == 2 || cyc == 4 || cyc == 6;
  wire start = cyc == 1;

  initial $assertvacuousoff;

  // Overlapping repeated antecedent attempts started at cycles 1 and 3 complete at cycles 4
  // and 6. Failed partial matches are vacuous and must not create assertion failures or
  // nonvacuous pass actions.
  a_antecedent: assert property (@(posedge clk) (rep_a ##1 rep_b) [*2]
                                 |-> cyc == 4 || cyc == 6)
    antecedent_pass++;
  else
    antecedent_fail++;

  // A finite range in the consequent has endpoints at cycles 4 and 6.  They belong to one
  // property attempt, so the first success resolves it and its pass action executes once.
  a_consequent: assert property (@(posedge clk) start |-> (rep_a ##1 rep_b) [*2:3])
    consequent_pass++;
  else
    consequent_fail++;

  // Direct sequence properties start on every assertion clock. Starts at cycles 1 and 3
  // complete the exact two repetitions at cycles 4 and 6 respectively.
  a_direct: assert property (@(posedge clk) (rep_a ##1 rep_b) [*2])
    direct_pass++;

  // A cover sequence consumes every endpoint rather than resolving at the first one: start 1
  // contributes endpoints 4 and 6, and start 3 contributes endpoint 6.
  c_all_endpoints: cover sequence (@(posedge clk) (rep_a ##1 rep_b) [*2:3])
    cover_hits++;

  // Each overlapping implication attempt owns its property locals. At cycle 3 the attempt
  // started at cycle 1 updates its second repetition while the cycle-3 attempt initializes and
  // updates its first repetition; module-shared payload would corrupt at least one continuation.
  property p_payload;
    int origin;
    int saved;
    (cyc == 1 || cyc == 3, origin = cyc, saved = cyc) |->
        ((rep_a, saved = saved + 10) ##1
         (rep_b && (saved == origin + 10 || saved == origin + 20))) [*2];
  endproperty

  a_payload: assert property (@(posedge clk) p_payload)
    payload_pass++;
  else
    payload_fail++;

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 10) begin
      `checkd(antecedent_pass, 2);
      `checkd(antecedent_fail, 0);
      `checkd(consequent_pass, 1);
      `checkd(consequent_fail, 0);
      `checkd(direct_pass, 2);
      `checkd(cover_hits, 3);
      `checkd(payload_pass, 2);
      `checkd(payload_fail, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

endmodule
