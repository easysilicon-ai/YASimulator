// DESCRIPTION: Verilator: Four-state constrained random enum values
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

typedef enum logic [2:0] {
  STATE_ZERO = 3'b000,
  STATE_ONE = 3'b001,
  STATE_THREE = 3'b011,
  STATE_SEVEN = 3'b111
} state_e;

class transaction;
  rand state_e state;
endclass

module t;
  initial begin
    transaction item;
    state_e unknown_state;
    bit [7:0] seen;

    item = new;
    seen = '0;
    unknown_state = state_e'(3'bx1z);
    `checkh($isunknown(unknown_state), 1'b1);
    `checkh(unknown_state === state_e'(3'bx1z), 1'b1);

    repeat (64) begin
      if (item.randomize() == 0) begin
        $write("%%Error: randomize failed\n");
        `stop;
      end
      if (!(item.state inside {STATE_ZERO, STATE_ONE, STATE_THREE, STATE_SEVEN})) begin
        $write("%%Error: random enum value 'h%0x\n", item.state);
        `stop;
      end
      seen[item.state] = 1'b1;
    end
    `checkh(seen, 8'b10001011);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
