// DESCRIPTION: Verilator: Four-state streaming concatenation in assertions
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
// verilog_format: on

module t;
  bit clk = 0;
  logic [7:0] source;
  logic [7:0] stream_left_bit;
  logic [7:0] stream_left_pair;
  logic [7:0] stream_left_nibble;
  logic [7:0] stream_right;
  logic [7:0] stream_roundtrip;
  logic [64:0] wide_source;
  logic [64:0] wide_streamed;
  logic [64:0] wide_roundtrip;
  int immediate_hits = 0;
  int cover_hits = 0;

  always #1 clk = !clk;

  cover property (@(posedge clk)
      stream_left_bit === 8'bxz10_zx01
      && stream_left_pair === 8'bzx01_xz10
      && stream_left_nibble === 8'b01zx_10xz
      && stream_right === source
      && stream_roundtrip === source
      && wide_roundtrip === wide_source) cover_hits++;

  initial begin
    source = 8'b10xz_01zx;
    stream_left_bit = {<<1{source}};
    stream_left_pair = {<<2{source}};
    stream_left_nibble = {<<4{source}};
    stream_right = {>>{source}};
    stream_roundtrip = {<<4{stream_left_nibble}};

    wide_source = '0;
    wide_source[64:60] = 5'b1xz01;
    wide_source[3:0] = 4'bz10x;
    wide_streamed = {<<1{wide_source}};
    wide_roundtrip = {<<1{wide_streamed}};

    assert (stream_left_bit === 8'bxz10_zx01) immediate_hits++;
    else $error("one-bit streaming lost X/Z state");
    assert (stream_left_pair === 8'bzx01_xz10) immediate_hits++;
    else $error("two-bit streaming lost X/Z state");
    assert (stream_left_nibble === 8'b01zx_10xz) immediate_hits++;
    else $error("four-bit streaming lost X/Z state");
    assert (stream_right === source) immediate_hits++;
    else $error("right streaming lost X/Z state");
    assert (stream_roundtrip === source) immediate_hits++;
    else $error("streaming round trip lost X/Z state");
    assert (wide_roundtrip === wide_source) immediate_hits++;
    else $error("wide streaming round trip lost X/Z state");

    #2;
    `checkd(immediate_hits, 6);
    `checkd(cover_hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
