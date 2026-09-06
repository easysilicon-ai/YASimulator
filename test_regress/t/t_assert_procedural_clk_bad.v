// DESCRIPTION: Verilator: Procedural concurrent assertions with explicit clocks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2023 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  integer cyc;
  integer pass_count = 0;
  integer fail_count = 0;
`ifdef TEST_FOURSTATE
  integer fourstate_pass_count = 0;
  integer fourstate_fail_count = 0;
`endif
  initial cyc = 1;
  wire [7:0] cyc_copy = cyc[7:0];

  always @(posedge clk) begin
    if (cyc != 0) begin
      cyc <= cyc + 1;
      if (cyc == 9) begin
        // Each statement registers exactly one attempt.  The automatic value is captured when
        // the containing procedure executes, then survives until the explicit property clock.
        automatic int expected = cyc + 1;
        assert property (@(posedge clk) cyc == expected)
          pass_count++;
        else begin
          $write("%%Error: posedge assertion cyc=%0d expected=%0d\n", cyc, expected);
          fail_count++;
        end
        assert property (@(negedge clk) cyc == expected)
          pass_count++;
        else begin
          $write("%%Error: negedge assertion cyc=%0d expected=%0d\n", cyc, expected);
          fail_count++;
        end
        assert property (@(negedge clk) 1'b1 |-> ##1 (cyc == expected + 1))
          pass_count++;
        else begin
          $write("%%Error: temporal assertion cyc=%0d expected=%0d\n", cyc, expected);
          fail_count++;
        end
        expected = 99;
`ifdef TEST_FOURSTATE
        begin
          automatic logic [3:0] expected_fourstate = 4'b10xz;
          assert property (@(negedge clk) expected_fourstate === 4'b10xz)
            fourstate_pass_count++;
          else
            fourstate_fail_count++;
          // The assertion activation must retain both masks, not this later known value.
          expected_fourstate = 4'b0000;
        end
`endif
      end
    end
  end

  always @(negedge clk) begin
    if (cyc == 12) begin
      if (pass_count != 3 || fail_count != 0) begin
        $write("%%Error: pass_count=%0d fail_count=%0d\n", pass_count, fail_count);
        $stop;
      end
`ifdef TEST_FOURSTATE
      if (fourstate_pass_count != 1 || fourstate_fail_count != 0) begin
        $write("%%Error: fourstate_pass_count=%0d fourstate_fail_count=%0d\n",
               fourstate_pass_count, fourstate_fail_count);
        $stop;
      end
`endif
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

endmodule
