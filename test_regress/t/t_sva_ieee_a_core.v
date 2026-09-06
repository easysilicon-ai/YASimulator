// DESCRIPTION: Verilator: IEEE 1800 SVA sequence and sampled-value tests
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module t;
  localparam int DLY = 2;
  localparam int LO = 2;
  localparam int HI = 4;

  bit clk = 0;
  bit sig = 0;
  int cyc = 0;
  int missing = 0;
  int seen[21:80];

  initial forever #1 clk = ~clk;

  default clocking cb @(posedge clk); endclocking

  sequence seq_024;
    cyc == 3;
  endsequence

  sequence seq_027;
    @(posedge clk) cyc == 5;
  endsequence

  sequence seq_053;
    cyc == 6;
  endsequence

  sequence seq_054(x);
    x;
  endsequence

  sequence seq_055(logic [6:0] x);
    x == 7'h45;
  endsequence

  sequence seq_056(sequence actual_seq);
    actual_seq;
  endsequence

  sequence seq_056_actual;
    cyc == 8 ##1 cyc == 9;
  endsequence

  property prop_057(property actual_prop);
    actual_prop;
  endproperty

  property prop_057_actual;
    cyc == 9 |-> 1'b1;
  endproperty

  sequence seq_058(x, y);
    x ##1 y;
  endsequence

  sequence seq_059(x, y);
    x ##1 y;
  endsequence

  sequence seq_048;
    (cyc == 2 || cyc == 4)[=2];
  endsequence

  // SVA-021: A single-cycle sequence matches once.
  a_sva_021: assert property (cyc == 1 |-> 1'b1)
    ; else $error("SVA-021 single-cycle sequence failed");
  c_sva_021: cover property (cyc == 1) seen[21]++;

  // SVA-022: Adjacent starts retain two independent attempts.
  a_sva_022: assert property ((cyc == 1 || cyc == 2) |-> ##1
                              (cyc == 2 || cyc == 3))
    ; else $error("SVA-022 overlapping attempt was lost");
  c_sva_022: cover property ((cyc == 1 || cyc == 2) ##1
                             (cyc == 2 || cyc == 3)) seen[22]++;

  // SVA-023: One overlapping attempt passes and one fails.
  a_sva_023: assert property ((cyc == 1 || cyc == 2) |-> ##1 cyc == 2)
    ; else begin
      $display("SVA-023 expected second-attempt failure");
      seen[23]++;
    end
  c_sva_023: cover property (cyc == 1 ##1 cyc == 2) seen[23]++;

  // SVA-024: Named sequence used directly as a property.
  a_sva_024: assert property (cyc == 3 |-> seq_024)
    ; else $error("SVA-024 named sequence failed");
  c_sva_024: cover property (seq_024) seen[24]++;

  // SVA-025: Parentheses preserve sequence meaning.
  a_sva_025: assert property (cyc == 3 |-> (((cyc == 3))))
    ; else $error("SVA-025 parenthesized sequence failed");
  c_sva_025: cover property (((cyc == 3))) seen[25]++;

  // SVA-026: Explicit parentheses fix mixed sequence precedence.
  a_sva_026: assert property (cyc == 1 |-> (((cyc == 1) ##1 (cyc == 2)) or 1'b0))
    ; else $error("SVA-026 sequence precedence failed");
  c_sva_026: cover property ((((cyc == 1) ##1 (cyc == 2)) or 1'b0)) seen[26]++;

  // SVA-027: A named sequence can be used as an event expression.
  initial forever begin
    @seq_027;
    seen[27]++;
  end

  // SVA-029: Fixed concatenation delay.
  a_sva_029: assert property (cyc == 1 |-> ##2 cyc == 3)
    ; else $error("SVA-029 fixed delay failed");
  c_sva_029: cover property (cyc == 1 ##2 cyc == 3) seen[29]++;

  // SVA-030: Zero delay checks the same sampled tick.
  a_sva_030: assert property (cyc == 2 |-> ##0 cyc == 2)
    ; else $error("SVA-030 zero delay failed");
  c_sva_030: cover property (cyc == 2 ##0 cyc == 2) seen[30]++;

  // SVA-031: Range match at the lower endpoint.
  a_sva_031: assert property (cyc == 1 |-> ##[2:4] cyc == 3)
    ; else $error("SVA-031 lower range endpoint failed");
  c_sva_031: cover property (cyc == 1 ##[2:4] cyc == 3) seen[31]++;

  // SVA-032: Range match at the upper endpoint.
  a_sva_032: assert property (cyc == 1 |-> ##[2:4] cyc == 5)
    ; else $error("SVA-032 upper range endpoint failed");
  c_sva_032: cover property (cyc == 1 ##[2:4] cyc == 5) seen[32]++;

  // SVA-033: Finite range exhaustion produces one failure.
  a_sva_033: assert property (cyc == 1 |-> ##[2:4] cyc == 9)
    ; else seen[33]++;

  // SVA-034: Unbounded delay can complete at a later eligible tick.
  a_sva_034: assert property (cyc == 1 |-> ##[2:$] cyc == 6)
  begin
    if (cyc == 6) seen[34]++;
  end
  else $error("SVA-034 unbounded delay failed");

  // SVA-035: Parameterized fixed delay.
  a_sva_035: assert property (cyc == 1 |-> ##DLY cyc == 3)
    ; else $error("SVA-035 parameterized delay failed");
  c_sva_035: cover property (cyc == 1 ##DLY cyc == 3) seen[35]++;

  // SVA-036: Parameterized delay range.
  a_sva_036: assert property (cyc == 1 |-> ##[LO:HI] cyc == 4)
    ; else $error("SVA-036 parameterized range failed");
  c_sva_036: cover property (cyc == 1 ##[LO:HI] cyc == 4) seen[36]++;

  // SVA-040: Delay storage crosses 31/32/33-cycle boundaries.
  c_sva_040_31: cover property (cyc == 1 ##31 cyc == 32) seen[40]++;
  c_sva_040_32: cover property (cyc == 1 ##32 cyc == 33) seen[40]++;
  c_sva_040_33: cover property (cyc == 1 ##33 cyc == 34) seen[40]++;

  // SVA-041: Exact consecutive repetition.
  a_sva_041: assert property (cyc == 1 |-> ##1 (cyc inside {[2:4]})[*3])
    ; else $error("SVA-041 exact consecutive repetition failed");
  c_sva_041: cover property (cyc == 2 ##0 1'b1[*3]) seen[41]++;

  // SVA-042: Consecutive repetition range.
  c_sva_042: cover property (cyc == 2 ##0 1'b1[*2:4]) seen[42]++;

  // SVA-043: Unbounded consecutive repetition completes through a suffix.
  c_sva_043: cover property (cyc == 2 ##0 1'b1[*2:$] ##1 cyc == 6) seen[43]++;

  // SVA-045: Exact goto repetition permits nonmatching gaps.
  c_sva_045: cover property ((cyc == 2 || cyc == 4)[->2]) seen[45]++;

  // SVA-046: Goto repetition range.
  c_sva_046: cover property ((cyc inside {[2:4]})[->2:3]) seen[46]++;

  // SVA-048: Exact nonconsecutive repetition.
  a_sva_048: assert property (seq_048) seen[48]++;
  else $error("SVA-048 exact nonconsecutive repetition failed");

  // SVA-053: Named sequence declaration and instantiation.
  c_sva_053: cover property (seq_053) seen[53]++;

  // SVA-054: Untyped formal accepts scalar and packed actuals.
  c_sva_054_a: cover property (seq_054(cyc == 7)) seen[54]++;
  c_sva_054_b: cover property (seq_054(7'(cyc) == 7'd8)) seen[54]++;

  // SVA-055: Typed data formal preserves width and value.
  c_sva_055: cover property (seq_055(7'h45)) seen[55]++;

  // SVA-056: Sequence-typed formal preserves timing.
  c_sva_056: cover property (seq_056(seq_056_actual)) seen[56]++;

  // SVA-057: Property-typed formal expands a nested property.
  c_sva_057: cover property (prop_057(prop_057_actual)) seen[57]++;

  // SVA-058: Positional sequence actual arguments.
  c_sva_058: cover property (seq_058(cyc == 9, cyc == 10)) seen[58]++;

  // SVA-059: Named actual arguments may be reordered.
  c_sva_059: cover property (seq_059(.y(cyc == 11), .x(cyc == 10))) seen[59]++;

  // SVA-063: $sampled returns the assertion's sampled value.
  c_sva_063: cover property (cyc == 13 && $sampled(cyc) == 13) seen[63]++;

  // SVA-064: $rose detects the 0-to-1 sampled transition.
  c_sva_064: cover property ($rose(sig)) seen[64]++;

  // SVA-065: $fell detects the 1-to-0 sampled transition.
  c_sva_065: cover property ($fell(sig)) seen[65]++;

  // SVA-066: $stable is true on unchanged sampled values.
  c_sva_066: cover property (cyc > 2 && $stable(sig)) seen[66]++;

  // SVA-067: $changed is true on either sampled transition.
  c_sva_067: cover property ($changed(sig)) seen[67]++;

  // SVA-068: One-tick $past history.
  c_sva_068: cover property (cyc == 15 && $past(cyc) == 14) seen[68]++;

  // SVA-069: Deep $past history, including a 33-tick boundary.
  c_sva_069: cover property (cyc == 35 && $past(cyc, 33) == 2) seen[69]++;

  global clocking gcb @(posedge clk); endclocking

  // SVA-073: Global-clock future/past sampling agrees around a transition.
  c_sva_073: cover property (cyc == 2 && $future_gclk(sig)) seen[73]++;

  // SVA-074: Global-clock rising/falling/stable/changing functions all fire.
  c_sva_074_r: cover property ($rising_gclk(sig)) seen[74]++;
  c_sva_074_f: cover property ($falling_gclk(sig)) seen[74]++;
  c_sva_074_s: cover property (cyc > 5 && $stable_gclk(sig)) seen[74]++;
  c_sva_074_c: cover property ($changing_gclk(sig)) seen[74]++;

  // SVA-075: Sequence and with equal endpoints.
  c_sva_075: cover property ((cyc == 18 ##1 cyc == 19) and
                             (cyc == 18 ##1 cyc == 19)) seen[75]++;

  // SVA-076: Sequence and completes at the later unequal endpoint.
  c_sva_076: cover property ((cyc == 18 ##1 1'b1) and
                             (cyc == 18 ##2 cyc == 20)) seen[76]++;

  // SVA-077: Sequence and fails when only one operand matches.
  a_sva_077: assert property (cyc == 18 |-> ((1'b1 ##1 1'b1) and
                                             (1'b1 ##1 1'b0)))
    ; else seen[77]++;

  // SVA-078: Intersect succeeds for equal endpoints.
  c_sva_078: cover property ((cyc == 20 ##1 1'b1) intersect
                             (cyc == 20 ##1 1'b1)) seen[78]++;

  // SVA-079: Intersect cannot match unequal endpoints and the assertion fails.
  a_sva_079: assert property (cyc == 20 |-> ((1'b1 ##1 1'b1) intersect
                                             (1'b1 ##2 1'b1)))
    ; else seen[79]++;

  // SVA-080: Sequence or succeeds through its left branch.
  c_sva_080: cover property ((cyc == 22) or 1'b0) seen[80]++;

  always_ff @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 2) sig <= 1'b1;
    if (cyc == 4) sig <= 1'b0;
  end

  initial begin
    wait (cyc >= 43);
    @(negedge clk);
    for (int id = 21; id <= 80; ++id) begin
      if (!(id inside {28, 37, 38, 39, 44, 47, 49, 50, 51, 52, 60, 61, 62,
                       70, 71, 72})) begin
        if (seen[id] == 0) begin
          $display("Missing SVA-%03d", id);
          ++missing;
        end
      end
    end
    `checkd(missing, 0);
    `checkd(seen[22], 2);
    `checkd(seen[23], 2);
    `checkd(seen[40], 3);
    `checkd(seen[54], 2);
    `checkd(seen[74] >= 4, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
