// DESCRIPTION: Verilator: Variable continuous-assignment delay with function inlining disabled
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ps / 1ps

module bridge;
  reg delay_enable;
  real delay_ps;
  logic source;
  wire delayed_a;
  wire delayed_b;

  assign #(delay_enable ? delay_ps * 1ps : 0) delayed_a = source;
  assign #(delay_enable ? delay_ps * 1ps : 0) delayed_b = source;

  initial begin
    delay_enable = 1;
    delay_ps = 3.0;
    source = 0;
    #1 source = 1;
    #4 if (delayed_a !== 1 || delayed_b !== 1) $stop;
  end
endmodule

module t;
  bridge bridge_a();
  bridge bridge_b();

  initial begin
    #6;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
