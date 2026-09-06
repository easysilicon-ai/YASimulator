// DESCRIPTION: Verilator: Unbounded first_match with multi-cycle payload suffixes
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
  int suffix_start_calls = 0;
  int suffix_start_sum = 0;
  int suffix_end_calls = 0;
  int suffix_end_sum = 0;
  int outer_calls = 0;
  int outer_origin_sum = 0;
  int outer_selected_sum = 0;
  int consequence_calls = 0;
  int consequence_sum = 0;
  int fallback_hits = 0;
  int overlap_hits = 0;
  int recover_hits = 0;
  int antecedent_hits = 0;
  int consequent_hits = 0;
  int assertion_passes = 0;
  int assertion_failures = 0;

  function void record_suffix_start(int origin, int selected);
    suffix_start_calls++;
    suffix_start_sum += 100 * origin + selected;
`ifdef TEST_VERBOSE
    $display("START cyc=%0d origin=%0d selected=%0d", cyc, origin, selected);
`endif
  endfunction

  function void record_suffix_end(int origin, int selected);
    suffix_end_calls++;
    suffix_end_sum += 100 * origin + selected;
`ifdef TEST_VERBOSE
    $display("END cyc=%0d origin=%0d selected=%0d", cyc, origin, selected);
`endif
  endfunction

  function void record_outer(int origin, int selected, int tag);
    outer_calls++;
    outer_origin_sum += origin;
    outer_selected_sum += selected;
