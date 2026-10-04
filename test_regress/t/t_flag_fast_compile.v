// DESCRIPTION: Verilator: --fast-compile option test
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module sub (
    input logic [15:0] in,
    output logic [15:0] out
);
  assign out = in;
endmodule

module t (
    input clk
);
  integer cyc = 1;
  logic [15:0] m_din;
  logic [15:0] sub_out;
  logic [15:0] v1;
  logic [15:0] v2;
  logic [15:0] v3;
  integer nosplit;

  sub u_sub (
      .in(v3),
      .out(sub_out)
  );

  always @(posedge clk) begin
    $write(" values %x %x %x %x\n", v1, v2, v3, sub_out);
    nosplit = cyc;
    if (nosplit > 2) begin
      v1 <= 16'h0;
      v1 <= m_din;
      if (m_din == 16'h0) begin
        v2 <= v1;
        v3 <= v2;
      end
      // A second multi-statement nested block exercises reuse of temporary reorder vertices.
      // Repeated references also ensure --fast-compile avoids duplicate dependency edges.
      if (m_din != 16'hffff) begin
        v2 <= (v1 ^ v1) | v1;
        v3 <= (v2 & v2) | v2;
      end
    end
  end

  always @(posedge clk) begin
    cyc <= cyc + 1;
    if (cyc == 7) begin
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
