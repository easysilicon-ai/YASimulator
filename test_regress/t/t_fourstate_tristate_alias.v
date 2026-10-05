// DESCRIPTION: Verilator: Four-state resolution across hierarchical net aliases
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface clock_driver_if(inout wire logic clk);
  bit drive_clk = 1'b0;
  logic o_clk = 1'b0;

  assign clk = drive_clk ? o_clk : 1'bz;
endinterface

interface clock_mux_if(input logic clk);
  bit is_async = 1'b0;
  wire logic async_clk;
  clock_driver_if driver_if(async_clk);

  assign async_clk = is_async ? 1'bz : clk;
endinterface

module t;
  logic clk = 1'b0;
  clock_mux_if intf(clk);

  initial begin
    #1ns;
    assert (intf.async_clk === 1'b0);
    clk = 1'b1;
    #1ns;
    assert (intf.async_clk === 1'b1);

    intf.is_async = 1'b1;
    intf.driver_if.drive_clk = 1'b1;
    intf.driver_if.o_clk = 1'b0;
    #1ns;
    assert (intf.async_clk === 1'b0);
    intf.driver_if.o_clk = 1'b1;
    #1ns;
    assert (intf.async_clk === 1'b1);

    intf.driver_if.drive_clk = 1'b0;
    #1ns;
    assert (intf.async_clk === 1'bz);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