`ifdef TEST_VERBOSE
    $display("OUTER cyc=%0d origin=%0d selected=%0d tag=%0d", cyc, origin, selected, tag);
`endif
    case (tag)
      1: $display("UNBOUNDED_SUFFIX_FALLBACK");
      2: $display("UNBOUNDED_SUFFIX_OVERLAP");
      3: $display("UNBOUNDED_SUFFIX_RECOVER");
      4: $display("UNBOUNDED_SUFFIX_ANTECEDENT");
      5: $display("UNBOUNDED_SUFFIX_CONSEQUENT");
      6: $display("UNBOUNDED_SUFFIX_ASSERT");
      default: $display("UNBOUNDED_SUFFIX_BAD");
    endcase
  endfunction

  function bit record_consequence(int origin, int selected);
    consequence_calls++;
    consequence_sum += origin + selected;
    return 1'b1;
  endfunction

  // The first suffix candidate starts and then fails. The next candidate succeeds, so its
  // payload must be selected and the later open-ended candidates must be cancelled.
  property p_fallback;
    int origin = cyc;
    int selected;
    first_match((cyc == 1) ##[1:$]
                    ((cyc inside {2, 3}, selected = cyc,
                      record_suffix_start(origin, selected))
                     ##1 (cyc == 4 && selected == 3,
                          record_suffix_end(origin, selected))),
                record_outer(origin, selected, 1));
  endproperty
  cover property (@(posedge clk) p_fallback) fallback_hits++;

  // Adjacent root attempts take different range offsets but start their suffixes together.
  // Both earliest endpoints occur on cycle 11 and retain their independent origin values.
  property p_overlap;
    int origin = cyc;
    int selected;
    first_match((cyc inside {8, 9}) ##[1:$]
                    ((cyc == 10, selected = 10 * origin,
                      record_suffix_start(origin, selected))
                     ##1 (cyc == 11, record_suffix_end(origin, selected))),
                record_outer(origin, selected, 2));
  endproperty
  cover property (@(posedge clk) p_overlap) overlap_hits++;

  // The cycle-15 attempt reaches the suffix but is cancelled before its endpoint. A later
  // attempt proves that cancellation did not leave shared winner or payload state behind.
  property p_disable_recover;
    int origin = cyc;
    int selected;
    disable iff (disabled)
      first_match((cyc inside {15, 20}) ##[1:$]
                      ((cyc == origin + 1, selected = origin + 40,
                        record_suffix_start(origin, selected))
                       ##1 (cyc == origin + 2,
                            record_suffix_end(origin, selected))),
                  record_outer(origin, selected, 3));
  endproperty
  cover property (@(posedge clk) p_disable_recover) recover_hits++;

  // The selected candidate payload remains alive through a nonoverlapped, multi-cycle
  // implication consequence.
  property p_unbounded_antecedent;
    int origin = cyc;
    int selected;
    first_match((cyc == 25) ##[1:$]
                    ((cyc == 27, selected = origin + 100,
                      record_suffix_start(origin, selected))
                     ##1 (cyc == 28, record_suffix_end(origin, selected))),
                record_outer(origin, selected, 4))
      |=> 1'b1 ##1 record_consequence(origin, selected);
  endproperty
  cover property (@(posedge clk) p_unbounded_antecedent) antecedent_hits++;

  // The same search may be the consequence of a nonvacuous implication; it must not start for
  // vacuous siblings and must preserve the property-local values captured by the matching root.
  property p_unbounded_consequent;
    int origin = cyc;
    int selected;
    (cyc == 32) |=>
      first_match(1'b1 ##[1:$]
                      ((cyc == 34, selected = origin + 200,
                        record_suffix_start(origin, selected))
                       ##1 (cyc == 35, record_suffix_end(origin, selected))),
                  record_outer(origin, selected, 5));
  endproperty
  cover property (@(posedge clk) p_unbounded_consequent) consequent_hits++;

  // Assert actions use the same endpoint result as cover actions. This also covers a zero lower
  // bound: the cycle-42 candidate fails immediately, while the cycle-43 candidate completes.
  property p_unbounded_assert;
    int origin = cyc;
    int selected;
    (cyc == 42) |->
      first_match(1'b1 ##[0:$]
                      ((cyc == 43, selected = origin + 300,
                        record_suffix_start(origin, selected))
                       ##1 (cyc == 44, record_suffix_end(origin, selected))),
                  record_outer(origin, selected, 6));
  endproperty
  assert property (@(posedge clk) p_unbounded_assert)
    assertion_passes++;
  else assertion_failures++;

  initial $assertvacuousoff;

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 17) disabled = 1;
    if (cyc == 18) disabled = 0;
    if (cyc == 50) begin
`ifdef TEST_VERBOSE
      $display("SUMMARY fallback=%0d overlap=%0d recover=%0d antecedent=%0d consequent=%0d starts=%0d start_sum=%0d ends=%0d end_sum=%0d outers=%0d origin_sum=%0d selected_sum=%0d consequence_calls=%0d consequence_sum=%0d",
               fallback_hits, overlap_hits, recover_hits, antecedent_hits, consequent_hits,
               suffix_start_calls, suffix_start_sum, suffix_end_calls, suffix_end_sum,
               outer_calls, outer_origin_sum, outer_selected_sum, consequence_calls,
               consequence_sum);
`endif
      `checkd(fallback_hits, 1);
      `checkd(overlap_hits, 2);
      `checkd(recover_hits, 1);
      `checkd(antecedent_hits, 1);
      `checkd(consequent_hits, 1);
      `checkd(assertion_passes, 1);
      `checkd(assertion_failures, 0);
      // Fallback candidates (2,3), two overlap candidates (8,9), the cancelled candidate
      // (15), the recovered candidate (20), and both implication searches execute their first
      // item. Only the cancelled and deliberately failed candidates omit their endpoint item.
      `checkd(suffix_start_calls, 9);
      `checkd(suffix_start_sum, 16289);
      `checkd(suffix_end_calls, 7);
      `checkd(suffix_end_sum, 14632);
      `checkd(outer_calls, 7);
      `checkd(outer_origin_sum, 137);
      `checkd(outer_selected_sum, 932);
      `checkd(consequence_calls, 1);
      `checkd(consequence_sum, 150);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
