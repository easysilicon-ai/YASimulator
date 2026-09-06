// DESCRIPTION: Verilator: property implies and iff with eventually and until operands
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
  bit cancel = 0;
  bit one = 1;
  bit zero = 0;

  int iff_pass_pass = 0;
  int iff_fail_fail = 0;
  int iff_unequal = 0;
  int implies_fail_fail = 0;
  int implies_immediate = 0;
  int not_iff = 0;
  int until_implies_pass = 0;
  int until_implies_fail = 0;
  int until_iff_fail = 0;
  int variant_pass = 0;
  int overlap_pass = 0;
  int overlap_fail = 0;
  int disabled_pass = 0;
  int disabled_fail = 0;
  int nested_pass = 0;
  int nested_fail = 0;

  always #5 clk = !clk;

  initial $assertvacuousoff;

  task automatic arm_iff_pass_pass;
    assert property (@(posedge clk)
                     (s_eventually [1:2] one) iff (s_eventually [1:2] one))
      iff_pass_pass++;
    else $error("pass/pass iff failed");
  endtask

  task automatic arm_iff_fail_fail;
    assert property (@(posedge clk)
                     (s_eventually [1:2] zero) iff (s_eventually [1:2] zero))
      iff_fail_fail++;
    else $error("fail/fail iff failed");
  endtask

  task automatic arm_iff_unequal;
    assert property (@(posedge clk)
                     (s_eventually [1:2] one) iff (s_eventually [1:2] zero))
    else iff_unequal++;
  endtask

  task automatic arm_implies_fail_fail;
    assert property (@(posedge clk)
                     (s_eventually [1:2] zero) implies (s_eventually [1:2] zero))
      implies_fail_fail++;
    else $error("false implies false failed");
  endtask

  task automatic arm_implies_immediate;
    assert property (@(posedge clk)
                     zero implies (s_eventually [1:2] zero))
      implies_immediate++;
    else $error("immediate false implies liveness failed");
  endtask

  task automatic arm_not_iff;
    assert property (@(posedge clk)
                     not ((s_eventually [1:2] one) iff
                          (s_eventually [1:2] zero)))
      not_iff++;
    else $error("negated liveness iff failed");
  endtask

  task automatic arm_until;
    assert property (@(posedge clk)
                     (zero s_until zero) implies (one s_until one))
      until_implies_pass++;
    else $error("false until implies true until failed");
    assert property (@(posedge clk)
                     (one s_until one) implies (zero s_until zero))
    else until_implies_fail++;
    assert property (@(posedge clk)
                     (one s_until one) iff (zero s_until zero))
    else until_iff_fail++;
  endtask

  task automatic arm_variants;
    assert property (@(posedge clk)
                     (eventually [1:2] zero) iff (eventually [1:2] zero))
      variant_pass++;
    else $error("weak bounded eventually iff failed");
    assert property (@(posedge clk)
                     (one until_with one) iff (one s_until_with one))
      variant_pass++;
    else $error("until_with pass/pass iff failed");
    assert property (@(posedge clk)
                     (zero until_with zero) iff (zero s_until_with zero))
      variant_pass++;
    else $error("until_with fail/fail iff failed");
  endtask

  // Re-entering one source location must retain independent automatic inputs and records.
  task automatic arm_overlap(input bit left_value, input bit right_value);
    assert property (@(posedge clk)
                     (s_eventually [1:2] left_value) iff
                     (s_eventually [1:2] right_value))
      overlap_pass++;
    else overlap_fail++;
  endtask

  task automatic arm_disabled;
    assert property (@(posedge clk) disable iff (cancel)
                     (s_eventually [2:3] zero) iff
                     (s_eventually [2:3] zero))
      disabled_pass++;
    else disabled_fail++;
  endtask

  task automatic arm_nested;
    assert property (@(posedge clk)
                     ((s_eventually [1:2] one) or
                      (s_eventually [1:2] zero)) and
                     (s_eventually [1:2] one))
      nested_pass++;
    else nested_fail++;
    assert property (@(posedge clk)
                     (s_eventually [1:2] zero) or
                     ((s_eventually [1:2] one) and
                      (s_eventually [1:2] one)))
      nested_pass++;
    else nested_fail++;
    assert property (@(posedge clk)
                     ((s_eventually [1:2] zero) and
                      (s_eventually [1:2] one)) or
                     (s_eventually [1:2] zero))
      nested_pass++;
    else nested_fail++;
    assert property (@(posedge clk)
                     (s_eventually [1:2] one) and
                     not ((s_eventually [1:2] one) or
                          (s_eventually [1:2] zero)))
      nested_pass++;
    else nested_fail++;
    assert property (@(posedge clk)
                     ((s_eventually [1:2] zero) implies
                      (s_eventually [1:2] zero)) iff
                     ((s_eventually [1:2] one) and
                      (s_eventually [1:2] one)))
      nested_pass++;
    else nested_fail++;
    assert property (@(posedge clk)
                     (s_eventually [1:2] one) implies
                     ((s_eventually [1:2] one) iff
                      (s_eventually [1:2] zero)))
      nested_pass++;
    else nested_fail++;
  endtask

  task automatic arm_nested_eos;
    assert property (@(posedge clk)
                     ((s_eventually zero) or (one s_until zero)) and
                     (eventually [0:$] zero))
      $display("EOS_NESTED_AND_FAIL_BAD");
    else $display("EOS_NESTED_AND_FAIL");
    assert property (@(posedge clk)
                     (s_eventually zero) or
                     ((one s_until zero) and (eventually [0:$] zero)))
      $display("EOS_NESTED_OR_FAIL_BAD");
    else $display("EOS_NESTED_OR_FAIL");
    assert property (@(posedge clk)
                     (eventually [0:$] zero) or
                     ((s_eventually zero) and (one s_until zero)))
      $display("EOS_NESTED_OR_PASS");
    else $display("EOS_NESTED_OR_PASS_BAD");
    assert property (@(posedge clk)
                     (s_eventually zero) or
                     not ((one s_until zero) or (eventually [0:$] zero)))
      $display("EOS_NESTED_NOT_BAD");
    else $display("EOS_NESTED_NOT_FAIL");
    assert property (@(posedge clk)
                     ((s_eventually zero) implies (one s_until zero)) iff
                     (eventually [0:$] zero))
      $display("EOS_NESTED_IFF_PASS");
    else $display("EOS_NESTED_IFF_PASS_BAD");
    assert property (@(posedge clk)
                     (s_eventually zero) implies
                     ((eventually [0:$] zero) iff (one s_until zero)))
      $display("EOS_NESTED_IMPLIES_PASS");
    else $display("EOS_NESTED_IMPLIES_PASS_BAD");
  endtask

  // These five unfinished attempts prove that EOS uses each root record's two operand roles.
  task automatic arm_eos_strong_iff_strong;
    assert property (@(posedge clk)
                     (s_eventually zero) iff (s_eventually zero))
      $display("EOS_STRONG_IFF_STRONG_PASS");
    else $display("EOS_STRONG_IFF_STRONG_BAD");
  endtask

  task automatic arm_eos_strong_iff_weak;
    assert property (@(posedge clk)
                     (s_eventually zero) iff (eventually [0:$] zero))
      $display("EOS_STRONG_IFF_WEAK_BAD");
    else $display("EOS_STRONG_IFF_WEAK_FAIL");
  endtask

  task automatic arm_eos_strong_implies_strong;
    assert property (@(posedge clk)
                     (s_eventually zero) implies (s_eventually zero))
      $display("EOS_STRONG_IMPLIES_STRONG_PASS");
    else $display("EOS_STRONG_IMPLIES_STRONG_BAD");
  endtask

  task automatic arm_eos_weak_implies_strong;
    assert property (@(posedge clk)
                     (eventually [0:$] zero) implies (s_eventually zero))
      $display("EOS_WEAK_IMPLIES_STRONG_BAD");
    else $display("EOS_WEAK_IMPLIES_STRONG_FAIL");
  endtask

  task automatic arm_eos_until;
    assert property (@(posedge clk)
                     (one s_until zero) iff (one until zero))
      $display("EOS_STRONG_UNTIL_IFF_WEAK_BAD");
    else $display("EOS_STRONG_UNTIL_IFF_WEAK_FAIL");
  endtask

  task automatic arm_eos_or;
    assert property (@(posedge clk)
                     (s_eventually zero) or (one s_until zero))
      $display("EOS_STRONG_OR_STRONG_BAD");
    else $display("EOS_STRONG_OR_STRONG_FAIL");
    assert property (@(posedge clk)
                     (s_eventually zero) or (eventually [0:$] zero))
      $display("EOS_STRONG_OR_WEAK_PASS");
    else $display("EOS_STRONG_OR_WEAK_BAD");
  endtask

  task automatic arm_eos_and;
    assert property (@(posedge clk)
                     (s_eventually zero) and (eventually [0:$] zero))
      $display("EOS_STRONG_AND_WEAK_BAD");
    else $display("EOS_STRONG_AND_WEAK_FAIL");
    assert property (@(posedge clk)
                     (eventually [0:$] zero) and (one until zero))
      $display("EOS_WEAK_AND_WEAK_PASS");
    else $display("EOS_WEAK_AND_WEAK_BAD");
  endtask

  initial begin
    #1;
    arm_iff_pass_pass();
    arm_iff_fail_fail();
    arm_iff_unequal();
    arm_implies_fail_fail();
    arm_implies_immediate();
    arm_not_iff();
    arm_until();
    arm_variants();
    arm_overlap(1, 1);
    arm_overlap(1, 0);
    arm_disabled();
    arm_nested();
    arm_eos_strong_iff_strong();
    arm_eos_strong_iff_weak();
    arm_eos_strong_implies_strong();
    arm_eos_weak_implies_strong();
    arm_eos_until();
    arm_eos_or();
    arm_eos_and();
    arm_nested_eos();

    // Let every ordinary bounded attempt start, then cancel only the selected assertion.
    @(posedge clk);
    #1 cancel = 1;
    repeat (4) @(posedge clk);
    #1;
    `checkd(iff_pass_pass, 1);
    `checkd(iff_fail_fail, 1);
    `checkd(iff_unequal, 1);
    `checkd(implies_fail_fail, 1);
    `checkd(implies_immediate, 1);
    `checkd(not_iff, 1);
    `checkd(until_implies_pass, 1);
    `checkd(until_implies_fail, 1);
    `checkd(until_iff_fail, 1);
    `checkd(variant_pass, 3);
    `checkd(overlap_pass, 1);
    `checkd(overlap_fail, 1);
    `checkd(disabled_pass, 0);
    `checkd(disabled_fail, 0);
    `checkd(nested_pass, 3);
    `checkd(nested_fail, 3);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
