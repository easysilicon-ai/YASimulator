// DESCRIPTION: Verilator: Four-state output connected to an unread two-state variable
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got='h%0x exp='h%0x\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module producer (
  output logic unread_o,
  output logic known_o,
  output logic unknown_o
);
  assign unread_o = 1'b1;
  assign known_o = 1'b1;
  assign unknown_o = 1'bx;
endmodule

module t;
  bit unread;
  bit known;
  bit unknown;

  producer dut (
    .unread_o(unread),
    .known_o(known),
    .unknown_o(unknown)
  );

  initial begin
    #1;
    `checkh(known, 1'b1);
    `checkh(unknown, 1'b0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
