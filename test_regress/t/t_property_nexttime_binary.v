// DESCRIPTION: Verilator: nexttime operands in property outcome trees
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  $stop; \
end while (0)
// verilog_format: on

module t (
    input clk
);
  bit trigger = 0;
  bit payload = 0;
  bit fallback = 0;
  bit one = 1;
  bit zero = 0;
  int cycle = 0;

  int payload_pass = 0;
  int payload_fail = 0;
  int single_fail = 0;
  int root_and_pass = 0;
  int root_implies_pass = 0;
  int root_iff_fail = 0;

  initial $assertvacuousoff;

  property p_payload_or;
    bit saved;
    (trigger, saved = payload) |-> (s_nexttime [2] saved) or fallback;
  endproperty

  a_payload_or: assert property (@(posedge clk) p_payload_or)
    payload_pass++;
  else payload_fail++;

  assert property (@(posedge clk) (cycle == 2) |-> (s_nexttime [2] zero) or zero)
    $error("single nexttime property or passed");
  else single_fail++;

  task automatic arm_root_trees;
    assert property (@(posedge clk)
                     (s_nexttime [2] one) and (nexttime [1] one))
      root_and_pass++;
    else $error("nexttime property and failed");

    // The false left operand resolves the implication before its strong right operand.
    assert property (@(posedge clk)
                     (nexttime [1] zero) implies (s_nexttime [4] zero))
      root_implies_pass++;
    else $error("nexttime property implies failed");

    assert property (@(posedge clk)
                     (nexttime [1] one) iff (s_nexttime [2] zero))
      $error("unequal nexttime property iff passed");
    else root_iff_fail++;
  endtask

  task automatic arm_eos_trees;
    assert property (@(posedge clk)
                     (s_nexttime [20] zero) or zero)
      $display("EOS_STRONG_NEXTTIME_OR_BAD");
    else $display("EOS_STRONG_NEXTTIME_OR_FAIL");

    assert property (@(posedge clk)
                     (nexttime [20] zero) or zero)
      $display("EOS_WEAK_NEXTTIME_OR_PASS");
    else $display("EOS_WEAK_NEXTTIME_OR_BAD");
  endtask

  initial begin
    #1;
    arm_root_trees();
    arm_eos_trees();
  end

  always @(posedge clk) cycle <= cycle + 1;

  always @(negedge clk) begin
    trigger = 0;
    fallback = 0;
    case (cycle)
      // These attempts overlap. Each must retain its own saved value.
      1: begin
        trigger = 1;
        payload = 1;
      end
      2: begin
        trigger = 1;
        payload = 0;
      end
      // The immediate true branch must resolve the OR and kill its pending nexttime branch.
      5: begin
        trigger = 1;
        payload = 0;
        fallback = 1;
      end
      9: begin
        `checkd(payload_pass, 2);
        `checkd(payload_fail, 1);
        `checkd(single_fail, 1);
        `checkd(root_and_pass, 1);
        `checkd(root_implies_pass, 1);
        `checkd(root_iff_fail, 1);
        $write("*-* All Finished *-*\n");
        $finish;
      end
      default: ;
    endcase
  end
endmodule
