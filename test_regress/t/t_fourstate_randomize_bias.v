// DESCRIPTION: Verilator: Four-state constrained randomization distribution smoke test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  class distribution_item;
    rand logic [1:0] uniform_value = 2'bxx;
    rand logic weighted_value = 1'bx;
    constraint uniform_domain { uniform_value inside {[0:3]}; }
    constraint weighted_domain { weighted_value dist { 0 := 1, 1 := 3 }; }
  endclass

  initial begin
    distribution_item item;
    int uniform_counts[4];
    int weighted_ones;
    item = new;
    repeat (256) begin
      if (item.randomize() == 0) $stop;
      if ($isunknown(item.uniform_value) || $isunknown(item.weighted_value)) $stop;
      uniform_counts[item.uniform_value]++;
      weighted_ones += item.weighted_value;
    end
    // Deliberately broad deterministic smoke limits: reject a material solver bias while
    // avoiding a flaky statistical test. Each uniform bucket expects 64 observations.
    foreach (uniform_counts[i]) begin
      if (uniform_counts[i] < 32 || uniform_counts[i] > 96) $stop;
    end
    // The weighted value expects 75% ones; accept 60% through 90%.
    if (weighted_ones < 154 || weighted_ones > 230) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
