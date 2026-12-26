// DESCRIPTION: Verilator: Four-state NBA ordering and shared clock/reset sensitivity
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 YAS contributors
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%b exp=%b\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module t;
  logic clk = 0;
  logic rst = 0;
  logic [7:0] data = '1;
  logic [7:0] sampled;
  bit send;
  string tag;
  typedef struct {
    int a;
    int b;
  } pair_t;
  pair_t values[2];

  // Each of the bit slices has the same two sensitivity items.
  for (genvar i = 0; i < 8; ++i) begin : g_bit
    always @(posedge clk or posedge rst) begin
      sampled[i] <= rst ? 1'b0 : data[i];
    end
  end

  always begin
    if (send) begin
      data <= 8'b10xz_zx01;
      tag <= "send";
    end
    @(posedge clk);
    data <= 'x;
    tag <= "idle";
    send = !send;
  end

  // A suspendable always can still write individual unpacked struct members.
  always begin
    @(posedge clk);
    values[0].a <= 11;
    values[1].b <= 22;
  end

  initial begin
    #1 rst = 1;
    #1;
    `checkh(sampled, 8'h00);
    rst = 0;
    #1 clk = 1;
    #1;
    `checkh(sampled, 8'hff);
    `checkh(data, 8'b10xz_zx01);
    `checkh(tag == "send", 1'b1);
    `checkh(values[0].a, 11);
    `checkh(values[1].b, 22);
    clk = 0;
    #1 clk = 1;
    #1;
    `checkh(sampled, 8'b10xz_zx01);
    `checkh(data, 8'hxx);
    `checkh(tag == "idle", 1'b1);
    rst = 1;
    #1;
    `checkh(sampled, 8'h00);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
