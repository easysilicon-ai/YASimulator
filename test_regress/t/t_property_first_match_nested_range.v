// DESCRIPTION: Verilator: first_match over nested finite ranged sequences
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
  int inner_calls = 0;
  int inner_sum = 0;
  int outer_calls = 0;
  int outer_sum = 0;
  int bad_order = 0;
  int earliest_hits = 0;
  int fallback_hits = 0;
  int overlap_hits = 0;
  int consequent_calls = 0;
  int consequent_sum = 0;
  int consequent_hits = 0;
  int disable_hits = 0;
  longint unsigned inner_seen = 0;

  function void record_inner(int payload);
    inner_calls++;
    inner_sum += payload;
    inner_seen[payload] = 1'b1;
  endfunction

  function void record_outer(int payload);
    outer_calls++;
    outer_sum += payload;
    if (!inner_seen[payload]) bad_order++;
  endfunction

  function bit record_consequent(int payload);
    consequent_calls++;
    consequent_sum += payload;
    return 1'b1;
  endfunction

  // The first outer-range realization completes first.  Its inner item must execute before the
  // item attached to first_match, while the later outer realization is cancelled.
  property p_earliest;
    int payload;
    first_match((cyc == 1, payload = 11) ##[1:2]
                    ((cyc == 2) ##1 (cyc == 3, record_inner(payload))),
                record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_earliest) earliest_hits++;

  // A candidate whose prefix matched may still fail in its multi-cycle suffix.  The next ranged
  // candidate must remain alive and may become the first successful endpoint.
  property p_fallback;
    int payload;
    first_match((cyc == 7, payload = 22) ##[1:2]
                    ((cyc inside {8, 9}) ##1 (cyc == 10, record_inner(payload))),
                record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_fallback) fallback_hits++;

  // Two adjacent starts choose different outer-range offsets and complete together.  Their
  // payloads and match-item chains remain independent even though both endpoints share a tick.
  property p_overlap;
    int payload;
    first_match((cyc inside {13, 14}, payload = cyc) ##[1:2]
                    ((cyc == 15) ##1 (cyc == 16, record_inner(payload))),
                record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_overlap) overlap_hits++;

  // Those coincident first_match endpoints may also start delayed implication continuations.
  // Each continuation snapshots its selected attempt payload before later root attempts start.
  property p_antecedent;
    int payload;
    first_match((cyc inside {20, 21}, payload = cyc + 10) ##[1:2]
                    ((cyc == 22) ##1 (cyc == 23, record_inner(payload))),
                record_outer(payload))
      |=> 1'b1 ##1 record_consequent(payload);
  endproperty
  cover property (@(posedge clk) p_antecedent) consequent_hits++;

  // An asynchronous disable between the inner prefix and endpoint cancels every expanded path.
  // A later attempt at the same property still starts with independent local state.
  property p_disable;
    int origin;
    int payload;
    disable iff (disabled)
      first_match((cyc inside {28, 34}, origin = cyc, payload = cyc) ##[1:2]
                      ((cyc == origin + 1) ##1
                           (cyc == origin + 2, record_inner(payload))),
                  record_outer(payload));
  endproperty
  cover property (@(posedge clk) p_disable) disable_hits++;

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 29) disabled = 1;
    if (cyc == 30) disabled = 0;
    if (cyc == 42) begin
      `checkd(earliest_hits, 1);
      `checkd(fallback_hits, 1);
      `checkd(overlap_hits, 2);
      `checkd(consequent_hits, 2);
      `checkd(disable_hits, 1);
      `checkd(inner_calls, 7);
      `checkd(inner_sum, 155);
      `checkd(outer_calls, 7);
      `checkd(outer_sum, 155);
      `checkd(consequent_calls, 2);
      `checkd(consequent_sum, 61);
      `checkd(bad_order, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
