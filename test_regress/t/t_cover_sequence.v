// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);

  localparam int MIN_N = 3;

  logic [63:0] crc = 64'h5aef0c8dd70a4497;
  logic rst_n = 1'b0;
  logic a, b, c, d, e;
  int cyc = 0;

  int hit_simple = 0;
  int hit_clocked = 0;
  int hit_range = 0;
  int hit_range_or = 0;
  int hit_nested_range = 0;
  int hit_nested_1 = 0;
  int hit_nested_2 = 0;
  int hit_wide_range = 0;
  int hit_wide_range_lo = 0;
  int hit_wide_range_hi = 0;
  int ref_wide_range = 0;
  bit a_history[0:99];
  int hit_cart_range = 0;
  int hit_cart_11 = 0;
  int hit_cart_12 = 0;
  int hit_cart_21 = 0;
  int hit_cart_22 = 0;
  int hit_clocked_disable = 0;
  int hit_default_disable = 0;
  int hit_consrep_range = 0;
  int hit_consrep_range_or = 0;
  int hit_consrep_1 = 0;
  int hit_consrep_2 = 0;
  int hit_consrep_3 = 0;
  int hit_consrep_unbounded_0 = 0;
  int hit_consrep_star = 0;
  int hit_consrep_unbounded_1 = 0;
  int hit_consrep_plus = 0;
  int hit_consrep_unbounded_2 = 0;
  int hit_consrep_unbounded_2_expanded = 0;
  int hit_consrep_unbounded_param = 0;
  int hit_consrep_unbounded_param_expanded = 0;
  int hit_goto_2 = 0;
  int ref_goto_2 = 0;
  int hit_goto_2_3 = 0;
  int ref_goto_3 = 0;
  int hit_goto_2_unbounded = 0;
  int ref_goto_2_unbounded = 0;
  int hit_noncons_2 = 0;
  int hit_noncons_2_3 = 0;
  int hit_noncons_2_unbounded = 0;
  int ref_noncons_2 = 0;
  int ref_noncons_2_3 = 0;
  int ref_noncons_2_unbounded = 0;
  int noncons_counts[0:99];
  int goto_before_prev_tick = -1;
  int goto_prev_tick = -1;
  int goto_last_tick = -1;

  default clocking cb @(posedge clk);
  endclocking

  // Non-adjacent CRC bits to avoid LFSR shift correlation
  assign a = crc[0];
  assign b = crc[5];
  assign c = crc[10];
  assign d = crc[15];
  assign e = crc[20];

  // Form 1: cover sequence ( sexpr ) stmt
  cover sequence (a | b | c | d | e) hit_simple++;

  // Form 2: cover sequence ( clocking_event sexpr ) stmt
  cover sequence (@(posedge clk) (a | b | c | d | e) ##[1:3] b) hit_clocked++;

  // Sequence 'or' must preserve every end-of-match from its ranged operand.
  cover sequence (a ##[1:3] b) hit_range++;
  cover sequence ((a ##[1:3] b) or 1'b0) hit_range_or++;
  cover sequence (a ##[1:2] (b ##1 c)) hit_nested_range++;
  cover sequence (a ##1 (b ##1 c)) hit_nested_1++;
  cover sequence (a ##2 (b ##1 c)) hit_nested_2++;
  cover sequence (a ##[1:300] b) hit_wide_range++;
  cover sequence (a ##[1:150] b) hit_wide_range_lo++;
  cover sequence (a ##[151:300] b) hit_wide_range_hi++;
  cover sequence (a ##[1:2] (b ##[1:2] c)) hit_cart_range++;
  cover sequence (a ##1 (b ##1 c)) hit_cart_11++;
  cover sequence (a ##1 (b ##2 c)) hit_cart_12++;
  cover sequence (a ##2 (b ##1 c)) hit_cart_21++;
  cover sequence (a ##2 (b ##2 c)) hit_cart_22++;

  // Form 3: cover sequence ( clocking_event disable iff (expr) sexpr ) stmt
  cover sequence (@(posedge clk) disable iff (!rst_n) a ##1 b) hit_clocked_disable++;

  // Form 4: cover sequence ( disable iff (expr) sexpr ) stmt
  cover sequence (disable iff (!rst_n) a ##1 c) hit_default_disable++;

  // Form 5: consecutive repetition, counted per end-of-match
  cover sequence (a [* 2: 3]) hit_consrep_range++;
  cover sequence ((a [* 1: 3]) or 1'b0) hit_consrep_range_or++;
  cover sequence (a [* 1]) hit_consrep_1++;
  cover sequence (a [* 2]) hit_consrep_2++;
  cover sequence (a [* 3]) hit_consrep_3++;

  // Explicit unbounded ranges and their IEEE 1800-2023 equivalents
  cover sequence (a [*0:$]) hit_consrep_unbounded_0++;
  cover sequence (a [*]) hit_consrep_star++;
  cover sequence (a [*1:$]) hit_consrep_unbounded_1++;
  cover sequence (a [+]) hit_consrep_plus++;
  cover sequence (a [*2:$]) hit_consrep_unbounded_2++;
  cover sequence (a ##1 a [+]) hit_consrep_unbounded_2_expanded++;
  cover sequence (a [*MIN_N:$]) hit_consrep_unbounded_param++;
  cover sequence (a [*2] ##1 a [+]) hit_consrep_unbounded_param_expanded++;

  // Exact goto needs one independent wait process per assertion-clock start.
  cover sequence (a [-> 2]) hit_goto_2++;
  cover sequence (a [-> 2:3]) hit_goto_2_3++;
  cover sequence (a [-> 2:$]) hit_goto_2_unbounded++;
  cover sequence (a [= 2]) hit_noncons_2++;
  cover sequence (a [= 2:3]) hit_noncons_2_3++;
  cover sequence (a [= 2:$]) hit_noncons_2_unbounded++;

  always @(posedge clk) begin
`ifdef TEST_VERBOSE
    $write("[%0t] cyc=%0d crc=%x a=%b b=%b c=%b d=%b e=%b\n", $time, cyc, crc, a, b, c, d, e);
`endif
    if (a) begin
      if (goto_last_tick >= 0) ref_goto_2 += goto_last_tick - goto_prev_tick;
      if (goto_last_tick >= 0) ref_goto_2_unbounded += goto_last_tick + 1;
      if (goto_prev_tick >= 0) ref_goto_3 += goto_prev_tick - goto_before_prev_tick;
      goto_before_prev_tick = goto_prev_tick;
      goto_prev_tick = goto_last_tick;
      goto_last_tick = cyc;
    end
    for (int start = 0; start <= cyc; ++start) begin
      if (a) noncons_counts[start]++;
      if (noncons_counts[start] == 2) begin
        ref_noncons_2++;
        ref_noncons_2_3++;
        ref_noncons_2_unbounded++;
      end else if (noncons_counts[start] == 3) begin
        ref_noncons_2_3++;
        ref_noncons_2_unbounded++;
      end else if (noncons_counts[start] > 3) begin
        ref_noncons_2_unbounded++;
      end
    end
    if (b) begin
      for (int delay = 1; delay <= cyc && delay <= 300; ++delay) begin
        if (a_history[cyc-delay]) ref_wide_range++;
      end
    end
    a_history[cyc] = a;
    cyc <= cyc + 1;
    crc <= {crc[62:0], crc[63] ^ crc[2] ^ crc[1] ^ crc[0]};
    if (cyc == 2) rst_n <= 1'b1;
    if (cyc == 99) begin
      `checkh(crc, 64'h261a9f1371d7aadf);
      $finish;
    end
  end

  // Read the counters in 'final', not the clocked block: a same-cycle read of a
  // cover counter races the cover's increment under --threads (vltmt). Verilator
  // counts one more end-of-match than others on some forms.
  final begin
`ifdef TEST_VERBOSE
    $write("simple=%0d clocked=%0d clk_dis=%0d def_dis=%0d range=%0d 2=%0d 3=%0d\n", hit_simple,
           hit_clocked, hit_clocked_disable, hit_default_disable, hit_consrep_range, hit_consrep_2,
           hit_consrep_3);
`endif
    `checkd(hit_simple, 96);  // Other sims: 5, 95
    `checkd(hit_clocked, 149);
    `checkd(hit_range_or, hit_range);
    `checkd(hit_nested_range, hit_nested_1 + hit_nested_2);
`ifdef TEST_VERBOSE
    $write("wide=%0d split=%0d ref=%0d\n", hit_wide_range,
           hit_wide_range_lo + hit_wide_range_hi, ref_wide_range);
`endif
    `checkd(hit_wide_range, ref_wide_range);
    `checkd(hit_wide_range_lo + hit_wide_range_hi, ref_wide_range);
    `checkd(hit_cart_range, hit_cart_11 + hit_cart_12 + hit_cart_21 + hit_cart_22);
    `checkd(hit_clocked_disable, 27);
    `checkd(hit_default_disable, 30);
    `checkd(hit_consrep_2, 30);  // Other sims: 29
    `checkd(hit_consrep_3, 14);  // Other sims: 13
    // a[*2:3] == a[*2] or a[*3] (IEEE 1800-2023 16.9.2)
    `checkd(hit_consrep_range, hit_consrep_2 + hit_consrep_3);
    `checkd(hit_consrep_range_or, hit_consrep_1 + hit_consrep_2 + hit_consrep_3);
    `checkd(hit_consrep_unbounded_0, hit_consrep_star);
    `checkd(hit_consrep_unbounded_1, hit_consrep_plus);
    `checkd(hit_consrep_unbounded_2, hit_consrep_unbounded_2_expanded);
    `checkd(hit_consrep_unbounded_param, hit_consrep_unbounded_param_expanded);
    `checkd(hit_goto_2, ref_goto_2);
    `checkd(hit_goto_2_3, ref_goto_2 + ref_goto_3);
    `checkd(hit_goto_2_unbounded, ref_goto_2_unbounded);
    `checkd(hit_noncons_2, ref_noncons_2);
    `checkd(hit_noncons_2_3, ref_noncons_2_3);
    `checkd(hit_noncons_2_unbounded, ref_noncons_2_unbounded);
    $write("*-* All Finished *-*\n");
  end
endmodule
