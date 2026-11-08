// DESCRIPTION: Verilator: Wide value-change events compare both packed rails.
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module wide_checker #(
    parameter int WIDTH = 65
)(
    output bit done
);
  timeunit 1ns;
  timeprecision 1ps;
  localparam int MID = WIDTH > 64 ? 64 : 0;
  logic [WIDTH-1:0] value = '0;
  logic [WIDTH-1:0] next_value;
  int static_count = 0;
  int dynamic_count_a = 0;
  int dynamic_count_b = 0;
  int step_id = 0;

  always @(value) static_count++;
  initial forever begin
    @(value);
    dynamic_count_a++;
  end
  initial forever begin
    @(value);
    dynamic_count_b++;
  end

  task automatic apply(input logic [WIDTH-1:0] incoming, input int delta);
    int before_static;
    int before_a;
    int before_b;
    before_static = static_count;
    before_a = dynamic_count_a;
    before_b = dynamic_count_b;
    value = incoming;
    #1;
    `checkd(static_count, before_static + delta);
    `checkd(dynamic_count_a, before_a + delta);
    `checkd(dynamic_count_b, before_b + delta);
    $display("CHECK width=%0d step=%0d delta=%0d", WIDTH, step_id, delta);
    step_id++;
  endtask

  initial begin
    done = 0;
    #1;
    next_value = '0;
    apply(next_value, 0);
    next_value[WIDTH-1] = 1'b1;
    apply(next_value, 1);
    apply(next_value, 0);
`ifndef TWO_STATE_CONTROL
    next_value[WIDTH-1] = 1'bx;
    apply(next_value, 1);
    next_value[WIDTH-1] = 1'bz;
    apply(next_value, 1);
    next_value[WIDTH-1] = 1'bx;
    apply(next_value, 1);
    next_value[WIDTH-1] = 1'b0;
    apply(next_value, 1);
    next_value = 'x;
    apply(next_value, 1);
    next_value = 'z;
    apply(next_value, 1);
    apply(next_value, 0);
`endif
    next_value = '0;
    apply(next_value, 1);
    next_value[0] = 1'b1;
    apply(next_value, 1);
    if (WIDTH > 64) begin
      next_value[MID] = 1'b1;
      apply(next_value, 1);
      apply(next_value, 0);
    end
    done = 1;
  end
endmodule

module packed_checker(output bit done);
  timeunit 1ns;
  timeprecision 1ps;
  typedef struct packed {
    logic valid;
    logic [511:0] payload;
  } packet_t;
  packet_t packet = '0;
  int changes = 0;
  int previous;
  always @(packet) changes++;
  initial begin
    done = 0;
    #1;
    previous = changes;
    packet.payload[511] = 1'b1;
    #1;
    `checkd(changes, previous + 1);
`ifndef TWO_STATE_CONTROL
    previous = changes;
    packet.valid = 1'bx;
    #1;
    `checkd(changes, previous + 1);
    previous = changes;
    packet.valid = 1'bz;
    #1;
    `checkd(changes, previous + 1);
`endif
    previous = changes;
    #1;
    `checkd(changes, previous);
    $display("CHECK packed=513 complete");
    done = 1;
  end
endmodule

module t;
  timeunit 1ns;
  timeprecision 1ps;
  logic [9:0] done;
  wide_checker #(1) a(done[0]);
  wide_checker #(32) b(done[1]);
  wide_checker #(33) c(done[2]);
  wide_checker #(64) d(done[3]);
  wide_checker #(65) e(done[4]);
  wide_checker #(127) f(done[5]);
  wide_checker #(128) g(done[6]);
  wide_checker #(513) h(done[7]);
  wide_checker #(160256) i(done[8]);
  packed_checker j(done[9]);
  initial begin
    wait (&done);
    $display("*-* All Finished *-*");
    $finish;
  end
  initial begin
    #100;
    $fatal(1, "Change-event test timed out");
  end
endmodule
