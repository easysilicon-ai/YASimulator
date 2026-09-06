// DESCRIPTION: Verilator: Exact assertion-identifier control selection

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  int fails_selected = 0;
  int fails_peer = 0;
  int directive_select = 0;

  always #1 clk = ~clk;

  a_selected: assert property (@(posedge clk) 1'b0) else fails_selected++;
  a_peer: assert property (@(posedge clk) 1'b0) else fails_peer++;

  initial begin
    // SVA-156: level zero plus an exact assertion identifier controls only that assertion.
    $assertoff(0, a_selected);
    repeat (3) @(negedge clk);
    if (fails_selected != 0 || fails_peer != 3)
      $stop;

    // A later context-wide control must update the same authoritative per-instance states.
    $asserton;
    repeat (2) @(negedge clk);
    if (fails_selected != 2 || fails_peer != 5)
      $stop;

    // A list may select multiple exact assertion identifiers without affecting future controls.
    $assertoff(0, a_selected, a_peer);
    repeat (2) @(negedge clk);
    if (fails_selected != 2 || fails_peer != 5)
      $stop;

    $asserton;
    @(negedge clk);
    if (fails_selected != 3 || fails_peer != 6)
      $stop;

    // The directive mask is a runtime expression, not an elaboration constant. Selecting cover
    // must leave both assert directives enabled; selecting assert must then disable both.
    directive_select = 2;
    $assertcontrol(4, 1, directive_select);
    @(negedge clk);
    if (fails_selected != 4 || fails_peer != 7)
      $stop;
    directive_select = 1;
    $assertcontrol(4, 1, directive_select);
    @(negedge clk);
    if (fails_selected != 4 || fails_peer != 7)
      $stop;

    // Runtime directive filtering applies to an exact assertion list as well.
    $asserton;
    directive_select = 2;
    $assertcontrol(4, 1, directive_select, 0, a_selected);
    @(negedge clk);
    if (fails_selected != 5 || fails_peer != 8)
      $stop;
    directive_select = 1;
    $assertcontrol(4, 1, directive_select, 0, a_selected);
    @(negedge clk);
    if (fails_selected != 5 || fails_peer != 9)
      $stop;

    $finish;
  end
endmodule
