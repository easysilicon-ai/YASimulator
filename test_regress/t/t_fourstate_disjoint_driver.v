// DESCRIPTION: Verilator: Compact resolution of disjoint four-state packed-select drivers
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [31:0] source[16];
  wire [511:0] combined;
  wire [3:0] overlapping;
  triand [7:0] mixed_strength;

  for (genvar i = 0; i < 16; ++i) begin : gen_drivers
    assign combined[i * 32 +: 32] = source[i];
  end

  // Keep an overlapping pair in the same test to prove that only truly disjoint ranges use the
  // compact path. Bit 2 is driven to both zero and one and must resolve to X.
  assign overlapping[2:1] = 2'b01;
  assign overlapping[3:2] = 2'b11;

  // Strength is irrelevant when exactly one driver is active at each bit.
  assign (weak0, weak1) mixed_strength[3:0] = 4'b10xz;
  assign (strong0, strong1) mixed_strength[7:4] = 4'b01zx;

  initial begin
    for (int i = 0; i < 16; ++i) begin
      source[i] = 32'(i * 32'h1020_4081);
    end
    source[3] = 32'h10xz_01z0;
    source[11] = 32'hz1x0_0101;
    #1;
    for (int i = 0; i < 16; ++i) begin
      if (combined[i * 32 +: 32] !== source[i]) begin
        $display("%%Error: slice %0d got=%h expected=%h", i,
                 combined[i * 32 +: 32], source[i]);
        $stop;
      end
    end
    if (overlapping !== 4'b1x1z) begin
      $display("%%Error: overlapping got=%b expected=1x1z", overlapping);
      $stop;
    end
    if (mixed_strength !== 8'b01zx_10xz) begin
      $display("%%Error: mixed_strength got=%b expected=01zx10xz", mixed_strength);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
