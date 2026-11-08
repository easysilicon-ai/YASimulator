// DESCRIPTION: Verilator: Four-state delayed task write updates a module port expression
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

module sink (
    input logic clk
);
  integer edges = 0;
  always @(posedge clk) ++edges;
endmodule

module bfm;
  logic source = 1'b1;
  logic cfg = 1'b0;
  logic [31:0] pending = 1;
  logic enable_next = 1'b0;
  logic enable = 1'b0;
  event release_pending;

  sink sink_i (.clk(source & enable));

  task update_enable;
    enable = enable_next;
  endtask

  always @(cfg) begin
    enable_next = cfg;
    wait (pending == 0);
    update_enable();
  end

  always @(release_pending) pending = 0;

  initial begin
    cfg = 1'b1;
    #1 -> release_pending;
  end
endmodule

module clock_follower;
  logic raw_clk = 1'b0;
  bit resolved_clk = 1'b0;

  sink sink_i (.clk(resolved_clk));

  task follow_clock;
    fork
      begin
        fork
          begin
            forever begin
              resolved_clk = raw_clk;
              @raw_clk;
            end
          end
          begin
            wait (0);
          end
        join
      end
      begin
        wait (0);
      end
    join_any
    disable fork;
  endtask

  initial follow_clock();
  initial forever #1 raw_clk = ~raw_clk;
endmodule

module t;
  bfm bfm_i ();
  clock_follower follower_i ();

  initial begin
    #1.1;
    if (bfm_i.sink_i.edges != 1) begin
      $display("%%Error: delayed task write did not update port expression, edges=%0d",
               bfm_i.sink_i.edges);
      $stop;
    end
    #4.4;
    if (follower_i.sink_i.edges != 3) begin
      $display("%%Error: suspendable task write did not update port expression, edges=%0d",
               follower_i.sink_i.edges);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
