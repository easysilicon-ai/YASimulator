// DESCRIPTION: Verilator: IEEE 1800 multiclock handoff semantics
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
  bit clk0 = 0;
  bit clk1 = 0;
  bit a = 0;
  bit b = 0;
  int concat_zero_hits = 0;
  int concat_one_hits = 0;
  int overlap_hits = 0;
  int nonoverlap_hits = 0;
  time concat_zero_time = 0;
  time concat_one_time = 0;
  time overlap_time = 0;
  time nonoverlap_time = 0;
  int payload_hits = 0;
  int payload_calls = 0;
  int payload_sum = 0;
  int payload_data = 0;
  bit payload_a = 0;
  bit cancel_a = 0;
  bit cancel_rst = 0;
  int cancel_hits = 0;
  bit override_b = 0;
  int override_hits = 0;
  time override_time = 0;
  bit tail_a = 0;
  bit dest_tail = 0;
  int tail_hits = 0;
  time tail_time = 0;
  int explicit_tail_hits = 0;
  time explicit_tail_time = 0;
  bit range_prefix = 0;
  bit range_end = 0;
  int range_hits = 0;
  time range_time = 0;
  bit past_start = 0;
  bit history_data = 0;
  int past_hits = 0;
  time past_time = 0;
  bit rise_start = 0;
  int fell_hits = 0;
  int rose_hits = 0;
  int explicit_data = 1;
  int explicit_formal_hits = 0;
  int explicit_formal_sum = 0;
  int explicit_init_hits = 0;
  int explicit_init_sum = 0;
  bit property_control_trigger = 0;
  bit property_control_nonoverlap_trigger = 0;
  bit property_control_history = 0;
  bit property_control_select = 0;
  bit property_control_q = 0;
  int property_control_passes = 0;
  int property_control_failures = 0;
  int property_control_covers = 0;
  int property_control_nonoverlap_passes = 0;
  int property_control_nonoverlap_failures = 0;
  bit property_control_parallel_trigger = 0;
  int property_control_mode = 0;
  bit property_control_r = 0;
  int property_control_parallel_passes = 0;
  int property_control_parallel_failures = 0;

  initial $assertvacuousoff;

  function automatic void record_payload(input int value);
    payload_calls++;
    payload_sum += value;
  endfunction

  function automatic void record_explicit_formal(input int value);
    explicit_formal_sum += value;
  endfunction

  function automatic int capture_explicit_init();
    return explicit_data;
  endfunction

  function automatic void record_explicit_init(input int value);
    explicit_init_sum += value;
  endfunction

  sequence multiclock_payload_s;
    int saved;
    (payload_a, saved = payload_data) ##1 @(posedge clk1) (b, record_payload(saved));
  endsequence

  sequence explicit_leading_clock_s;
    @(posedge clk1) override_b;
  endsequence

  sequence explicit_local_formal_s(local input int captured);
    @(posedge clk1) (override_b, record_explicit_formal(captured));
  endsequence

  /* verilator lint_off IMPLICITSTATIC */
  sequence explicit_local_init_s;
    int captured = capture_explicit_init();
    @(posedge clk1) (override_b && captured == 9, record_explicit_init(captured));
  endsequence
  /* verilator lint_on IMPLICITSTATIC */

  // SVA-134: ##0 accepts a simultaneous destination tick, while ##1 waits for the nearest
  // strictly subsequent destination tick.
  c_concat_zero: cover property (@(posedge clk0) a ##0 @(posedge clk1) b) begin
    concat_zero_hits++;
    concat_zero_time = $time;
  end
  c_concat_one: cover property (@(posedge clk0) a ##1 @(posedge clk1) b) begin
    concat_one_hits++;
    concat_one_time = $time;
  end

  // SVA-135: The same possibly-overlapping/strict distinction applies to multiclocked
  // overlapped and nonoverlapped implication.
  c_overlap: cover property (@(posedge clk0) a |-> @(posedge clk1) b) begin
    overlap_hits++;
    overlap_time = $time;
  end
  c_nonoverlap: cover property (@(posedge clk0) a |=> @(posedge clk1) b) begin
    nonoverlap_hits++;
    nonoverlap_time = $time;
  end

  // SVA-141: Each overlapping attempt carries its own local payload across the clock handoff.
  c_payload: cover property (@(posedge clk0) multiclock_payload_s) payload_hits++;

  c_cancel: cover property (@(posedge clk0) disable iff (cancel_rst)
                            cancel_a ##1 @(posedge clk1) b) cancel_hits++;

  // Juxtaposed clocks override left to right: the declaration clock replaces the outer clk0.
  c_override: cover property (@(posedge clk0) explicit_leading_clock_s) begin
    override_hits++;
    override_time = $time;
  end


  // The local formal is captured on the named sequence's semantic leading clk1, not on the
  // outer clk0. The data changes from 1 to 9 between the simultaneous clocks and clk1-only tick.
  c_explicit_formal: cover property (@(posedge clk0)
                                    explicit_local_formal_s(explicit_data))
    explicit_formal_hits++;

  // A sequence-local declaration initializer is the same kind of call-site prologue. It must
  // run on clk1 after explicit_data changes to 9, rather than on the simultaneous outer clk0
  // edge that still sees 1.
  c_explicit_init: cover property (@(posedge clk0) explicit_local_init_s)
    explicit_init_hits++;

  // Clock flow remains on clk1 through the unclocked ##1 tail of the consequent.
  c_tail: cover property (@(posedge clk0) tail_a |=>
                          @(posedge clk1) b ##1 dest_tail) begin
    tail_hits++;
    tail_time = $time;
  end

  // A repeated explicit destination clock remains in that destination domain; ##1 must not
  // fall back to the outer assertion clock.
  c_explicit_tail: cover property (@(posedge clk0) tail_a |=>
                                   @(posedge clk1) b ##1 @(posedge clk1) dest_tail) begin
    explicit_tail_hits++;
    explicit_tail_time = $time;
  end

  // A finite ranged consequent stays on the destination clock and succeeds at its earliest
  // matching endpoint.  This stimulus matches only the upper bound.
  c_range: cover property (@(posedge clk0) tail_a |=>
                           @(posedge clk1) range_prefix ##[1:2] range_end) begin
    range_hits++;
    range_time = $time;
  end

  // An implicit sampled-value clock belongs to the destination domain. At time 19 the prior
  // clk1 sample is 1, while the prior clk0 sample is 0, so this detects a lost clock domain.
  c_destination_past: cover property (@(posedge clk0) past_start |=>
                                      @(posedge clk1) $past(history_data)) begin
    past_hits++;
    past_time = $time;
  end

  // The other implicit sampled-value functions use the same destination-clock history.
  // At time 19 history_data falls relative to clk1 but is stable relative to clk0.
  c_destination_fell: cover property (@(posedge clk0) past_start |=>
                                      @(posedge clk1) ($fell(history_data)
                                                       && !$rose(history_data)
                                                       && !$stable(history_data)))
    fell_hits++;

  // At time 23 history_data rises relative to clk1 but is stable relative to clk0.
  c_destination_rose: cover property (@(posedge clk0) rise_start |=>
                                      @(posedge clk1) ($rose(history_data)
                                                       && !$fell(history_data)
                                                       && !$stable(history_data)))
    rose_hits++;

  // A finite nonlinear property-control tree keeps the destination clock selected by the
  // implication handoff.  The branch condition's implicit $past also uses clk1 history: the
  // previous clk1 sample is 1 while the previous clk0 sample is 0.
  a_property_control: assert property (@(posedge clk0) property_control_trigger |->
                                       @(posedge clk1)
                                         if ($past(property_control_history))
                                           ((1'b1 ##1 1'b0)
                                            or (1'b1 ##2 property_control_q))
                                         else (1'b1 ##1 1'b0))
    property_control_passes++;
  else
    property_control_failures++;
  c_property_control: cover property (@(posedge clk0) property_control_trigger |->
                                      @(posedge clk1)
                                        if ($past(property_control_history))
                                          ((1'b1 ##1 1'b0)
                                           or (1'b1 ##2 property_control_q))
                                        else (1'b1 ##1 1'b0))
    property_control_covers++;

  // Nonoverlapped implication must skip a simultaneous destination tick before selecting the
  // property branch.  property_control_select changes only after that simultaneous edge.
  a_property_control_nonoverlap:
  assert property (@(posedge clk0) property_control_nonoverlap_trigger |=>
                   @(posedge clk1)
                     if (property_control_select) (1'b1 ##1 property_control_q)
                     else 1'b0)
    property_control_nonoverlap_passes++;
  else
    property_control_nonoverlap_failures++;

  // The common destination-clock endpoint scheduler also owns the finite parallel sequence
  // operators selected by property case branches.
  a_property_control_parallel:
  assert property (@(posedge clk0) property_control_parallel_trigger |->
                   @(posedge clk1)
                     case (property_control_mode)
                       1: (1'b1 ##1 property_control_q)
                          and (1'b1 ##2 property_control_r);
                       2: (1'b1 ##2 property_control_q)
                          intersect (1'b1 ##2 property_control_r);
                       3: (1'b1 ##1 property_control_q)
                          within (1'b1 ##2 property_control_r);
                       4: (1'b1 ##1 property_control_q) [*2];
                       default: 1'b0;
                     endcase)
    property_control_parallel_passes++;
  else
    property_control_parallel_failures++;

  initial begin
    #4 a = 1;
    b = 1;
    #1 clk0 = 1;
    clk1 = 1;
    #1 clk0 = 0;
    clk1 = 0;
    a = 0;
    override_b = 1;
    explicit_data = 9;
    #3 clk1 = 1;
    #1 clk1 = 0;
    override_b = 0;

    payload_a = 1;
    payload_data = 1;
    #1;
    clk0 = 1;
    #1 clk0 = 0;
    payload_data = 2;
    #1;
    clk0 = 1;
    #1 clk0 = 0;
    payload_a = 0;
    history_data = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;

    cancel_a = 1;
    tail_a = 1;
    range_prefix = 1;
    past_start = 1;
    history_data = 0;
    #1 clk0 = 1;
    #1 clk0 = 0;
    tail_a = 0;
    past_start = 0;
    cancel_rst = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    cancel_rst = 0;
    dest_tail = 1;
    history_data = 1;
    rise_start = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    rise_start = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;
    cancel_a = 0;
    dest_tail = 0;
    #2;
    range_end = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    range_end = 0;
    #2;

    // Prime clk1 history independently, then start a clk0 attempt.  Only the upper OR endpoint
    // succeeds on clk1.
    property_control_history = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    property_control_history = 0;
    property_control_trigger = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    property_control_trigger = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;
    property_control_q = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    property_control_q = 0;

    // The next clk1 history value is zero, selecting a branch that exhausts and fails once.
    property_control_trigger = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    property_control_trigger = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;

    // A simultaneous clk0/clk1 edge is not eligible for |=>.  Selection and completion occur
    // on the following two destination ticks.
    property_control_nonoverlap_trigger = 1;
    property_control_select = 0;
    #1 clk0 = 1;
    clk1 = 1;
    #1 clk0 = 0;
    clk1 = 0;
    property_control_nonoverlap_trigger = 0;
    property_control_select = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    property_control_q = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    property_control_q = 0;
    #2;

    // Exercise sequence-and, intersect, within, and finite multi-cycle repetition on the
    // destination clock.  The parallel cases end on the second clk1 tick after selection;
    // repetition ends on the third.
    for (int mode = 1; mode <= 4; mode++) begin
      property_control_mode = mode;
      property_control_parallel_trigger = 1;
      #1 clk0 = 1;
      #1 clk0 = 0;
      property_control_parallel_trigger = 0;
      #1 clk1 = 1;
      #1 clk1 = 0;
      property_control_q = mode != 2;
      #1 clk1 = 1;
      #1 clk1 = 0;
      property_control_q = 1;
      property_control_r = 1;
      #1 clk1 = 1;
      #1 clk1 = 0;
      property_control_q = 0;
      property_control_r = 0;
      property_control_q = mode == 4;
      #1 clk1 = 1;
      #1 clk1 = 0;
      property_control_q = 0;
    end
    #2;

    `checkd(concat_zero_hits, 1);
    `checkd(concat_zero_time, 5);
    `checkd(overlap_hits, 1);
    `checkd(overlap_time, 5);
    `checkd(concat_one_hits, 1);
    `checkd(concat_one_time, 9);
    `checkd(nonoverlap_hits, 1);
    `checkd(nonoverlap_time, 9);
    `checkd(payload_hits, 2);
    `checkd(payload_calls, 2);
    `checkd(payload_sum, 3);
    `checkd(cancel_hits, 1);
    `checkd(override_hits, 1);
    `checkd(override_time, 9);
    `checkd(tail_hits, 1);
    `checkd(tail_time, 23);
    `checkd(explicit_tail_hits, 1);
    `checkd(explicit_tail_time, 23);
    `checkd(range_hits, 1);
    `checkd(range_time, 27);
    `checkd(past_hits, 1);
    `checkd(past_time, 19);
    `checkd(fell_hits, 1);
    `checkd(rose_hits, 1);
    `checkd(explicit_formal_hits, 1);
    `checkd(explicit_formal_sum, 9);
    `checkd(explicit_init_hits, 1);
    `checkd(explicit_init_sum, 9);
    `checkd(property_control_passes, 1);
    `checkd(property_control_failures, 1);
    `checkd(property_control_covers, 1);
    `checkd(property_control_nonoverlap_passes, 1);
    `checkd(property_control_nonoverlap_failures, 0);
    `checkd(property_control_parallel_passes, 4);
    `checkd(property_control_parallel_failures, 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
