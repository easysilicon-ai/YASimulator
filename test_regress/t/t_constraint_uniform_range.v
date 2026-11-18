// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A variable constrained only by a range of constants must be uniform over the
// range (IEEE 1800-2023 18.5.10), for "inside" ranges, mixed value/range lists
// (overlaps counted once), and conjunctions of comparisons with constants.
// Ranges that are not intervals of bit patterns, and variables with further
// constraints, are solved without a uniform candidate and must stay legal.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class RangeItem;
  rand int unsigned len;
  rand bit [7:0] mixed;
  rand int small_signed;
  rand bit [15:0] rel;
  rand int signed_rel;
  rand bit [63:0] any64;

  constraint len_c { len inside {[1 : 10]}; }
  constraint mixed_c { mixed inside {8'd1, [8'd5 : 8'd8], 8'd20, [8'd6 : 8'd12]}; }
  constraint small_signed_c { small_signed inside {[0 : 3]}; }
  constraint rel_c { rel >= 16'd100 && rel < 16'd110; }
  constraint signed_rel_c { signed_rel >= 0 && signed_rel <= 4; }
  constraint any64_c { any64 inside {[64'd0 : 64'hffff_ffff_ffff_ffff]}; }
endclass

class FallbackItem;
  rand int unsigned restricted;
  rand int negative;

  constraint restricted_c { restricted inside {[1 : 10]}; }
  constraint restricted_more_c { restricted != 5; }
  constraint negative_c { negative inside {[-3 : 3]}; }
endclass

module t;
  localparam int TRIALS = 20000;

  int errors = 0;

  // Counts must be close to TRIALS / nbins: within MAX_DEV of the expectation
  // per bin, and chi-square (scaled by nbins / TRIALS) at most CHI_LIMIT.
  task automatic check_uniform(string name, int unsigned counts[$], int max_dev, int chi_limit);
    longint signed delta;
    longint unsigned chi_scaled = 0;
    int unsigned min_count = TRIALS;
    int unsigned max_count = 0;
    const int nbins = counts.size();
    const int expected = TRIALS / nbins;
    foreach (counts[index]) begin
      if (counts[index] < min_count) min_count = counts[index];
      if (counts[index] > max_count) max_count = counts[index];
      delta = longint'(counts[index]) * nbins - longint'(TRIALS);
      chi_scaled += delta * delta;
    end
    $write("%s bins=%0d min=%0d max=%0d chi2_milli=%0d\n", name, nbins, min_count, max_count,
           chi_scaled * 1000 / (longint'(TRIALS) * nbins));
    `checkd(min_count >= expected - max_dev, 1);
    `checkd(max_count <= expected + max_dev, 1);
    `checkd(chi_scaled <= longint'(chi_limit) * TRIALS * nbins, 1);
  endtask

  initial begin
    RangeItem item;
    FallbackItem fallback;
    int unsigned len_counts[$];
    int unsigned mixed_counts[$];
    int unsigned small_signed_counts[$];
    int unsigned rel_counts[$];
    int unsigned signed_rel_counts[$];
    int unsigned restricted_seen[11];
    int unsigned any64_high;
    int mixed_index;
    int randomize_result;

    any64_high = 0;
    len_counts = '{10{0}};
    mixed_counts = '{10{0}};
    small_signed_counts = '{4{0}};
    rel_counts = '{10{0}};
    signed_rel_counts = '{5{0}};

    item = new;
    repeat (TRIALS) begin
      randomize_result = item.randomize();
      `checkd(randomize_result, 1);
      `checkd(item.len >= 1 && item.len <= 10, 1);
      len_counts[item.len - 1]++;
      case (item.mixed)
        1: mixed_index = 0;
        5, 6, 7, 8, 9, 10, 11, 12: mixed_index = int'(item.mixed) - 4;
        20: mixed_index = 9;
        default: mixed_index = -1;
      endcase
      `checkd(mixed_index >= 0, 1);
      mixed_counts[mixed_index]++;
      `checkd(item.small_signed >= 0 && item.small_signed <= 3, 1);
      small_signed_counts[item.small_signed]++;
      `checkd(item.rel >= 100 && item.rel < 110, 1);
      rel_counts[item.rel - 100]++;
      `checkd(item.signed_rel >= 0 && item.signed_rel <= 4, 1);
      signed_rel_counts[item.signed_rel]++;
      if (item.any64[63]) any64_high++;
    end
    check_uniform("inside-range", len_counts, 200, 40);
    check_uniform("mixed-union", mixed_counts, 200, 40);
    check_uniform("signed-range", small_signed_counts, 300, 30);
    check_uniform("relational", rel_counts, 200, 40);
    check_uniform("signed-relational", signed_rel_counts, 270, 30);
    // Top bit of a full 64-bit range: half of the trials, within 5 sigma
    `checkd(any64_high > TRIALS / 2 - 360 && any64_high < TRIALS / 2 + 360, 1);

    fallback = new;
    repeat (500) begin
      randomize_result = fallback.randomize();
      `checkd(randomize_result, 1);
      `checkd(fallback.restricted >= 1 && fallback.restricted <= 10, 1);
      `checkd(fallback.restricted != 5, 1);
      restricted_seen[fallback.restricted]++;
      `checkd(fallback.negative >= -3 && fallback.negative <= 3, 1);
    end
    for (int value = 1; value <= 10; value++) begin
      if (value != 5) `checkd(restricted_seen[value] > 0, 1);
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
