// DESCRIPTION: Verilator: Hierarchical control of implicit unique and priority assertions

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module implicit_checks(input bit fire);
  always @(posedge fire) begin
    unique if (1'b0) ;
    priority if (1'b0) ;
    priority case (1'b0)
      1'b1: ;
    endcase
  end
endmodule

module t;
  bit fire = 0;

  implicit_checks u0(.fire);
  implicit_checks u1(.fire);

  task automatic pulse;
    #1 fire = 1;
    #1 fire = 0;
  endtask

  initial begin
    $asserton;

    // A scope selector must suppress implicit checks in only the selected instance.
    $assertcontrol(4, 160, 1, 0, u0);
    pulse();

    // Assertion-type filtering applies after hierarchical instance selection.
    $assertcontrol(3, 160, 1, 0, u0);
    $assertcontrol(4, 32, 1, 0, u1);
    pulse();

    $assertcontrol(3, 32, 1, 0, u1);
    $assertcontrol(4, 128, 1, 0, u0);
    pulse();

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
