// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

// A dist inside an implication lowers to a soft weighted bucket chain; the
// bucket pick must stay a separate soft constraint so that (a) conflicting
// hard constraints relax it to plain membership instead of failing, and
// (b) the second solver pass of a size-constrained dynamic array does not
// see a freshly re-drawn pick conflicting with the pinned size.
class Tx;
  rand bit [1:0] burst;
  rand bit [7:0] len;
  rand bit [15:0] strb[$:256];

  constraint burst_c { burst == 1; }
  constraint len_c { (burst == 1) -> len dist {0:=2, 1:=2, 3:=2, 7:=2, 15:=2, 31:=2}; }
  constraint size_c { strb.size() == int'(len) + 1; }
  constraint ne_c { foreach (strb[i]) strb[i] != 0; }
endclass

module t;
  initial begin
    automatic Tx obj = new;
    automatic int seen[6] = '{default: 0};
    automatic int randomize_result;
    // Every call must succeed and keep strb.size() consistent with len,
    // regardless of the size drawn by the previous call
    repeat (100) begin
      randomize_result = obj.randomize();
      `checkh(randomize_result, 1)
      `checkh(obj.strb.size(), int'(obj.len) + 1)
      for (int i = 0; i < obj.strb.size(); i++) begin
        if (obj.strb[i] === 16'h0) begin
          $write("%%Error: strb[%0d] is zero\n", i);
          `stop;
        end
      end
      case (obj.len)
        0: seen[0]++;
        1: seen[1]++;
        3: seen[2]++;
        7: seen[3]++;
        15: seen[4]++;
        31: seen[5]++;
        default: begin
          $write("%%Error: len=%0d outside dist set\n", obj.len);
          `stop;
        end
      endcase
    end
    // Equal weights: every dist value should appear over 100 draws
    for (int i = 0; i < 6; i++) begin
      if (seen[i] == 0) begin
        $write("%%Error: dist value index %0d never drawn\n", i);
        `stop;
      end
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
