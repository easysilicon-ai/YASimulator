// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2023 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);

  int cyc;
  bit valid;
  int default_passes = 0;
  int explicit_passes = 0;
  int default_hits = 0;
  int explicit_hits = 0;

  property prop;
    int prevcyc;
    (valid, prevcyc = cyc) |=> (cyc == prevcyc + 1);
  endproperty

  default clocking @(posedge clk);
  endclocking
  assert property (prop);

  property with_def(int value = 9);
    cyc == value |-> cyc == value;
  endproperty

  assert property (with_def) default_passes++;
  assert property (with_def(7)) explicit_passes++;
  cover property (with_def) default_hits++;
  cover property (with_def(7)) explicit_hits++;

  initial $assertvacuousoff;

  always @(posedge clk) begin
    cyc <= cyc + 1;
    valid <= cyc == 5;
    if (cyc == 10) begin
      if (default_passes != 1 || explicit_passes != 1 || default_hits != 1
          || explicit_hits != 1) begin
        $error("property formal pass=%0d/%0d cover=%0d/%0d expected=1/1/1/1",
               default_passes, explicit_passes, default_hits, explicit_hits);
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
