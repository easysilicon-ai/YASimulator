// DESCRIPTION: Verilator: Four-state continuous-assignment delay semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  timeunit 1ns;
  timeprecision 1ps;

  logic source = 1'b0;
  wire logic delayed;

  assign #10ns delayed = source;

  initial begin
    // A delayed continuous-assignment net remains unknown until its first update arrives.
    assert (delayed === 1'bx);
    #11ns;
    assert (delayed === 1'b0);

    // The short X pulse is rejected atomically.  Delaying A and B planes independently would
    // expose a spurious known-one value at 21 ns.
    source = 1'bx;
    #5ns source = 1'b1;
    #6ns;
    assert (delayed === 1'b0);
    #5ns;
    assert (delayed === 1'b1);

    source = 1'bz;
    #11ns;
    assert (delayed === 1'bz);
    source = 1'bx;
    #11ns;
    assert (delayed === 1'bx);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
