// DESCRIPTION: Verilator: Four-state initial edges from lowered value/XZ rails
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps
module t;
  localparam bit [15:0] POS = 16'h220e, NEG = 16'h11d0, BOTH = 16'h33de;
  int pos_hits[8], neg_hits[8], both_hits[8];
  int checks;
  logic blocked = 1;
  bit enable = 0;
  int blocked_hits;
  always @(posedge blocked iff enable) #0.25 blocked_hits++;
  initial begin
    #2 enable = 1;
    #1 blocked = 0;
    #1 blocked = 1;
  end
  for (genvar g = 0; g < 8; g++) begin : lane
    localparam int WIDTH = g < 4 ? 1 : 129;
    logic [WIDTH-1:0] signal = (g % 4 == 0) ? '0 : (g % 4 == 1) ? '1 : (g % 4 == 2) ? 'x : 'z;
    always @(posedge signal) #0.25 pos_hits[g]++;
    always @(negedge signal) #0.25 neg_hits[g]++;
    always @(edge signal) #0.25 both_hits[g]++;
    initial begin
      #3 signal = '0;
      #1 signal = '1;
      #1 signal = 'x;
      #1 signal = 'z;
      #1 signal = '0;
      if (WIDTH > 1) begin
        #1 signal[WIDTH-1] = 1;
      end
    end
  end
  task automatic check(input string kind, input int lane_id, input int got, input int expected);
    if (got != expected) $fatal(1, "%s lane=%0d got=%0d expected=%0d", kind, lane_id, got, expected);
    checks++;
  endtask
  initial begin
    int state_id;
    int ep, en, eb;
    #1.5;
    for (int i = 0; i < 8; i++) begin
      state_id = i % 4;
      check("initial_pos", i, pos_hits[i], int'(state_id == 1));
      check("initial_neg", i, neg_hits[i], int'(state_id == 0));
      check("initial_both", i, both_hits[i], int'(state_id < 2));
    end
    check("initial_iff_blocked", 0, blocked_hits, 0);
    #7;
    for (int i = 0; i < 8; i++) begin
      state_id = i % 4;
      ep = int'(state_id == 1) + int'(POS[4*state_id]) + int'(POS[1]) + int'(POS[6]) + int'(POS[11]) + int'(POS[12]);
      en = int'(state_id == 0) + int'(NEG[4*state_id]) + int'(NEG[1]) + int'(NEG[6]) + int'(NEG[11]) + int'(NEG[12]);
      eb = int'(state_id < 2) + int'(BOTH[4*state_id]) + int'(BOTH[1]) + int'(BOTH[6]) + int'(BOTH[11]) + int'(BOTH[12]);
      check("later_pos", i, pos_hits[i], ep);
      check("later_neg", i, neg_hits[i], en);
      check("later_both", i, both_hits[i], eb);
    end
    check("later_iff_enabled", 0, blocked_hits, 1);
    $display("INITIAL_FOUR_STATE_EDGE_ORACLE_PASS checks=%0d widths=1,129 initial_states=0,1,X,Z", checks);
    $write("*-* All Finished *-*\n");
    $finish;
  end
  initial begin
    #20;
    $fatal(1, "Timeout");
  end
endmodule
