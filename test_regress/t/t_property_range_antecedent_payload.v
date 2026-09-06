// DESCRIPTION: Verilator: SVA ranged antecedent per-endpoint payload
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
  int passes = 0;
  int failures = 0;
  int next_passes = 0;
  int next_failures = 0;
  int unbounded_passes = 0;
  int unbounded_failures = 0;
  int inline_passes = 0;
  int inline_failures = 0;
  int item_sum = 0;

  function void add_item(input int value);
    item_sum += value;
  endfunction

  property p_endpoint_payload;
    int start;
    int endpoint;
    @(posedge clk) (cyc == 0, start = cyc + 10) ##[1:2] (1'b1, endpoint = cyc) |->
        ##1 (start == 10 && cyc == endpoint + 1);
  endproperty

  a_endpoint_payload: assert property (p_endpoint_payload)
    passes++;
  else failures++;

  property p_endpoint_payload_next;
    int endpoint;
    @(posedge clk) (cyc == 0) ##[1:2] (1'b1, endpoint = cyc) |=>
        (cyc == endpoint + 1);
  endproperty

  a_endpoint_payload_next: assert property (p_endpoint_payload_next)
    next_passes++;
  else next_failures++;

  property p_unbounded_payload;
    int endpoint;
    @(posedge clk) disable iff (cyc == 4)
        (cyc == 0) ##[1:$] (cyc <= 5 && cyc != 3 && cyc != 4, endpoint = cyc) |->
        ##1 (cyc == endpoint + 1);
  endproperty

  a_unbounded_payload: assert property (p_unbounded_payload)
    unbounded_passes++;
  else unbounded_failures++;

  a_inline_match_item: assert property (
      @(posedge clk) (cyc == 0) ##[1:3] (cyc <= 2, add_item(cyc)) |-> 1'b1)
    inline_passes++;
  else inline_failures++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 8) begin
      `checkd(passes, 2);
      `checkd(failures, 0);
      `checkd(next_passes, 2);
      `checkd(next_failures, 0);
      `checkd(unbounded_passes, 2);
      `checkd(unbounded_failures, 0);
      `checkd(inline_passes, 2);
      `checkd(inline_failures, 0);
      `checkd(item_sum, 3);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
