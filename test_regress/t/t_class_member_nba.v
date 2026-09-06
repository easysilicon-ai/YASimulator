// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class Cls;
  int value;

  task schedule(int next_value);
    value <= next_value;
  endtask
endclass

module t;
  Cls a;
  Cls b;

  initial begin
    a = new;
    b = new;
    a.value = 11;
    b.value = 22;

    a.schedule(101);
    b.schedule(202);
    if (a.value != 11) $stop;
    if (b.value != 22) $stop;

    #1;
    if (a.value != 101) $stop;
    if (b.value != 202) $stop;

    a.value <= 303;
    b.value <= 404;
    if (a.value != 101) $stop;
    if (b.value != 202) $stop;

    #1;
    if (a.value != 303) $stop;
    if (b.value != 404) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
