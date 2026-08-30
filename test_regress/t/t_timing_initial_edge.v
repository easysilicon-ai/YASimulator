// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2025 Antmicro
// SPDX-License-Identifier: CC0-1.0

module t;
  logic clk;
  logic late_clk;
  logic nba_state;
  logic nba_state_woke;
  logic x_to_zero = 1'b0;
  logic x_to_one = 1'b1;
  event never_fired;
  int cycles;
  bit late_wait_woke;
  bit named_event_woke;
  bit negedge_zero_woke;
  bit negedge_one_woke;
  bit posedge_zero_woke;
  bit posedge_one_woke;

  initial begin
    clk = 1'b0;
    #100;
    $stop;
  end

  // A possible #0 delay keeps NBA shadow logic in the Active scheduling partition.
  initial #0;

  // An event that occurred before an explicit wait was registered must not wake that wait.
  initial begin
    late_clk = 1'b0;
    @(negedge late_clk);
    late_wait_woke = 1'b1;
  end

  // The initial edge must wake a timing coroutine before it suspends on the delay.
  always @(clk) #5 clk <= ~clk;

  // Exercise the extended trigger vector used for NBA shadow variables together with
  // --x-initial-edge.
  nba_child child (.clk(clk), .state(nba_state));
  always @(posedge nba_state) nba_state_woke = 1'b1;

  // X->0 is a negedge and X->1 is a posedge.  Do not manufacture named events.
  always @(negedge x_to_zero) #1 negedge_zero_woke = 1'b1;
  always @(negedge x_to_one) #1 negedge_one_woke = 1'b1;
  always @(posedge x_to_zero) #1 posedge_zero_woke = 1'b1;
  always @(posedge x_to_one) #1 posedge_one_woke = 1'b1;
  always @(never_fired) #1 named_event_woke = 1'b1;

  always @(posedge clk) begin
    cycles++;
    if (cycles == 3) begin
      if (nba_state !== 1'b0) $stop;
      if (!nba_state_woke) $stop;
      if (late_wait_woke) $stop;
      if (named_event_woke) $stop;
      if (!negedge_zero_woke) $stop;
      if (negedge_one_woke) $stop;
      if (posedge_zero_woke) $stop;
      if (!posedge_one_woke) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule

module nba_child (
  input  logic clk,
  output logic state = 1'b0
);
  always @(posedge clk) state <= ~state;
endmodule
