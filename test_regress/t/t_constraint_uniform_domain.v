// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class UniformItem;
  rand bit [3:0] sparse;
  rand bit [7:0] two_hot;

  constraint sparse_c { sparse inside {4'd1, 4'd3, 4'd7, 4'd11, 4'd15}; }
  constraint two_hot_c { $countones(two_hot) == 2; }
endclass

class RestrictedItem;
  rand bit [3:0] sparse;
  rand bit [7:0] two_hot;

  constraint sparse_domain_c { sparse inside {4'd1, 4'd3, 4'd7, 4'd11, 4'd15}; }
  constraint sparse_restrict_c { sparse inside {4'd3, 4'd11}; }
  constraint two_hot_c { $countones(two_hot) == 2; }
  constraint two_hot_restrict_c { two_hot[0] == 1'b1; }
endclass

class SoftItem;
  rand bit enable;
  rand bit [3:0] sparse;

  constraint enable_c { enable == 1'b1; }
  constraint sparse_c { sparse inside {4'd1, 4'd3, 4'd7, 4'd11, 4'd15}; }
  constraint preferred_c { if (enable) soft sparse == 4'd7; }
endclass

module t;
  initial begin
    UniformItem uniform_item;
    RestrictedItem restricted_item;
    SoftItem soft_item;
    bit [15:0] sparse_seen;
    bit [255:0] two_hot_seen;
    bit restricted_3_seen;
    bit restricted_11_seen;
    int two_hot_seen_count;

    uniform_item = new;
    restricted_item = new;
    soft_item = new;
    repeat (500) begin
      `checkd(bit'(uniform_item.randomize()), 1);
      `checkd(uniform_item.sparse inside {1, 3, 7, 11, 15}, 1);
      `checkd($countones(uniform_item.two_hot), 2);
      sparse_seen[uniform_item.sparse] = 1'b1;
      two_hot_seen[uniform_item.two_hot] = 1'b1;
    end
    `checkd(sparse_seen[1] && sparse_seen[3] && sparse_seen[7]
            && sparse_seen[11] && sparse_seen[15], 1);
    foreach (two_hot_seen[value]) begin
      if (two_hot_seen[value]) two_hot_seen_count++;
    end
    `checkd(two_hot_seen_count, 28);

    repeat (100) begin
      `checkd(bit'(restricted_item.randomize()), 1);
      `checkd(restricted_item.sparse inside {3, 11}, 1);
      `checkd($countones(restricted_item.two_hot), 2);
      `checkd(restricted_item.two_hot[0], 1);
      if (restricted_item.sparse == 3) restricted_3_seen = 1'b1;
      if (restricted_item.sparse == 11) restricted_11_seen = 1'b1;
    end
    `checkd(restricted_3_seen && restricted_11_seen, 1);

    repeat (10) begin
      `checkd(bit'(soft_item.randomize()), 1);
      `checkd(soft_item.enable, 1);
      `checkd(soft_item.sparse, 7);
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
