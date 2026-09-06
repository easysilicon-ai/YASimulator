// DESCRIPTION: Verilator: $assertvacuousoff on direct and named properties
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  int phase = 0;
  int direct_vacuous = 0;
  int direct_nonvacuous = 0;
  int named_vacuous = 0;
  int named_nonvacuous = 0;

  always #1 clk = !clk;

  property p_with_default(bit antecedent, bit consequent = 1'b1);
    antecedent |-> consequent;
  endproperty

  a_direct_vacuous: assert property (@(posedge clk) disable iff (phase == 0)
                                      1'b0 |-> 1'b1)
    direct_vacuous++;
  else $error("direct vacuous property failed");

  a_direct_nonvacuous: assert property (@(posedge clk) disable iff (phase == 0)
                                         1'b1 |-> 1'b1)
    direct_nonvacuous++;
  else $error("direct nonvacuous property failed");

  a_named_vacuous: assert property (@(posedge clk) disable iff (phase == 0)
                                     p_with_default(1'b0))
    named_vacuous++;
  else $error("named vacuous property failed");

  a_named_nonvacuous: assert property (@(posedge clk) disable iff (phase == 0)
                                        p_with_default(1'b1))
    named_nonvacuous++;
  else $error("named nonvacuous property failed");

  task automatic check_counts(input int expected_nonvacuous);
    if (direct_vacuous != 0 || named_vacuous != 0
        || direct_nonvacuous != expected_nonvacuous
        || named_nonvacuous != expected_nonvacuous) begin
      $error("phase=%0d direct=%0d/%0d named=%0d/%0d expected=0/%0d",
             phase, direct_vacuous, direct_nonvacuous, named_vacuous,
             named_nonvacuous, expected_nonvacuous);
    end
  endtask

  initial begin
    // Both spellings must update assertions that have not lazily registered their state yet.
    $assertpasson;
    $assertvacuousoff;
    @(negedge clk);
    phase = 1;
    @(negedge clk);
    phase = 0;
    check_counts(1);

    $assertpasson;
    $assertvacuousoff(0);
    phase = 2;
    @(negedge clk);
    phase = 0;
    check_counts(2);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
