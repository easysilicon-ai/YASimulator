// DESCRIPTION: Verilator: Four-state SVA values across module ports
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module fourstate_port_child (
    input  logic       clk,
    input  logic [3:0] in_value,
    output logic [3:0] out_value
);
  int passes = 0;
  int fails = 0;

  always_comb out_value = in_value;

  a_xz: assert property (@(posedge clk) in_value === 4'b10xz) passes++;
    else fails++;
  a_unknown: assert property (@(posedge clk) $isunknown(in_value)) passes++;
    else fails++;
endmodule

module fourstate_net_output_child (
    input  logic [3:0] in_value,
    output wire  [3:0] out_value
);
  assign out_value = in_value;
endmodule

module fourstate_inout_child (
    input bit clk,
    input bit drive,
    inout tri [3:0] bus
);
  int passes = 0;
  int fails = 0;

  assign bus = drive ? 4'b10xz : 4'bzzzz;

  a_bus: assert property (@(posedge clk) bus === 4'b10xz) passes++;
    else fails++;
  a_bus_unknown: assert property (@(posedge clk) $isunknown(bus)) passes++;
    else fails++;
endmodule

module fourstate_tri_driver (
    input bit drive,
    input logic [3:0] value,
    inout tri [3:0] bus
);
  assign bus = drive ? value : 4'bzzzz;
endmodule

module fourstate_selected_state (
    input bit clk,
    input bit rst_n,
    input bit en,
    input logic [11:0] d,
    output logic [11:0] q
);
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) q <= 12'h001;
    else if (en) q <= d;
  end
endmodule

interface fourstate_bus_if;
  bit drive_local;
  bit drive_external;
  logic [3:0] local_value;
  logic [3:0] external_value;
  logic [3:0] dynamic_written;
  tri [3:0] bus;

  assign bus = drive_local ? local_value : 4'bzzzz;

  modport external_driver(input drive_external, external_value, inout bus);
endinterface

module fourstate_iface_driver (fourstate_bus_if.external_driver bus_if);
  assign bus_if.bus = bus_if.drive_external ? bus_if.external_value : 4'bzzzz;
endmodule

module t;
  logic clk = 0;
  logic [3:0] drive_value;
  logic [3:0] observed_value;
  logic [3:0] selected_outputs [0:1];
  logic [7:0] selected_packed_output;
  wire [3:0] observed_net_value;
  tri [3:0] shared_bus;
  tri [3:0] resolved_bus;
  tri [3:0] exhaustive_bus;
  wire [4:0] selected_driver_bus;
  wire [4:0] selected_driver_array [0:1];
  logic [11:0] selected_driver_source = 12'h002;
  logic selected_driver_valid = 1;
  logic selected_driver_bypass = 0;
  wire [11:0] selected_dynamic_driver;
  logic [11:0] selected_driver_source_array [0:1];
  logic selected_driver_valid_array [0:1];
  logic selected_driver_bypass_array [0:1];
  wire [11:0] selected_dynamic_driver_array [0:1];
  bit selected_state_clk = 0;
  bit selected_state_rst_n = 1;
  wire [11:0] selected_state_next [0:1];
  wire selected_state_en [0:1];
  logic [11:0] selected_state_source [0:1];
  wire [11:0] selected_state_driver [0:1];
  logic [3:0] selected_complex_valid;
  logic [6:0] selected_complex_forward_id [0:3];
  logic [6:0] selected_complex_entry_id [0:11];
  wire [11:0] selected_complex_driver;
  logic [11:0] selected_chain_valid = 12'h610;
  logic [11:0] selected_chain_write = 12'h800;
  logic [11:0] selected_chain_state = 12'h1ef;
  wire [11:0] selected_chain_next;
  logic masked_enable = 0;
  logic [5:0] masked_unknown = 'x;
  wire masked_equality = masked_enable & (masked_unknown[1:0] == 2'b00)
                         & (masked_unknown[5:2] == 4'b0000);
  wire masked_equality_or = masked_equality
                            | (masked_enable & (masked_unknown[1:0] == 2'b01));
  fourstate_bus_if interface_bus ();
  fourstate_bus_if interface_bus_2 ();
  bit drive_bus = 0;
  bit resolve_drive_a = 0;
  bit resolve_drive_b = 0;
  bit exhaustive_drive_a = 1;
  bit exhaustive_drive_b = 1;
  bit exhaustive_drive_c = 1;
  logic [3:0] resolve_value_a;
  logic [3:0] resolve_value_b;
  logic [3:0] exhaustive_value_a;
  logic [3:0] exhaustive_value_b;
  logic [3:0] exhaustive_value_c;
  int phase = 0;
  int passes = 0;
  int fails = 0;
  int net_passes = 0;
  int net_fails = 0;
  int inout_passes = 0;
  int inout_fails = 0;
  int resolve_fails = 0;
  int interface_fails = 0;
  int interface_2_fails = 0;
  int exhaustive_checks = 0;

  fourstate_port_child u_child (
      .clk(clk),
      .in_value(drive_value),
      .out_value(observed_value)
  );

  fourstate_port_child u_selected_array (
      .clk(clk),
      .in_value(drive_value),
      .out_value(selected_outputs[1])
  );

  fourstate_port_child u_selected_packed (
      .clk(clk),
      .in_value(drive_value),
      .out_value(selected_packed_output[7:4])
  );

  fourstate_port_child u_selected_concat (
      .clk(clk),
      .in_value(drive_value),
      .out_value({selected_outputs[0][3:2], selected_packed_output[1:0]})
  );

  fourstate_net_output_child u_net_output (
      .in_value(drive_value),
      .out_value(observed_net_value)
  );

  fourstate_inout_child u_inout (
      .clk(clk),
      .drive(drive_bus),
      .bus(shared_bus)
  );

  fourstate_tri_driver u_resolve_a (
      .drive(resolve_drive_a),
      .value(resolve_value_a),
      .bus(resolved_bus)
  );
  fourstate_tri_driver u_resolve_b (
      .drive(resolve_drive_b),
      .value(resolve_value_b),
      .bus(resolved_bus)
  );

  fourstate_tri_driver u_exhaustive_a (
      .drive(exhaustive_drive_a),
      .value(exhaustive_value_a),
      .bus(exhaustive_bus)
  );
  fourstate_tri_driver u_exhaustive_b (
      .drive(exhaustive_drive_b),
      .value(exhaustive_value_b),
      .bus(exhaustive_bus)
  );
  fourstate_tri_driver u_exhaustive_c (
      .drive(exhaustive_drive_c),
      .value(exhaustive_value_c),
      .bus(exhaustive_bus)
  );

  fourstate_iface_driver u_interface_driver (.bus_if(interface_bus));
  fourstate_iface_driver u_interface_driver_2 (.bus_if(interface_bus_2));

  for (genvar bank_index = 0; bank_index < 2; ++bank_index) begin : g_selected_state
    assign selected_state_next[bank_index]
        = selected_driver_valid_array[bank_index]
              ? {selected_state_source[bank_index][10:0], selected_state_source[bank_index][11]}
              : selected_state_source[bank_index];
    assign selected_state_en[bank_index] = |selected_state_driver[bank_index];
    fourstate_selected_state u_state (
        .clk(selected_state_clk),
        .rst_n(selected_state_rst_n),
        .en(selected_state_en[bank_index]),
        .d(selected_state_next[bank_index]),
        .q(selected_state_source[bank_index])
    );
    for (genvar bit_index = 0; bit_index < 12; ++bit_index) begin : g_bit
      assign selected_state_driver[bank_index][bit_index]
          = selected_state_source[bank_index][bit_index]
            & selected_driver_valid_array[bank_index]
            & ~selected_driver_bypass_array[bank_index];
    end
  end

  for (genvar entry_index = 0; entry_index < 12; ++entry_index) begin : g_selected_complex
    assign selected_complex_driver[entry_index]
        = selected_complex_valid[0]
              & (selected_complex_entry_id[entry_index][1:0] == 2'b00)
              & (selected_complex_forward_id[0][6:2]
                 == selected_complex_entry_id[entry_index][6:2])
          | selected_complex_valid[1]
              & (selected_complex_entry_id[entry_index][1:0] == 2'b01)
              & (selected_complex_forward_id[1][6:2]
                 == selected_complex_entry_id[entry_index][6:2])
          | selected_complex_valid[2]
              & (selected_complex_entry_id[entry_index][1:0] == 2'b10)
              & (selected_complex_forward_id[2][6:2]
                 == selected_complex_entry_id[entry_index][6:2])
          | selected_complex_valid[3]
              & (selected_complex_entry_id[entry_index][1:0] == 2'b11)
              & (selected_complex_forward_id[3][6:2]
                 == selected_complex_entry_id[entry_index][6:2]);
  end
  for (genvar entry_index = 0; entry_index < 12; ++entry_index) begin : g_selected_chain
    assign selected_chain_next[entry_index]
        = selected_chain_write[entry_index]
              ? 1'b1
              : selected_chain_valid[entry_index] & selected_complex_driver[entry_index]
                    ? 1'b1
                    : selected_chain_state[entry_index];
  end

  // Distinct constant selections are distinct nets. They must not be combined as competing
  // whole-vector drivers by the four-state net resolver.
  assign selected_driver_bus[0] = 1'b0;
  assign selected_driver_bus[1] = 1'b1;
  assign selected_driver_bus[2] = 1'bx;
  assign selected_driver_bus[3] = 1'bz;
  assign selected_driver_bus[4] = 1'b0;
  assign selected_driver_array[0][0] = 1'b1;
  assign selected_driver_array[0][1] = 1'b0;
  assign selected_driver_array[0][2] = 1'bz;
  assign selected_driver_array[0][3] = 1'bx;
  assign selected_driver_array[0][4] = 1'b1;
  assign selected_driver_array[1] = 5'b01010;
  for (genvar bit_index = 0; bit_index < 12; ++bit_index) begin : g_selected_dynamic
    assign selected_dynamic_driver[bit_index]
        = selected_driver_source[bit_index] & selected_driver_valid & ~selected_driver_bypass;
  end
  for (genvar bank_index = 0; bank_index < 2; ++bank_index) begin : g_selected_dynamic_array
    for (genvar bit_index = 0; bit_index < 12; ++bit_index) begin : g_bit
      assign selected_dynamic_driver_array[bank_index][bit_index]
          = selected_driver_source_array[bank_index][bit_index]
            & selected_driver_valid_array[bank_index]
            & ~selected_driver_bypass_array[bank_index];
    end
  end

  a_xz: assert property (@(posedge clk) observed_value === 4'b10xz) passes++;
    else fails++;
  a_unknown: assert property (@(posedge clk) $isunknown(observed_value)) passes++;
    else fails++;
  a_selected_array: assert property (@(posedge clk) selected_outputs[1] === 4'b10xz) passes++;
    else fails++;
  a_selected_packed:
  assert property (@(posedge clk) selected_packed_output[7:4] === 4'b10xz) passes++;
    else fails++;
  a_selected_concat:
  assert property (@(posedge clk) {selected_outputs[0][3:2], selected_packed_output[1:0]}
                                   === 4'b10xz) passes++;
    else fails++;
  a_net_output: assert property (@(posedge clk) observed_net_value === 4'b10xz) net_passes++;
    else net_fails++;
  a_net_output_unknown: assert property (@(posedge clk) $isunknown(observed_net_value))
    net_passes++;
  else net_fails++;
  a_inout: assert property (@(posedge clk) shared_bus === 4'b10xz) inout_passes++;
    else inout_fails++;
  a_inout_unknown: assert property (@(posedge clk) $isunknown(shared_bus)) inout_passes++;
    else inout_fails++;
  a_resolve_known_z: assert property (
      @(posedge clk) phase != 0 || (resolved_bus === 4'b1010 && !$isunknown(resolved_bus))
  );
  else resolve_fails++;
  a_resolve_x_z: assert property (
      @(posedge clk) phase != 1 || (resolved_bus === 4'b10x1 && $isunknown(resolved_bus))
  );
  else resolve_fails++;
  a_resolve_conflict: assert property (
      @(posedge clk) phase != 2 || (resolved_bus === 4'b000x && $isunknown(resolved_bus))
  );
  else resolve_fails++;
  a_resolve_undriven: assert property (
      @(posedge clk) phase != 3 || (resolved_bus === 4'bzzzz && $isunknown(resolved_bus))
  );
  else resolve_fails++;
  a_interface_known: assert property (
      @(posedge clk) phase != 0
      || (interface_bus.bus === 4'b1010 && !$isunknown(interface_bus.bus))
  );
  else interface_fails++;
  a_interface_x: assert property (
      @(posedge clk) phase != 1
      || (interface_bus.bus === 4'b10x1 && $isunknown(interface_bus.bus))
  );
  else interface_fails++;
  a_interface_conflict: assert property (
      @(posedge clk) phase != 2
      || (interface_bus.bus === 4'b000x && $isunknown(interface_bus.bus))
  );
  else interface_fails++;
  a_interface_undriven: assert property (
      @(posedge clk) phase != 3
      || (interface_bus.bus === 4'bzzzz && $isunknown(interface_bus.bus))
  );
  else interface_fails++;
  a_interface_2_known: assert property (
      @(posedge clk) phase != 0
      || (interface_bus_2.bus === 4'b0101 && !$isunknown(interface_bus_2.bus))
  );
  else interface_2_fails++;
  a_interface_2_x: assert property (
      @(posedge clk) phase != 1
      || (interface_bus_2.bus === 4'b01x0 && $isunknown(interface_bus_2.bus))
  );
  else interface_2_fails++;
  a_interface_2_conflict: assert property (
      @(posedge clk) phase != 2
      || (interface_bus_2.bus === 4'b111x && $isunknown(interface_bus_2.bus))
  );
  else interface_2_fails++;
  a_interface_2_undriven: assert property (
      @(posedge clk) phase != 3
      || (interface_bus_2.bus === 4'bzzzz && $isunknown(interface_bus_2.bus))
  );
  else interface_2_fails++;

  function automatic logic decode_state(input bit [1:0] code);
    case (code)
      2'd0: return 1'b0;
      2'd1: return 1'b1;
      2'd2: return 1'bx;
      default: return 1'bz;
    endcase
  endfunction

  function automatic logic resolve_three(input bit [1:0] a, b, c);
    bit has_0;
    bit has_1;
    bit has_x;
    has_0 = (a == 0) || (b == 0) || (c == 0);
    has_1 = (a == 1) || (b == 1) || (c == 1);
    has_x = (a == 2) || (b == 2) || (c == 2);
    if (has_x || (has_0 && has_1)) return 1'bx;
    if (has_1) return 1'b1;
    if (has_0) return 1'b0;
    return 1'bz;
  endfunction

  initial begin
    bit [1:0] dynamic_index;
    drive_value = 4'b10xz;
    selected_driver_source_array[0] = 12'h002;
    selected_driver_source_array[1] = 12'h804;
    selected_driver_valid_array[0] = 1;
    selected_driver_valid_array[1] = 1;
    selected_driver_bypass_array[0] = 0;
    selected_driver_bypass_array[1] = 0;
    selected_complex_valid = 4'b1111;
    for (int lane = 0; lane < 4; ++lane) begin
      selected_complex_forward_id[lane] = {5'h12, lane[1:0]};
    end
    for (int entry = 0; entry < 12; ++entry) begin
      selected_complex_entry_id[entry] = {5'h12, entry[1:0]};
    end
    #1 selected_state_rst_n = 0;
    #1 selected_state_rst_n = 1;
    #1 selected_state_clk = 1;
    #1 selected_state_clk = 0;
    interface_bus.dynamic_written = '0;
    dynamic_index = 2;
    interface_bus.dynamic_written[dynamic_index] = 1'bx;
    dynamic_index = 1;
    interface_bus.dynamic_written[dynamic_index] = 1'bz;
    drive_bus = 1;
    resolve_drive_a = 1;
    resolve_drive_b = 0;
    resolve_value_a = 4'b1010;
    resolve_value_b = 4'bzzzz;
    interface_bus.drive_local = 1;
    interface_bus.drive_external = 0;
    interface_bus.local_value = 4'b1010;
    interface_bus.external_value = 4'bzzzz;
    interface_bus_2.drive_local = 0;
    interface_bus_2.drive_external = 1;
    interface_bus_2.local_value = 4'bzzzz;
    interface_bus_2.external_value = 4'b0101;
    #1 clk = 1;
    #1 clk = 0;
    phase = 1;
    resolve_value_a = 4'b10x1;
    interface_bus.local_value = 4'b10x1;
    interface_bus_2.external_value = 4'b01x0;
    #1 clk = 1;
    #1 clk = 0;
    phase = 2;
    resolve_value_a = 4'b0000;
    resolve_value_b = 4'b0001;
    resolve_drive_b = 1;
    interface_bus.local_value = 4'b0000;
    interface_bus.external_value = 4'b0001;
    interface_bus.drive_external = 1;
    interface_bus_2.drive_local = 1;
    interface_bus_2.local_value = 4'b1111;
    interface_bus_2.external_value = 4'b1110;
    #1 clk = 1;
    #1 clk = 0;
    phase = 3;
    resolve_drive_a = 0;
    resolve_drive_b = 0;
    interface_bus.drive_local = 0;
    interface_bus.drive_external = 0;
    interface_bus_2.drive_local = 0;
    interface_bus_2.drive_external = 0;
    #1 clk = 1;
    #1 clk = 0;
    if (passes != 20 || fails != 0) $stop;
    if (interface_bus.dynamic_written !== 4'b0xz0) $stop;
    if (selected_driver_bus !== 5'b0zx10) begin
      $write("selected packed drivers: value=%b\n", selected_driver_bus);
      $stop;
    end
    if (selected_driver_array[0] !== 5'b1xz01
        || selected_driver_array[1] !== 5'b01010) begin
      $write("selected unpacked drivers: value='%p\n", selected_driver_array);
      $stop;
    end
    if (selected_dynamic_driver !== 12'h002) begin
      $write("selected dynamic drivers: value=%h expected=002\n", selected_dynamic_driver);
      $stop;
    end
    if (selected_dynamic_driver_array[0] !== 12'h002
        || selected_dynamic_driver_array[1] !== 12'h804) begin
      $write("selected dynamic array drivers: value='%p expected='{002,804}\n",
             selected_dynamic_driver_array);
      $stop;
    end
    if (selected_state_driver[0] !== 12'h002 || selected_state_driver[1] !== 12'h002) begin
      $write("selected state drivers: value='%p expected='{002,002}\n", selected_state_driver);
      $stop;
    end
    if (selected_complex_driver !== 12'hfff) begin
      $write("selected complex drivers: value=%h expected=fff\n", selected_complex_driver);
      $stop;
    end
    selected_complex_valid = 4'b1000;
    selected_complex_forward_id[3] = 7'h23;
    for (int entry = 0; entry < 12; ++entry) begin
      selected_complex_entry_id[entry] = {5'(entry + 1), entry[1:0]};
    end
    selected_complex_entry_id[4] = 7'h23;
    #1;
    if (selected_complex_driver !== 12'h090) begin
      $write("selected complex dynamic drivers: value=%h expected=090\n",
             selected_complex_driver);
      $stop;
    end
    if (selected_chain_next !== 12'h9ff) begin
      $write("selected driver chain: value=%h expected=9ff\n", selected_chain_next);
      $stop;
    end
    selected_driver_source = 12'ha55;
    #1;
    if (selected_dynamic_driver !== 12'ha55) begin
      $write("selected dynamic drivers: value=%h expected=a55\n", selected_dynamic_driver);
      $stop;
    end
    selected_driver_bypass = 1;
    #1;
    if (selected_dynamic_driver !== 12'h000) begin
      $write("selected dynamic drivers: value=%h expected=000\n", selected_dynamic_driver);
      $stop;
    end
    selected_driver_bypass = 0;
    selected_driver_valid = 0;
    #1;
    if (selected_dynamic_driver !== 12'h000) begin
      $write("selected dynamic drivers: value=%h expected=000\n", selected_dynamic_driver);
      $stop;
    end
    if (masked_equality !== 1'b0 || masked_equality_or !== 1'b0) begin
      $write("disabled equality terms were not masked: and=%b or=%b\n", masked_equality,
             masked_equality_or);
      $stop;
    end
    if (net_passes != 8 || net_fails != 0) begin
      $write("net output: pass=%0d fail=%0d value=%b\n", net_passes, net_fails,
             observed_net_value);
      $stop;
    end
    if (inout_passes != 8 || inout_fails != 0) begin
      $write("inout: pass=%0d fail=%0d value=%b\n", inout_passes, inout_fails, shared_bus);
      $stop;
    end
    if (u_inout.passes != 8 || u_inout.fails != 0) begin
      $write("inout child: pass=%0d fail=%0d value=%b\n", u_inout.passes, u_inout.fails,
             shared_bus);
      $stop;
    end
    if (resolve_fails != 0) begin
      $write("resolution: fail=%0d phase=%0d value=%b\n", resolve_fails, phase, resolved_bus);
      $stop;
    end
    if (interface_fails != 0) begin
      $write("interface: fail=%0d phase=%0d value=%b\n", interface_fails, phase,
             interface_bus.bus);
      $stop;
    end
    if (interface_2_fails != 0) begin
      $write("interface 2: fail=%0d phase=%0d value=%b\n", interface_2_fails, phase,
             interface_bus_2.bus);
      $stop;
    end
    for (int a = 0; a != 4; ++a) begin
      for (int b = 0; b != 4; ++b) begin
        for (int c = 0; c != 4; ++c) begin
          logic expected;
          expected = resolve_three(a[1:0], b[1:0], c[1:0]);
          exhaustive_value_a = {4{decode_state(a[1:0])}};
          exhaustive_value_b = {4{decode_state(b[1:0])}};
          exhaustive_value_c = {4{decode_state(c[1:0])}};
          #1;
          if (exhaustive_bus !== {4{expected}}) begin
            $write("three-driver resolution: a=%0d b=%0d c=%0d got=%b expected=%b\n", a, b,
                   c, exhaustive_bus, {4{expected}});
            $stop;
          end
          exhaustive_checks++;
        end
      end
    end
    if (exhaustive_checks != 64) $stop;
    if (u_child.passes != 8 || u_child.fails != 0) $stop;
    if (u_selected_array.passes != 8 || u_selected_array.fails != 0) $stop;
    if (u_selected_packed.passes != 8 || u_selected_packed.fails != 0) $stop;
    if (u_selected_concat.passes != 8 || u_selected_concat.fails != 0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
