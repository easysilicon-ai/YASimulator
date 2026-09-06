// DESCRIPTION: Verilator: Unbounded first_match sequence-or endpoint arbitration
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
  bit disabled = 0;
  int cyc = 0;
  int candidate_calls = 0;
  int endpoint_calls = 0;
  int endpoint_sum = 0;
  int fixed_calls = 0;
  int fixed_sum = 0;
  int outer_calls = 0;
  int outer_sum = 0;
  int win_hits = 0;
  int fixed_hits = 0;
  int tie_hits = 0;
  int disable_hits = 0;
  int overlap_hits = 0;
  int consequent_calls = 0;
  int consequent_sum = 0;
  int consequent_hits = 0;

  function bit ranged_endpoint(int target, int payload);
    candidate_calls++;
    if (cyc == target) begin
      endpoint_calls++;
      endpoint_sum += payload;
      return 1'b1;
    end
    return 1'b0;
  endfunction

  function bit fixed_endpoint(int target, int payload);
    if (cyc == target) begin
      fixed_calls++;
      fixed_sum += payload;
      return 1'b1;
    end
    return 1'b0;
  endfunction

  function void record_outer(int payload);
    outer_calls++;
    outer_sum += payload;
  endfunction

  function bit record_consequent(int payload);
    consequent_calls++;
    consequent_sum += payload;
    return 1'b1;
  endfunction

  // The unbounded branch wins first.  Its payload flows to the outer first_match item and the
  // later fixed branch is cancelled before its endpoint side effect.
  property p_unbounded_wins;
    int payload;
    first_match((((cyc == 1, payload = 11) ##[1:$] ranged_endpoint(4, payload)) or
                 ((cyc == 1, payload = 22) ##5 fixed_endpoint(6, payload))),
                record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_unbounded_wins) win_hits++;

  // A fixed branch may instead win while the unbounded search remains pending.
  property p_fixed_wins;
    int payload;
    first_match((((cyc == 7, payload = 33) ##[1:$] ranged_endpoint(12, payload)) or
                 ((cyc == 7, payload = 44) ##2 fixed_endpoint(9, payload))),
                record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_fixed_wins) fixed_hits++;

  // Every branch tied at the earliest endpoint remains a distinct match with private payload.
  property p_tied;
    int payload;
    first_match((((cyc == 13, payload = 55) ##[1:$] ranged_endpoint(15, payload)) or
                 ((cyc == 13, payload = 66) ##2 fixed_endpoint(15, payload))),
                record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_tied) tie_hits++;

  // An asynchronous disable pulse cancels a pending unbounded search.  A later attempt at the
  // same property still starts normally and must not share the cancelled payload.
  property p_disabled;
    int payload;
    disable iff (disabled)
      first_match((((cyc inside {18, 23}, payload = cyc) ##[1:$]
                    ranged_endpoint(payload == 18 ? 22 : 25, payload)) or
                   (1'b0 ##1 1'b1)), record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_disabled) disable_hits++;

  // Two overlapping attempts that end together retain independent automatic values.
  property p_overlap;
    int payload;
    first_match((((cyc inside {28, 29}, payload = cyc) ##[1:$]
                  ranged_endpoint(31, payload)) or
                 (1'b0 ##1 1'b1)), record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_overlap) overlap_hits++;

  // Tied unbounded/fixed endpoints used as an implication antecedent start two independent
  // delayed continuations, each retaining the payload of its originating branch.
  property p_tied_antecedent;
    int payload;
    first_match((((cyc == 33, payload = 77) ##[1:$] ranged_endpoint(35, payload)) or
                 ((cyc == 33, payload = 88) ##2 fixed_endpoint(35, payload))),
                record_outer(payload))
      |=> record_consequent(payload);
  endproperty
  cover property (@(posedge clk) p_tied_antecedent) consequent_hits++;

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 20) disabled = 1;
    if (cyc == 21) disabled = 0;
    if (cyc == 42) begin
      `checkd(win_hits, 1);
      `checkd(fixed_hits, 1);
      `checkd(tie_hits, 2);
      `checkd(disable_hits, 1);
      `checkd(overlap_hits, 2);
      `checkd(consequent_hits, 2);
      `checkd(candidate_calls, 17);
      `checkd(endpoint_calls, 6);
      `checkd(endpoint_sum, 223);
      `checkd(fixed_calls, 3);
      `checkd(fixed_sum, 198);
      `checkd(outer_calls, 9);
      `checkd(outer_sum, 421);
      `checkd(consequent_calls, 2);
      `checkd(consequent_sum, 165);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
