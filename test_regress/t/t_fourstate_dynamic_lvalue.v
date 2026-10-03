// DESCRIPTION: Verilator: Four-state dynamic lvalue selections
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got='h%0x exp='h%0x\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  logic [7:0] packed_value;
  logic [3:0] unpacked_value[4];
  logic [2:0] packed_index;
  logic [2:0] unpacked_index;
  logic [2:0] negate_input;
  logic [2:0] negate_output;
  logic [383:0] wide_value;
  logic [31:0] wide_index;
  wire [5:0] wide_result = wide_value[wide_index +: 6];
  logic [5:0] concat_words[64];
  wire [383:0] concat_value = {
    concat_words[63], concat_words[62], concat_words[61], concat_words[60],
    concat_words[59], concat_words[58], concat_words[57], concat_words[56],
    concat_words[55], concat_words[54], concat_words[53], concat_words[52],
    concat_words[51], concat_words[50], concat_words[49], concat_words[48],
    concat_words[47], concat_words[46], concat_words[45], concat_words[44],
    concat_words[43], concat_words[42], concat_words[41], concat_words[40],
    concat_words[39], concat_words[38], concat_words[37], concat_words[36],
    concat_words[35], concat_words[34], concat_words[33], concat_words[32],
    concat_words[31], concat_words[30], concat_words[29], concat_words[28],
    concat_words[27], concat_words[26], concat_words[25], concat_words[24],
    concat_words[23], concat_words[22], concat_words[21], concat_words[20],
    concat_words[19], concat_words[18], concat_words[17], concat_words[16],
    concat_words[15], concat_words[14], concat_words[13], concat_words[12],
    concat_words[11], concat_words[10], concat_words[9],  concat_words[8],
    concat_words[7],  concat_words[6],  concat_words[5],  concat_words[4],
    concat_words[3],  concat_words[2],  concat_words[1],  concat_words[0]
  };
  wire [5:0] concat_result = concat_value[6 * wide_index +: 6];
  wire concat_unknown = $isunknown(concat_value[6 * wide_index +: 6]);
  typedef struct packed {
    logic [3:0] payload;
    logic       valid;
    bit         seen;
  } entry_t;
  entry_t entries[4];

  initial begin
    packed_value = '0;
    packed_index = 1;
    packed_value[packed_index + 1 +: 3] = 3'bx1z;
    `checkh(packed_value, 8'b000x_1z00);

    unpacked_value[0] = '0;
    unpacked_value[1] = '0;
    unpacked_value[2] = '0;
    unpacked_value[3] = '0;
    unpacked_index = 1;
    unpacked_value[unpacked_index + 1] = 4'bx01z;
    `checkh(unpacked_value[2], 4'bx01z);

    packed_index = 'x;
    packed_value[packed_index + 1 +: 3] = 3'b111;
    `checkh(packed_value, 8'b000x_1z00);

    unpacked_index = 'x;
    unpacked_value[unpacked_index + 1] = 4'b1111;
    `checkh(unpacked_value[2], 4'bx01z);

    wide_value = '0;
    wide_value[10 +: 6] = 6'b10xz01;
    for (int i = 0; i < 64; ++i) concat_words[i] = i[5:0];
    wide_index = 10;
    #1;
    `checkh(wide_result, 6'b10xz01);
    `checkh(concat_result, 6'd10);
    `checkd(concat_unknown, 1'b0);

    // An invalid four-state packed-select index must not reach the generated C++ array access.
    // The read returns X, including when the value plane of an X index is a huge unsigned value.
    wide_index = 'x;
    #1;
    `checkh(wide_result, 6'bxxxxxx);
    `checkh(concat_result, 6'bxxxxxx);
    `checkd(concat_unknown, 1'b1);
    wide_index = 32'd500;
    #1;
    `checkh(wide_result, 6'bxxxxxx);
    `checkh(concat_result, 6'bxxxxxx);
    `checkd(concat_unknown, 1'b1);

    entries[0] = '0;
    entries[1] = '0;
    entries[2] = '0;
    entries[3] = '0;
    unpacked_index = 1;
    entries[unpacked_index + 1].payload = 4'b1x0z;
    entries[unpacked_index + 1].valid = 1'b1;
    entries[unpacked_index + 1].seen = 1'b1;
    `checkh(entries[2].payload, 4'b1x0z);
    `checkd(entries[2].valid, 1'b1);
    `checkd(entries[2].seen, 1'b1);

    // A bit field in a split packed struct remains two-state on assignment.
    entries[unpacked_index + 1].seen = 1'bx;
    `checkd(entries[2].seen, 1'b0);
    entries[unpacked_index + 1].seen = 1'b1;

    unpacked_index = 'x;
    entries[unpacked_index + 1].payload = 4'b0000;
    entries[unpacked_index + 1].valid = 1'b0;
    entries[unpacked_index + 1].seen = 1'b0;
    `checkh(entries[2].payload, 4'b1x0z);
    `checkd(entries[2].valid, 1'b1);
    `checkd(entries[2].seen, 1'b1);

    negate_input = 3'b001;
    negate_output = -negate_input;
    `checkh(negate_output, 3'b111);
    negate_input = 3'b0x1;
    negate_output = -negate_input;
    `checkh(negate_output, 3'bxxx);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
