// DESCRIPTION: Verilator: IEEE 1800 SVA-098 illegal timing task match item
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    input a
);
  task automatic timed_task98();
    @(posedge clk);
  endtask

  task automatic wrapper_task98();
    timed_task98();
  endtask

  // SVA-098: A timing-consuming task is forbidden in every sequence match-item
  // context, including direct, standalone, first_match cover, and transitive
  // wrapper calls.
  a_sva098_implication: assert property (@(posedge clk)
                                         (a, timed_task98()) |-> 1'b1);

  a_sva098_standalone: assert property (@(posedge clk)
                                        (a, timed_task98()));

  a_sva098_first_match: assert property (@(posedge clk)
                                         first_match((a, timed_task98())));

  c_sva098_first_match: cover property (@(posedge clk)
                                        first_match((a, timed_task98())));

  a_sva098_wrapper: assert property (@(posedge clk)
                                     (a, wrapper_task98()) |-> 1'b1);
endmodule
