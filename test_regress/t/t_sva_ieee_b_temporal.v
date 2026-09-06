// DESCRIPTION: Verilator: IEEE 1800 SVA temporal-property matrix B tests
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

module t (
    input clk
);
  int cyc = 0;
  int pass117 = 0;
  int fail117 = 0;
  int pass118 = 0;
  int fail118 = 0;
  int pass120 = 0;
  int fail120 = 0;
  int pass121 = 0;
  int fail121 = 0;
  int pass122 = 0;
  int hit128 = 0;
  int hit131 = 0;

  property prop_sva131_seq(sequence actual_seq);
    actual_seq;
  endproperty

  property prop_sva131_prop(property actual_prop);
    actual_prop;
  endproperty

  // SVA-115: Weak nexttime has no failure when its alignment tick is absent.
  assert property (@(posedge clk) (cyc == 17) |-> nexttime [5] 1'b0)
  else $display("SVA115_BAD");

  // SVA-116: Strong nexttime fails once when its alignment tick is absent.
  assert property (@(posedge clk) (cyc == 17) |-> s_nexttime [5] 1'b0)
  else $display("SVA116_FAIL");

  // SVA-117: Fixed nexttime counts cover lower/upper offsets and one miss.
  a_sva117_l: assert property (@(posedge clk)
                              (cyc == 1) |-> nexttime [1] (cyc == 2))
    pass117++;
  else $error("SVA-117 lower endpoint failed");
  a_sva117_u: assert property (@(posedge clk)
                              (cyc == 1) |-> nexttime [3] (cyc == 4))
    pass117++;
  else $error("SVA-117 upper endpoint failed");
  a_sva117_m: assert property (@(posedge clk)
                              (cyc == 1) |-> nexttime [2] 1'b0)
  else fail117++;

  // SVA-118: Bounded always passes once and detects one internal false sample.
  a_sva118_p: assert property (@(posedge clk)
                              (cyc == 2) |-> always [1:3] (cyc inside {[3:5]}))
    pass118++;
  else $error("SVA-118 bounded always pass failed");
  a_sva118_f: assert property (@(posedge clk)
                              (cyc == 2) |-> always [1:3] (cyc != 4))
  else fail118++;

  // SVA-119: Weak always remains pending silently; strong always reports at EOS.
  assert property (@(posedge clk) (cyc == 17) |-> always [2:5] 1'b1)
  else $display("SVA119_WEAK_BAD");
  assert property (@(posedge clk) (cyc == 17) |-> s_always [2:5] 1'b1)
  else $display("SVA119_STRONG_FAIL");

  // SVA-120: Exercise until and until_with weak/strong endpoint rules.
  a_sva120_u: assert property (@(posedge clk)
                              (cyc == 6) |-> ((cyc < 9) until (cyc == 9)))
    pass120++;
  else $error("SVA-120 until failed");
  a_sva120_uw: assert property (@(posedge clk)
                               (cyc == 6) |-> ((cyc <= 9) until_with (cyc == 9)))
    pass120++;
  else $error("SVA-120 until_with failed");
  a_sva120_su: assert property (@(posedge clk)
                               (cyc == 6) |-> ((cyc < 9) s_until (cyc == 9)))
    pass120++;
  else fail120++;
  a_sva120_suw: assert property (@(posedge clk)
                                (cyc == 6) |-> ((cyc <= 9) s_until_with (cyc == 9)))
    pass120++;
  else fail120++;

  // SVA-121: Finite eventually hits both boundaries and exhausts one window.
  a_sva121_l: assert property (@(posedge clk)
                              (cyc == 10) |-> eventually [1:3] (cyc == 11))
    pass121++;
  else $error("SVA-121 lower endpoint failed");
  a_sva121_u: assert property (@(posedge clk)
                              (cyc == 10) |-> eventually [1:3] (cyc == 13))
    pass121++;
  else $error("SVA-121 upper endpoint failed");
  a_sva121_m: assert property (@(posedge clk)
                              (cyc == 10) |-> eventually [1:2] 1'b0)
  else fail121++;

  // SVA-122: Two unbounded strong-eventually attempts complete independently.
  a_sva122_a: assert property (@(posedge clk)
                              (cyc == 11) |-> s_eventually (cyc == 13))
    pass122++;
  else $error("SVA-122 first attempt failed");
  a_sva122_b: assert property (@(posedge clk)
                              (cyc == 14) |-> s_eventually (cyc == 16))
    pass122++;
  else $error("SVA-122 second attempt failed");

  // SVA-123: Weak pending eventually succeeds; strong pending eventually fails at EOS.
  assert property (@(posedge clk) (cyc == 17) |-> eventually [2:5] 1'b0)
    $display("SVA123_WEAK_EOS");
  else $display("SVA123_WEAK_BAD");
  assert property (@(posedge clk) (cyc == 17) |-> s_eventually [2:5] 1'b0)
  else $display("SVA123_STRONG_FAIL");

  // SVA-127: Weak sequence wrapper permits an unfinished sequence at EOS.
  assert property (@(posedge clk) weak (1'b1 ##5 1'b1))
  else $display("SVA127_BAD");

  // SVA-128: Property case selects explicit items and default.
  a_sva128: assert property (@(posedge clk)
                            case (cyc)
                              3: 1'b1;
                              4: 1'b1;
                              default: 1'b1;
                            endcase)
  else $error("SVA-128 property case failed");
  always @(posedge clk) hit128++;

  // SVA-131: Integral, sequence, and property-typed formals compose.
  sequence seq_sva131(int n);
    cyc == n ##1 cyc == n + 1;
  endsequence
  c_sva131: cover property (@(posedge clk)
                           prop_sva131_prop(prop_sva131_seq(seq_sva131(15))))
    hit131++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 19) begin
      if (pass117 < 2) `stop;
      `checkd(fail117, 1);
      if (pass118 < 1) `stop;
      `checkd(fail118, 1);
      if (pass120 < 4) `stop;
      `checkd(fail120, 0);
      if (pass121 < 2) `stop;
      `checkd(fail121, 1);
      if (pass122 < 2) `stop;
      `checkd(hit128, 19);
      `checkd(hit131, 1);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
