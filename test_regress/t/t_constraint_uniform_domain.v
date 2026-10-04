// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class UniformItem;
  rand bit [3:0] sparse;
  rand bit [7:0] two_hot;
  rand bit [15:0] two_hot16;
  rand bit [31:0] two_hot32;

  constraint sparse_c { sparse inside {4'd1, 4'd3, 4'd7, 4'd11, 4'd15}; }
  constraint two_hot_c { $countones(two_hot) == 2; }
  constraint two_hot16_c { $countones(two_hot16) == 2; }
  constraint two_hot32_c { $countones(two_hot32) == 2; }
endclass

class RestrictedItem;
  rand bit [3:0] sparse;
  rand bit [7:0] two_hot;

  constraint sparse_domain_c { sparse inside {4'd1, 4'd3, 4'd7, 4'd11, 4'd15}; }
  constraint sparse_restrict_c { sparse inside {4'd3, 4'd11}; }
  constraint two_hot_c { $countones(two_hot) == 2; }
  constraint two_hot_restrict_c { two_hot[0] == 1'b1; }
endclass

class SoftItem;
  rand bit enable;
  rand bit [3:0] sparse;

  constraint enable_c { enable == 1'b1; }
  constraint sparse_c { sparse inside {4'd1, 4'd3, 4'd7, 4'd11, 4'd15}; }
  constraint preferred_c { if (enable) soft sparse == 4'd7; }
endclass

module t;
  localparam int TRIALS = 19840;

  function automatic int sparse_index(input bit [3:0] value);
    case (value)
      1: return 0;
      3: return 1;
      7: return 2;
      11: return 3;
      15: return 4;
      default: return -1;
    endcase
  endfunction

  function automatic int two_hot_index(input bit [31:0] value, input int width);
    int first = -1;
    int second = -1;
    for (int bit_index = 0; bit_index < width; bit_index++) begin
      if (value[bit_index]) begin
        if (first == -1) first = bit_index;
        else if (second == -1) second = bit_index;
        else return -1;
      end
    end
    if (first == -1 || second == -1) return -1;
    return first * (2 * width - first - 1) / 2 + second - first - 1;
  endfunction

  initial begin
    UniformItem uniform_item;
    RestrictedItem restricted_item;
    SoftItem soft_item;
    int unsigned sparse_counts[5];
    int unsigned two_hot_counts[28];
    int unsigned two_hot16_counts[120];
    int unsigned two_hot32_counts[496];
    bit restricted_3_seen;
    bit restricted_11_seen;
    int histogram_index;
    int randomize_result;
    int unsigned min_count;
    int unsigned max_count;
    longint signed delta;
    longint unsigned chi_scaled;
    longint unsigned chi_milli;

    uniform_item = new;
    restricted_item = new;
    soft_item = new;
    repeat (TRIALS) begin
      randomize_result = uniform_item.randomize();
      `checkd(randomize_result, 1);
      `checkd(uniform_item.sparse inside {1, 3, 7, 11, 15}, 1);
      `checkd($countones(uniform_item.two_hot), 2);
      `checkd($countones(uniform_item.two_hot16), 2);
      `checkd($countones(uniform_item.two_hot32), 2);
      histogram_index = sparse_index(uniform_item.sparse);
      `checkd(histogram_index >= 0, 1);
      sparse_counts[histogram_index]++;
      histogram_index = two_hot_index({24'b0, uniform_item.two_hot}, 8);
      `checkd(histogram_index >= 0 && histogram_index < 28, 1);
      two_hot_counts[histogram_index]++;
      histogram_index = two_hot_index({16'b0, uniform_item.two_hot16}, 16);
      `checkd(histogram_index >= 0 && histogram_index < 120, 1);
      two_hot16_counts[histogram_index]++;
      histogram_index = two_hot_index(uniform_item.two_hot32, 32);
      `checkd(histogram_index >= 0 && histogram_index < 496, 1);
      two_hot32_counts[histogram_index]++;
    end

    min_count = TRIALS;
    max_count = 0;
    chi_scaled = 0;
    foreach (sparse_counts[index]) begin
      if (sparse_counts[index] < min_count) min_count = sparse_counts[index];
      if (sparse_counts[index] > max_count) max_count = sparse_counts[index];
      delta = longint'(sparse_counts[index]) * 5 - longint'(TRIALS);
      chi_scaled += delta * delta;
    end
    `checkd(min_count >= 3500, 1);
    `checkd(max_count <= 4450, 1);
    `checkd(chi_scaled <= 30 * TRIALS * 5, 1);
    chi_milli = chi_scaled * 1000 / (TRIALS * 5);
    $write("finite-set min=%0d max=%0d chi2_milli=%0d\n", min_count, max_count,
           chi_milli);

    min_count = TRIALS;
    max_count = 0;
    chi_scaled = 0;
    foreach (two_hot_counts[index]) begin
      if (two_hot_counts[index] < min_count) min_count = two_hot_counts[index];
      if (two_hot_counts[index] > max_count) max_count = two_hot_counts[index];
      delta = longint'(two_hot_counts[index]) * 28 - longint'(TRIALS);
      chi_scaled += delta * delta;
    end
    `checkd(min_count >= 580, 1);
    `checkd(max_count <= 850, 1);
    `checkd(chi_scaled <= 70 * TRIALS * 28, 1);
    chi_milli = chi_scaled * 1000 / (TRIALS * 28);
    $write("two-hot-8 min=%0d max=%0d chi2_milli=%0d\n", min_count, max_count,
           chi_milli);

    min_count = TRIALS;
    max_count = 0;
    chi_scaled = 0;
    foreach (two_hot16_counts[index]) begin
      if (two_hot16_counts[index] < min_count) min_count = two_hot16_counts[index];
      if (two_hot16_counts[index] > max_count) max_count = two_hot16_counts[index];
      delta = longint'(two_hot16_counts[index]) * 120 - longint'(TRIALS);
      chi_scaled += delta * delta;
    end
    `checkd(min_count >= 105, 1);
    `checkd(max_count <= 230, 1);
    `checkd(chi_scaled <= 220 * TRIALS * 120, 1);
    chi_milli = chi_scaled * 1000 / (TRIALS * 120);
    $write("two-hot-16 min=%0d max=%0d chi2_milli=%0d\n", min_count, max_count,
           chi_milli);

    min_count = TRIALS;
    max_count = 0;
    chi_scaled = 0;
    foreach (two_hot32_counts[index]) begin
      if (two_hot32_counts[index] < min_count) min_count = two_hot32_counts[index];
      if (two_hot32_counts[index] > max_count) max_count = two_hot32_counts[index];
      delta = longint'(two_hot32_counts[index]) * 496 - longint'(TRIALS);
      chi_scaled += delta * delta;
    end
    `checkd(min_count >= 10, 1);
    `checkd(max_count <= 75, 1);
    `checkd(chi_scaled <= longint'(750) * TRIALS * 496, 1);
    chi_milli = chi_scaled * 1000 / (TRIALS * 496);
    $write("two-hot-32 min=%0d max=%0d chi2_milli=%0d\n", min_count, max_count,
           chi_milli);

    repeat (100) begin
      randomize_result = restricted_item.randomize();
      `checkd(randomize_result, 1);
      `checkd(restricted_item.sparse inside {3, 11}, 1);
      `checkd($countones(restricted_item.two_hot), 2);
      `checkd(restricted_item.two_hot[0], 1);
      if (restricted_item.sparse == 3) restricted_3_seen = 1'b1;
      if (restricted_item.sparse == 11) restricted_11_seen = 1'b1;
    end
    `checkd(restricted_3_seen && restricted_11_seen, 1);

    repeat (10) begin
      randomize_result = soft_item.randomize();
      `checkd(randomize_result, 1);
      `checkd(soft_item.enable, 1);
      `checkd(soft_item.sparse, 7);
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
