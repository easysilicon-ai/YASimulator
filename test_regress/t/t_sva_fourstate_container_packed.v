// DESCRIPTION: Verilator: Four-state packed aggregate elements in dynamic containers
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  typedef struct packed {
    logic [1:0] tag;
    logic [2:0] payload;
  } item_s;
  typedef union packed {
    logic [4:0] raw;
    item_s fields;
  } item_u;
  typedef logic [1:0][2:0] packed_a;
  typedef item_u item_queue_t[$];
  typedef item_s item_assoc_t[int];

  bit clk = 0;
  int phase = 0;
  item_s dynamic_items[];
  item_u queued_items[$];
  item_s associated_items[int];
  packed_a dynamic_packed_arrays[];
  item_s task_output_items[];
  bit task_inputs_ok = 0;
  int hits[5];

  c_dynamic: cover property (@(posedge clk)
      phase == 1 && dynamic_items.size() == 2
      && dynamic_items[0] === item_s'(5'bx01z1)
      && dynamic_items[1].tag === 2'bzx
      && dynamic_items[1].payload === 3'b1x0)
    hits[0]++;
  c_queue: cover property (@(posedge clk)
      phase == 2 && queued_items.size() == 2
      && queued_items[0].raw === 5'bz10x1
      && queued_items[1].fields.tag === 2'bxz
      && queued_items[1].fields.payload === 3'b0z1)
    hits[1]++;
  c_assoc: cover property (@(posedge clk)
      phase == 3 && associated_items.size() == 2
      && associated_items[3] === item_s'(5'b1zx01)
      && associated_items[7].tag === 2'bx1
      && associated_items[7].payload === 3'bz10)
    hits[2]++;
  c_packed_array: cover property (@(posedge clk)
      phase == 4 && dynamic_packed_arrays.size() == 2
      && dynamic_packed_arrays[0] === packed_a'(6'bxz10_zx)
      && dynamic_packed_arrays[1][1] === 3'b1x0
      && dynamic_packed_arrays[1][0] === 3'bz10)
    hits[3]++;
  c_task_ports: cover property (@(posedge clk)
      phase == 5 && task_inputs_ok && task_output_items.size() == 2
      && task_output_items[0] === item_s'(5'bz10x1)
      && task_output_items[1] === item_s'(5'b1xz00))
    hits[4]++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  task automatic check_inputs(
      input item_s dynamic_arg[],
      input item_queue_t queue_arg,
      input item_assoc_t assoc_arg,
      output bit passed
  );
    passed = dynamic_arg.size() == 2
             && dynamic_arg[0] === item_s'(5'bx01z1)
             && dynamic_arg[1] === item_s'(5'bzx1x0)
             && queue_arg.size() == 2
             && queue_arg[0].raw === 5'bz10x1
             && queue_arg[1].raw === 5'bxz0z1
             && assoc_arg.size() == 2
             && assoc_arg[3] === item_s'(5'b1zx01)
             && assoc_arg[7] === item_s'(5'bx1z10);
  endtask

  task automatic drive_output(output item_s dynamic_arg[]);
    dynamic_arg = new[2];
    dynamic_arg[0] = item_s'(5'bz10x1);
    dynamic_arg[1] = item_s'(5'b1xz00);
  endtask

  initial begin
    dynamic_items = new[2];
    dynamic_items[0] = item_s'(5'bx01z1);
    dynamic_items[1] = item_s'(5'b001x0);
    dynamic_items[1].tag = 2'bzx;
    phase = 1;
    tick();

    queued_items.push_back(item_u'(5'bz10x1));
    queued_items.push_back(item_u'(5'b000z1));
    queued_items[1].fields.tag = 2'bxz;
    phase = 2;
    tick();

    associated_items[3] = item_s'(5'b1zx01);
    associated_items[7] = item_s'(5'b01z10);
    associated_items[7].tag = 2'bx1;
    phase = 3;
    tick();

    dynamic_packed_arrays = new[2];
    dynamic_packed_arrays[0] = packed_a'(6'bxz10_zx);
    dynamic_packed_arrays[1] = packed_a'(6'b1x0_001);
    dynamic_packed_arrays[1][0] = 3'bz10;
    phase = 4;
    tick();

    check_inputs(dynamic_items, queued_items, associated_items, task_inputs_ok);
    drive_output(task_output_items);
    phase = 5;
    tick();

    foreach (hits[i]) `checkd(hits[i], 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
