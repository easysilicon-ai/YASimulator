// DESCRIPTION: Verilator: Aliased class members written by module processes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

package alias_pkg;
  typedef struct packed {
    logic [6:0] tag;
    logic [12:0] checksum;
  } meta_t;

  class packet;
    logic [64:0] payload;
    int lane_value[3:1];
    meta_t meta;
    int sequence_number;
  endclass

  typedef packet packet_t;
endpackage

module writer(input logic clk, input int base);
  import alias_pkg::*;
  packet_t target;
  int step = 0;

  always @(posedge clk) begin
    if (target != null) begin
      step = step + 1;
      target.payload = {1'b1, 32'(base), 32'(step)};
      target.payload[15:8] = 8'ha5;
      target.meta.tag = 7'(base + step);
      target.meta.checksum = 13'(base ^ step);
      target.lane_value[2] = base + 3 * step;
      target.sequence_number = step;
    end
  end
endmodule

module partial_writer(input logic clk, input int base);
  import alias_pkg::*;
  packet_t target;
  int step = 0;

  always @(posedge clk) step = step + 1;

  always @(negedge clk)
    if (target != null) target.payload[15:8] = 8'(base ^ step);

  always @(negedge clk)
    if (target != null) target.meta.tag = 7'(base + step);

  always @(negedge clk)
    if (target != null) target.meta.checksum = 13'(base ^ step);

  always @(negedge clk)
    if (target != null) target.lane_value[2] = base + 3 * step;
endmodule

module t;
  import alias_pkg::*;
  logic clk = 0;
  packet first = new;
  packet_t second = new;
  packet observers[2];
  logic notified = 0;
  logic partial_notified = 0;
  logic partial_done = 0;
  packet partial_first = new;
  packet_t partial_second = new;
  packet partial_observers[2];
  partial_writer pa(clk, 100);
  partial_writer pb(clk, 200);
  writer a(clk, 100);
  writer b(clk, 200);

  always #5 clk = ~clk;

  initial begin
    #1;
    partial_first.payload = '0;
    partial_second.payload = '0;
    partial_observers[0] = partial_first;
    partial_observers[1] = partial_second;
    pa.target = partial_first;
    pb.target = partial_second;
    fork
      begin
        wait (partial_observers[1].lane_value[2] == 127);
        partial_notified = 1;
      end
    join_none
    for (int step = 1; step <= 9; step++) begin
      if (step == 5) begin
        pa.target = partial_second;
        pb.target = partial_first;
      end
      @(negedge clk);
      #1;
      for (int i = 0; i < 2; i++) begin
        int base;
        logic [64:0] reference_payload;
        base = ((i == 0) == (step < 5)) ? 100 : 200;
        reference_payload = '0;
        reference_payload[15:8] = 8'(base ^ step);
        `checkh(partial_observers[i].payload, reference_payload);
        `checkh(partial_observers[i].meta.tag, 7'(base + step));
        `checkh(partial_observers[i].meta.checksum, 13'(base ^ step));
        `checkd(partial_observers[i].lane_value[2], base + 3 * step);
      end
    end
    `checkd(partial_notified, 1'b1);
    partial_done = 1;
  end

  initial begin
    #1;
    observers[0] = first;
    observers[1] = second;
    a.target = first;
    b.target = second;
    fork
      begin
        wait (observers[1].sequence_number == 9);
        notified = 1;
        $display("STATE_NOTIFICATION time=%0t", $time);
      end
    join_none
    for (int step = 1; step <= 9; step++) begin
      if (step == 5) begin
        a.target = second;
        b.target = first;
      end
      @(posedge clk);
      #1;
      for (int i = 0; i < 2; i++) begin
        int base;
        logic [64:0] reference_payload;
        base = ((i == 0) == (step < 5)) ? 100 : 200;
        reference_payload = {1'b1, 32'(base), 32'(step)};
        reference_payload[15:8] = 8'ha5;
        `checkh(observers[i].payload, reference_payload);
        `checkh(observers[i].meta.tag, 7'(base + step));
        `checkh(observers[i].meta.checksum, 13'(base ^ step));
        `checkd(observers[i].lane_value[2], base + 3 * step);
        `checkd(observers[i].sequence_number, step);
      end
    end
    wait (partial_done);
    `checkd(notified, 1'b1);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
