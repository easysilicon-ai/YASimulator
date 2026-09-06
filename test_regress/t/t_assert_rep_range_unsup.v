// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk;
  bit a;
  bit b;

  property p_nc_range_payload;
    int payload;
    @(posedge clk) a |-> (b, payload = 1) [= 1:2] ##[1:2] (payload == 1);
  endproperty

  a_nc_range_payload :
  assert property (p_nc_range_payload);

  property p_nc_suffix_or_limit;
    int payload;
    @(posedge clk) a |-> (b, payload = 1) [= 1:2]
        ##1 ((payload == 1) or (payload == 2));
  endproperty

  a_nc_suffix_or_limit :
  assert property (p_nc_suffix_or_limit);

  // A cover sequence needs all suffix endpoints.  Exceeding the configured limit is ignored
  // with COVERIGN rather than silently dropping endpoints.
  c_nc_suffix_limit: cover sequence (@(posedge clk) a[=1:2] ##[1:2] b);

  // Every finite consecutive-repetition endpoint must retain the rest of the antecedent before
  // starting followed-by.  Refuse the property cleanly when complete-path expansion is capped.
  a_cons_suffix_limit:
  assert property (@(posedge clk) ((a[*1:2] ##1 b) #-# a));
endmodule
