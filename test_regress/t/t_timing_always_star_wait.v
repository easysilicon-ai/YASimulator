// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ps/1fs

module t;
   logic enable = 1'b0;
   logic release_wait = 1'b0;
   logic result;
   logic waiting;
   logic delayed_source = 1'b0;
   logic delayed_result;
   event delayed_ran;
   int delayed_runs = 0;

   always @(*) begin
      waiting = 1'b0;
      if (enable) begin
         waiting = 1'b1;
         wait (release_wait);
         waiting = 1'b0;
      end
      result = ~enable;
   end

   always @(*) begin
      #1fs;
      delayed_result = delayed_source;
      ->delayed_ran;
   end

   always @(delayed_ran) ++delayed_runs;

   initial begin
      #1;
      if (waiting !== 1'b0 || result !== 1'b1) $stop;
      if (delayed_result !== 1'b0 || delayed_runs != 1) $stop;
      enable = 1'b1;
      delayed_source = 1'b1;
      #1;
      if (waiting !== 1'b1 || result !== 1'b1) $stop;
      if (delayed_result !== 1'b1 || delayed_runs != 2) $stop;
      release_wait = 1'b1;
      #1;
      if (waiting !== 1'b0 || result !== 1'b0) $stop;
      enable = 1'b0;
      #1;
      if (waiting !== 1'b0 || result !== 1'b1) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
   end
endmodule
