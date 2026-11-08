// DESCRIPTION: Verilator: Four-state net driven by multiple module output ports
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module xgmii_driver (
    input  logic       enable,
    input  logic       drive_unknown,
    output logic [7:0] d0,
    output logic [7:0] d1,
    output logic [7:0] d2,
    output logic [7:0] d3,
    output logic       c0,
    output logic       c1,
    output logic       c2,
    output logic       c3
);
  always_comb begin
    d0 = enable ? (drive_unknown ? 8'hxx : 8'h5a) : 8'hzz;
    d1 = enable ? 8'hc3 : 8'hzz;
    d2 = enable ? 8'hf0 : 8'hzz;
    d3 = enable ? 8'h0f : 8'hzz;
    c0 = enable ? 1'b0 : 1'bz;
    c1 = enable ? 1'b1 : 1'bz;
    c2 = enable ? 1'b0 : 1'bz;
    c3 = enable ? 1'b1 : 1'bz;
  end
endmodule

module gmii_driver (
    input  logic       enable,
    input  logic       drive_ones,
    output logic [7:0] d,
    output logic       en,
    output logic       er
);
  always_comb begin
    d = enable ? (drive_ones ? 8'hff : 8'ha5) : 8'hzz;
    en = enable ? (drive_ones ? 1'b1 : 1'b0) : 1'bz;
    er = enable ? 1'b1 : 1'bz;
  end
endmodule

module known_valid_driver (
    input bit enable,
    output bit valid
);
  always_comb valid = enable;
endmodule

module tristate_valid_driver (
    output logic valid
);
  always_comb valid = 1'bz;
endmodule

module runtime_tristate_valid_driver (
    input logic enable,
    input logic value,
    output logic valid
);
  always_comb valid = enable ? value : 1'bz;
endmodule

module undriven_valid_driver (
    output valid
);
endmodule

module undriven_logic_driver (
    output logic valid
);
endmodule

module t;
  logic enable_xgmii;
  logic enable_gmii;
  logic xgmii_unknown;
  logic gmii_ones;
  bit known_valid;
  bit known_undriven_valid;
  logic runtime_z_enable0;
  logic runtime_z_enable1;
  logic runtime_z_value0;
  logic runtime_z_value1;
  wand [35:0] resolved;
  wand mixed_valid;
  wand mixed_undriven_valid;
  wire standalone_undriven_valid;
  wire standalone_undriven_logic;

  xgmii_driver xgmii (
      enable_xgmii, xgmii_unknown,
      resolved[7:0], resolved[15:8], resolved[23:16], resolved[31:24],
      resolved[32], resolved[33], resolved[34], resolved[35]
  );
  gmii_driver gmii(enable_gmii, gmii_ones, resolved[7:0], resolved[8], resolved[9]);
  known_valid_driver known_driver(known_valid, mixed_valid);
  tristate_valid_driver z_driver0(mixed_valid);
  tristate_valid_driver z_driver1(mixed_valid);
  runtime_tristate_valid_driver runtime_z_driver0(
      runtime_z_enable0, runtime_z_value0, mixed_valid);
  runtime_tristate_valid_driver runtime_z_driver1(
      runtime_z_enable1, runtime_z_value1, mixed_valid);
  known_valid_driver known_undriven_driver(known_undriven_valid, mixed_undriven_valid);
  undriven_valid_driver undriven_mixed_driver(mixed_undriven_valid);
  undriven_valid_driver undriven_standalone_driver(standalone_undriven_valid);
  undriven_logic_driver undriven_logic_standalone_driver(standalone_undriven_logic);

  task automatic check(input logic xgmii_en, input logic gmii_en,
                       input logic [35:0] expected);
    enable_xgmii = xgmii_en;
    enable_gmii = gmii_en;
    xgmii_unknown = 0;
    gmii_ones = 0;
    #1;
    if (resolved !== expected) begin
      $display("%%Error: xgmii=%b gmii=%b resolved=%h expected=%h",
               xgmii_en, gmii_en, resolved, expected);
      $stop;
    end
  endtask

  initial begin
    check(0, 0, 36'hzzzzzzzzz);
    check(1, 0, 36'ha0ff0c35a);
    check(0, 1, {26'hzzzzzzz, 2'b10, 8'ha5});
    check(1, 1, 36'ha0ff0c200);
    enable_xgmii = 1;
    enable_gmii = 1;
    xgmii_unknown = 1;
    gmii_ones = 1;
    #1;
    if (resolved !== 36'ha0ff0c3xx) begin
      $display("%%Error: asymmetric X & 1 resolved=%h expected=%h", resolved, 36'ha0ff0c3xx);
      $stop;
    end
    known_valid = 1;
    runtime_z_enable0 = 0;
    runtime_z_enable1 = 0;
    runtime_z_value0 = 0;
    runtime_z_value1 = 1;
    #1;
    if (mixed_valid !== 1'b1) begin
      $display("%%Error: mixed two/four-state wand got=%b expected=1", mixed_valid);
      $stop;
    end
    runtime_z_enable0 = 1;
    #1;
    if (mixed_valid !== 1'b0) begin
      $display("%%Error: known 1 & runtime 0 wand got=%b expected=0", mixed_valid);
      $stop;
    end
    runtime_z_enable0 = 0;
    runtime_z_enable1 = 1;
    #1;
    if (mixed_valid !== 1'b1) begin
      $display("%%Error: known 1 & runtime 1 wand got=%b expected=1", mixed_valid);
      $stop;
    end
    runtime_z_enable1 = 0;
    known_valid = 0;
    #1;
    if (mixed_valid !== 1'b0) begin
      $display("%%Error: mixed two/four-state wand got=%b expected=0", mixed_valid);
      $stop;
    end
    if (standalone_undriven_valid !== 1'bz) begin
      $display("%%Error: undriven output net got=%b expected=z", standalone_undriven_valid);
      $stop;
    end
    if (standalone_undriven_logic !== 1'bx) begin
      $display("%%Error: undriven output variable got=%b expected=x", standalone_undriven_logic);
      $stop;
    end
    known_undriven_valid = 1;
    #1;
    if (mixed_undriven_valid !== 1'b1) begin
      $display("%%Error: known 1 & undriven output net got=%b expected=1",
               mixed_undriven_valid);
      $stop;
    end
    known_undriven_valid = 0;
    #1;
    if (mixed_undriven_valid !== 1'b0) begin
      $display("%%Error: known 0 & undriven output net got=%b expected=0",
               mixed_undriven_valid);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
