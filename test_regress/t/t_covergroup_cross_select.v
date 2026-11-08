// DESCRIPTION: Verilator: Explicit cross bins, binsof and intersect selections
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  localparam int DATA_WIDTH = 64;
  typedef enum bit [1:0] {WRITE_FIXED = 0, WRITE_INCR = 1, WRITE_WRAP = 2} burst_t;
  burst_t burst;
  bit [3:0] len;
  bit cross_bin_enable;

  covergroup cg;
    option.per_instance = 1;
    AWBURST_CP: coverpoint burst {
      bins fixed = {WRITE_FIXED};
      bins incr = {WRITE_INCR};
      bins wrap = {WRITE_WRAP};
    }
    AWLEN_CP: coverpoint len {
      bins short_len = {[0:3]};
      bins long_len = {[4:7]};
    }
    AWBURST_AWLEN_CROSS: cross AWBURST_CP, AWLEN_CP {
      option.at_least = 3;
      option.weight = 2;
      option.goal = 50;
      ignore_bins ignr = binsof(AWBURST_CP) intersect {WRITE_FIXED, WRITE_WRAP}
                         && binsof(AWLEN_CP) intersect
                            {(DATA_WIDTH == 64 ? 4 : 17), [5:7]};
      bins incr_short = binsof(AWBURST_CP.incr) && binsof(AWLEN_CP.short_len);
      bins fixed_wrap_short = (binsof(AWBURST_CP.fixed) || binsof(AWBURST_CP.wrap))
                              && !binsof(AWLEN_CP.long_len);
    }
  endgroup

  covergroup cg_cross_bin_iff;
    option.per_instance = 1;
    burst_cp: coverpoint burst {
      bins fixed = {WRITE_FIXED};
      bins incr = {WRITE_INCR};
    }
    len_cp: coverpoint len {
      bins short_len = {1};
      bins long_len = {5};
    }
    guarded_cross: cross burst_cp, len_cp {
      bins fixed_long = binsof(burst_cp.fixed) && binsof(len_cp.long_len)
                        iff (cross_bin_enable);
      bins incr_short = binsof(burst_cp.incr) && binsof(len_cp.short_len)
                        iff (cross_bin_enable);
    }
  endgroup

  initial begin
    cg coverage;
    cg_cross_bin_iff guarded;
    coverage = new;
    guarded = new;
    for (int b = 0; b < 3; ++b) begin
      for (int l = 0; l < 2; ++l) begin
        burst = burst_t'(b);
        len = (l != 0) ? 5 : 1;
        coverage.sample();
      end
    end
    if (coverage.get_inst_coverage() != 50.0) $fatal(1, "cross weight/goal/at_least");

    burst = WRITE_FIXED;
    len = 5;
    cross_bin_enable = 0;
    guarded.sample();
    cross_bin_enable = 1;
    guarded.sample();
    burst = WRITE_INCR;
    len = 1;
    guarded.sample();
    cross_bin_enable = 0;
    guarded.sample();
    burst = WRITE_FIXED;
    guarded.sample();
    burst = WRITE_INCR;
    len = 5;
    guarded.sample();
    if (guarded.get_inst_coverage() != 100.0) $fatal(1, "explicit cross bin iff");
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
