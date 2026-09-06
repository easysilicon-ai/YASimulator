// DESCRIPTION: Verilator: Procedural concurrent assertions in class instance methods
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package assertion_class_pkg;
  class assertion_class;
    static bit assertion_clk;
    static logic static_value;
    static int pass_count = 0;
    static int fail_count = 0;
    logic assertion_value = 0;

    task arm();
      class_assertion: assert property (@(posedge assertion_clk) assertion_value)
        pass_count++;
      else
        fail_count++;
    endtask

    function logic read_value();
      return assertion_value;
    endfunction
  endclass
endpackage

module t (
    input clk
);
  import assertion_class_pkg::*;

  assertion_class first;
  assertion_class second;
  int cycle = 0;
  int posedge_count = 0;

  always_comb assertion_class::assertion_clk = clk;

  initial begin
    first = new;
    second = new;
    first.assertion_value = 1;
`ifdef TEST_FOURSTATE
    second.assertion_value = 1'bx;
    assertion_class::static_value = 1'bz;
    if ($isunknown(first.assertion_value) || !$isunknown(second.assertion_value)
        || second.assertion_value !== 1'bx || !$isunknown(assertion_class::static_value)
        || assertion_class::static_value !== 1'bz || first.read_value() !== 1'b1
        || second.read_value() !== 1'bx) begin
      $write("%%Error: class member X/Z masks were not preserved\n");
      $stop;
    end
`else
    second.assertion_value = 0;
`endif

    // Each object and method execution creates an independent assertion activation.
    first.arm();
    second.arm();
  end

  // Mutate both object members in Active on the second assertion clock. The assertions must use
  // their distinct Preponed samples, not these new values or a shared class-level backing value.
  always @(posedge clk) begin
    posedge_count++;
    if (posedge_count == 2) begin
      first.assertion_value = 0;
      second.assertion_value = 1;
    end
  end

  always @(negedge clk) begin
    cycle++;
    if (cycle == 1) begin
      if (assertion_class::pass_count != 1 || assertion_class::fail_count != 1) begin
        $write("%%Error: first edge pass=%0d fail=%0d\n", assertion_class::pass_count,
               assertion_class::fail_count);
        $stop;
      end
      first.arm();
      second.arm();
    end else if (cycle == 2) begin
      if (assertion_class::pass_count != 2 || assertion_class::fail_count != 2) begin
        $write("%%Error: second edge pass=%0d fail=%0d\n", assertion_class::pass_count,
               assertion_class::fail_count);
        $stop;
      end

      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
