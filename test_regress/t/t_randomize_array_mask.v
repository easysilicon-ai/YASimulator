// DESCRIPTION: Verilator: Flattened free bits need random solver coordinates
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do begin \
  automatic int check_got = int'(gotv); \
  if (check_got !== (expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, check_got, (expv)); \
    `stop; \
  end \
end while (0);
// verilog_format: on

class FreeBits;
  rand bit data[128];
  constraint c { foreach (data[i]) data[i] inside {0, 1}; }
endclass

module t;
  FreeBits obj;
  int ones[128];
  int transitions[128];
  bit previous[128];
  int total;
  initial begin
    int randomize_result;
    obj = new;
    for (int trial = 0; trial < 512; ++trial) begin
      randomize_result = obj.randomize();
      `checkd(randomize_result, 1)
      foreach (obj.data[i]) begin
        ones[i] += int'(obj.data[i]);
        total += int'(obj.data[i]);
        if (trial != 0) transitions[i] += int'(obj.data[i] != previous[i]);
        previous[i] = obj.data[i];
      end
    end
    // Broad, deterministic-seed smoke bounds, not a claim of uniform sampling for
    // arbitrary constraints. Check every bit and cross-call transitions as well
    // as the aggregate so a fixed mask or a stuck subset cannot hide in the mean.
    foreach (ones[i]) begin
      `checkd((ones[i] < 160 || ones[i] > 352), 0)
      `checkd((transitions[i] < 160 || transitions[i] > 352), 0)
    end
    `checkd((total < 128*512*45/100 || total > 128*512*55/100), 0)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
