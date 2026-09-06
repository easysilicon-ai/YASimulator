// DESCRIPTION: Verilator: Nested named properties in temporal composition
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
  int pass_hits = 0;
  int fail_hits = 0;
  int cover_hits = 0;
  int bare_fail_hits = 0;
  int bare_mix_pass = 0;
  int bare_mix_fail = 0;
  int payload_pass = 0;
  int payload_fail = 0;
  int ranged_pass = 0;
  int ranged_fail = 0;

  property delayed(bit start, bit finish);
    start ##1 finish;
  endproperty

  property forwarded(bit start, bit finish);
    delayed(start, finish);
  endproperty

  property payload_or;
    int saved;
    @(posedge clk) ((cyc == 1 || cyc == 2), saved = cyc) |->
        ((1'b1 ##1 (cyc == saved + 1)) or (1'b1 ##2 (cyc == saved + 2)));
  endproperty

  initial $assertvacuousoff;

  // The nested property call is one operand of a temporal composition. Formal
  // actuals must be substituted through both declaration levels.
  assert property (@(posedge clk)
                   (cyc == 1) |-> (forwarded(1'b1, cyc == 2) or 1'b0))
    pass_hits++;
  else fail_hits++;

  // The named operand exhausts and the other operand is false, so the complete
  // disjunction fails exactly once at the named property's endpoint.
  assert property (@(posedge clk)
                   (cyc == 4) |-> (forwarded(1'b1, 1'b0) or 1'b0))
    pass_hits++;
  else fail_hits++;

  // A false first item in the named sequence must not prevent the other
  // disjunct from succeeding on the current assertion clock.
  assert property (@(posedge clk)
                   (cyc == 7) |-> (forwarded(1'b0, 1'b0) or 1'b1))
    pass_hits++;
  else fail_hits++;

  // An arbitrarily nested OR waits after earlier alternatives exhaust and
  // succeeds at the later third endpoint.
  assert property (@(posedge clk)
                   (cyc == 10) |-> ((1'b1 ##1 1'b0) or
                                    ((1'b1 ##2 1'b0) or (1'b1 ##3 (cyc == 13)))))
    pass_hits++;
  else fail_hits++;
  cover property (@(posedge clk)
                  (cyc == 10) |-> ((1'b1 ##1 1'b0) or
                                   ((1'b1 ##2 1'b0) or (1'b1 ##3 (cyc == 13)))))
    cover_hits++;

  // Nonoverlapped implication shifts every alternative by one assertion
  // clock; it must not evaluate the immediate operand on the trigger tick.
  assert property (@(posedge clk) (cyc == 14) |=> (1'b1 or 1'b0))
    pass_hits++;
  else fail_hits++;

  // A top-level sequence/property OR starts once on every enabled assertion
  // clock. The cyc==2 and cyc==3 attempts fail immediately, while the cyc==1
  // attempt exhausts at cyc==3; both failures on cyc==3 remain distinct.
  assert property (@(posedge clk) disable iff (!(cyc inside {[1:3]}))
                   ((cyc == 1) ##1 1'b0) or ((cyc == 1) ##2 1'b0));
  else bare_fail_hits++;

  // The older cyc==5 attempt passes on the same tick that the new cyc==7
  // attempt fails. A set-valued merge would lose one of these outcomes.
  assert property (@(posedge clk) disable iff (!(cyc inside {[5:7]}))
                   ((cyc == 5) ##1 1'b0) or ((cyc == 5) ##2 (cyc == 7)))
    bare_mix_pass++;
  else bare_mix_fail++;

  // Consecutive attempts capture different property-local values. The first
  // attempt completes while the second captures, so a shared local would
  // overwrite the older branch payload and lose its pass.
  assert property (payload_or) payload_pass++;
  else payload_fail++;

  // Two overlapping attempts select different endpoints of the same ranged
  // branch and complete together at cyc==20. The fixed branch has already
  // failed, so both ranged endpoints and both attempt identities are required.
  assert property (@(posedge clk)
                   (cyc == 18 || cyc == 19) |->
                       ((1'b1 ##[1:2] (cyc == 20)) or (1'b1 ##1 1'b0)))
    ranged_pass++;
  else ranged_fail++;

  // Neither ranged branch matches. Failure is emitted once only when the last
  // candidate of the longer branch is exhausted, not at its first false sample.
  assert property (@(posedge clk)
                   (cyc == 22) |->
                       ((1'b1 ##[1:2] 1'b0) or (1'b1 ##[1:3] 1'b0)))
    ranged_pass++;
  else ranged_fail++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 27) begin
      `checkd(pass_hits, 4);
      `checkd(fail_hits, 1);
      `checkd(cover_hits, 1);
      `checkd(bare_fail_hits, 3);
      `checkd(bare_mix_pass, 1);
      `checkd(bare_mix_fail, 2);
      `checkd(payload_pass, 2);
      `checkd(payload_fail, 0);
      `checkd(ranged_pass, 2);
      `checkd(ranged_fail, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
