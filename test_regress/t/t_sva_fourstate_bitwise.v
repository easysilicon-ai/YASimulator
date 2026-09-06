// DESCRIPTION: Verilator: Four-state bitwise truth tables and nested vectors
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%p exp=%p\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  logic a1;
  logic b1;
  logic out_and1;
  logic out_or1;
  logic out_xor1;
  logic out_not1;

  logic [6:0] a7;
  logic [6:0] b7;
  logic [6:0] c7;
  logic [6:0] out_nested7;
  logic [30:0] a31;
  logic [30:0] b31;
  logic [30:0] c31;
  logic [30:0] out_nested31;
  logic [31:0] a32;
  logic [31:0] b32;
  logic [31:0] c32;
  logic [31:0] out_nested32;

  always_comb begin
    out_and1 = a1 & b1;
    out_or1 = a1 | b1;
    out_xor1 = a1 ^ b1;
    out_not1 = ~a1;
    out_nested7 = ~(a7 & b7) ^ (b7 | ~c7);
    out_nested31 = ~(a31 & b31) ^ (b31 | ~c31);
    out_nested32 = ~(a32 & b32) ^ (b32 | ~c32);
  end

  function automatic logic state(input int index);
    case (index)
      0: return 1'b0;
      1: return 1'b1;
      2: return 1'bx;
      default: return 1'bz;
    endcase
  endfunction

  function automatic logic ref_and(input logic lhs, input logic rhs);
    if ((lhs === 1'b0) || (rhs === 1'b0)) return 1'b0;
    if ((lhs === 1'b1) && (rhs === 1'b1)) return 1'b1;
    return 1'bx;
  endfunction

  function automatic logic ref_or(input logic lhs, input logic rhs);
    if ((lhs === 1'b1) || (rhs === 1'b1)) return 1'b1;
    if ((lhs === 1'b0) && (rhs === 1'b0)) return 1'b0;
    return 1'bx;
  endfunction

  function automatic logic ref_xor(input logic lhs, input logic rhs);
    if (((lhs !== 1'b0) && (lhs !== 1'b1))
        || ((rhs !== 1'b0) && (rhs !== 1'b1))) return 1'bx;
    if (lhs === rhs) return 1'b0;
    return 1'b1;
  endfunction

  function automatic logic ref_not(input logic value);
    if (value === 1'b0) return 1'b1;
    if (value === 1'b1) return 1'b0;
    return 1'bx;
  endfunction

  function automatic logic ref_nested(input logic lhs, input logic rhs, input logic third);
    return ref_xor(ref_not(ref_and(lhs, rhs)), ref_or(rhs, ref_not(third)));
  endfunction

  function automatic logic [31:0] ref_nested_vec(
      input logic [31:0] lhs, input logic [31:0] rhs, input logic [31:0] third);
    logic [31:0] result;
    for (int bitno = 0; bitno < 32; ++bitno) begin
      result[bitno] = ref_nested(lhs[bitno], rhs[bitno], third[bitno]);
    end
    return result;
  endfunction

  initial begin
    for (int lhs = 0; lhs < 4; ++lhs) begin
      for (int rhs = 0; rhs < 4; ++rhs) begin
        a1 = state(lhs);
        b1 = state(rhs);
        #1;
        `checkh(out_and1, ref_and(a1, b1));
        `checkh(out_or1, ref_or(a1, b1));
        `checkh(out_xor1, ref_xor(a1, b1));
      end
      `checkh(out_not1, ref_not(a1));
    end

    a7 = 7'b10xz_01z;
    b7 = 7'bx110_z01;
    c7 = 7'b0zx1_10x;
    a31 = 31'b10xz_01zx_110z_x001_10xz_01zx_110;
    b31 = 31'bx110_z010_0xz1_101z_x110_z010_0xz;
    c31 = 31'b0zx1_10xz_01zx_110z_0zx1_10xz_01z;
    a32 = 32'b10xz_01zx_110z_x001_10xz_01zx_110z_x001;
    b32 = 32'bx110_z010_0xz1_101z_x110_z010_0xz1_101z;
    c32 = 32'b0zx1_10xz_01zx_110z_0zx1_10xz_01zx_110z;
    #1;
    `checkh(out_nested7, ref_nested_vec({25'b0, a7}, {25'b0, b7}, {25'b0, c7})[6:0]);
    `checkh(out_nested31, ref_nested_vec({1'b0, a31}, {1'b0, b31}, {1'b0, c31})[30:0]);
    `checkh(out_nested32, ref_nested_vec(a32, b32, c32));

    // Change all operands after the first evaluation so the test cannot be constant-folded.
    a7 = 7'bzx10_x01;
    b7 = 7'b01xz_1z0;
    c7 = 7'bx1z0_01x;
    a31 = 31'bzx10_x010_1xz0_01zx_zx10_x010_1xz;
    b31 = 31'b01xz_1z00_zx10_x010_01xz_1z00_zx1;
    c31 = 31'bx1z0_01xz_1z00_zx10_x1z0_01xz_1z0;
    a32 = 32'bzx10_x010_1xz0_01zx_zx10_x010_1xz0_01zx;
    b32 = 32'b01xz_1z00_zx10_x010_01xz_1z00_zx10_x010;
    c32 = 32'bx1z0_01xz_1z00_zx10_x1z0_01xz_1z00_zx10;
    #1;
    `checkh(out_nested7, ref_nested_vec({25'b0, a7}, {25'b0, b7}, {25'b0, c7})[6:0]);
    `checkh(out_nested31, ref_nested_vec({1'b0, a31}, {1'b0, b31}, {1'b0, c31})[30:0]);
    `checkh(out_nested32, ref_nested_vec(a32, b32, c32));

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
