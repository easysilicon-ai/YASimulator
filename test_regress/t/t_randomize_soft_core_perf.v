// DESCRIPTION: Verilator: Bounded solver queries when relaxing many compatible soft constraints
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026
// SPDX-License-Identifier: CC0-1.0

class SoftCorePerf;
  rand bit [7:0] a;
  rand bit [7:0] b;
  constraint hard_c { a < 8'd200; b < 8'd200; }
  constraint keep00 { soft b > 8'd0; }
  constraint keep01 { soft b > 8'd1; }
  constraint keep02 { soft b > 8'd2; }
  constraint keep03 { soft b > 8'd3; }
  constraint keep04 { soft b > 8'd4; }
  constraint keep05 { soft b > 8'd5; }
  constraint keep06 { soft b > 8'd6; }
  constraint keep07 { soft b > 8'd7; }
  constraint keep08 { soft b > 8'd8; }
  constraint keep09 { soft b > 8'd9; }
  constraint keep10 { soft b > 8'd10; }
  constraint keep11 { soft b > 8'd11; }
  constraint keep12 { soft b > 8'd12; }
  constraint keep13 { soft b > 8'd13; }
  constraint keep14 { soft b > 8'd14; }
  constraint keep15 { soft b > 8'd15; }
  constraint keep16 { soft b > 8'd16; }
  constraint keep17 { soft b > 8'd17; }
  constraint keep18 { soft b > 8'd18; }
  constraint keep19 { soft b > 8'd19; }
  constraint keep20 { soft b > 8'd20; }
  constraint keep21 { soft b > 8'd21; }
  constraint keep22 { soft b > 8'd22; }
  constraint keep23 { soft b > 8'd23; }
  constraint keep24 { soft b > 8'd24; }
  constraint keep25 { soft b > 8'd25; }
  constraint keep26 { soft b > 8'd26; }
  constraint keep27 { soft b > 8'd27; }
  constraint keep28 { soft b > 8'd28; }
  constraint keep29 { soft b > 8'd29; }
  constraint lose_c { soft a == 8'd30; }
  constraint win_c { soft a == 8'd80; }
endclass

module t;
  initial begin
    automatic SoftCorePerf obj = new;
    if (!bit'(obj.randomize())) $stop;
    if (obj.a != 8'd80 || obj.b <= 8'd29 || obj.b >= 8'd200) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
