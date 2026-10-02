// DESCRIPTION: Verilator: Four-state dynamic writes to packed struct members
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

typedef struct {
  bit [256:0] data;
} packet_t;

module t;
  logic [3:0] index;

  task automatic sample(output packet_t packet, input bit value);
    packet.data[index] = value;
  endtask

  task automatic update(ref packet_t packet, input bit value);
    packet.data[index] = value;
  endtask

  initial begin
    packet_t packet;
    packet.data = '0;
    index = 4'd3;
    sample(packet, 1'b1);
    `checkh(packet.data[3], 1'b1);

    index = 4'bx;
    sample(packet, 1'b0);
    // An output argument starts with its default value; the X-indexed write is ignored.
    `checkh(packet.data, '0);

    packet.data = 257'h8;
    update(packet, 1'b0);
    // A ref argument retains its prior value when the X-indexed write is ignored.
    `checkh(packet.data[3], 1'b1);
    `checkh(packet.data, 257'h8);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
