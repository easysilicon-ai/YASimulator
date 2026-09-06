// DESCRIPTION: Verilator: Finite first_match embedded in sequence-or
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

module t;
  bit clk = 0;
  int cyc = 0;
  int item_calls = 0;
  int item_log = 0;
  int payload_calls = 0;
  int payload_value = 0;
  int cover_hits = 0;

  function void record_item(int tag);
    item_calls++;
    item_log = 10 * item_log + tag;
  endfunction

  function void record_payload(int value);
    payload_calls++;
    payload_value = value;
  endfunction

  // A first_match nested below sequence-or selects its earliest ranged endpoint.  Its attached
  // match items execute before the enclosing property publishes the successful outcome.
  property p_embedded_range;
    int payload;
    (cyc == 1) |->
      ((first_match(1'b1 ##[1:2] (cyc == 3)), payload = 31,
        record_payload(payload), record_item(1)) or
       (1'b0, record_item(9)));
  endproperty
  cover property (@(posedge clk) p_embedded_range) cover_hits++;

  // An earlier sibling endpoint resolves the sequence-or and cancels the later first_match
  // endpoint before its match item can execute.
  cover property (@(posedge clk)
      (cyc == 5) |->
      ((first_match(1'b1 ##2 (cyc == 7)), record_item(2)) or
       (1'b1 ##1 (cyc == 6), record_item(3)))) cover_hits++;

  // Distinct branches tied at the successful endpoint both execute their own match items, while
  // the enclosing cover property still has one Boolean outcome.
  cover property (@(posedge clk)
      (cyc == 8) |->
      ((first_match(1'b1 ##1 (cyc == 9)), record_item(4)) or
       (1'b1 ##1 (cyc == 9), record_item(5)))) cover_hits++;

  always #1 clk = !clk;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 12) begin
      `checkd(cover_hits, 3);
      `checkd(item_calls, 4);
      `checkd(item_log, 1345);
      `checkd(payload_calls, 1);
      `checkd(payload_value, 31);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
