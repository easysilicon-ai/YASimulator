// DESCRIPTION: Verilator: Shared enum lookup tables across library specializations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  initial begin
    enum_library::Tables#(int) dense_a;
    enum_library::Tables#(byte) dense_b;
    enum_library::Tables#(int, 17, 65537) sparse_a;
    enum_library::Tables#(byte, 17, 65537) sparse_b;
    enum_library::Tables#(int, 69, 69'h10000000000000000) wide_a;
    enum_library::Tables#(byte, 69, 69'h10000000000000000) wide_b;
    dense_a = new;
    dense_b = new;
    sparse_a = new;
    sparse_b = new;
    wide_a = new;
    wide_b = new;
    for (int step = 0; step < 12; ++step) begin
      #1;
      dense_a.check(step);
      dense_b.check(step);
      sparse_a.check(step);
      sparse_b.check(step);
      wide_a.check(step);
      wide_b.check(step);
    end
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
