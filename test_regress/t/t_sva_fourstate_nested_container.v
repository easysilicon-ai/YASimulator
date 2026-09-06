// DESCRIPTION: Verilator: Four-state nested dynamic-container storage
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
  typedef logic [3:0] logic4_t;
  typedef logic4_t logic_queue_t[$];
  typedef logic4_t logic_dyn_t[];
  typedef logic4_t logic_assoc_t[string];

  logic_queue_t queue_of_queue[$];
  logic_dyn_t dyn_of_dyn[];
  logic_assoc_t assoc_of_assoc[int];
  logic_queue_t queue_value;
  logic_dyn_t dyn_value;
  logic_assoc_t assoc_value;

  initial begin
    queue_value.push_back(4'b10xz);
    queue_value.push_back(4'bz101);
    queue_of_queue.push_back(queue_value);
    queue_value[0] = 4'b0000;
    `checkd(queue_of_queue.size(), 1);
    `checkd(queue_of_queue[0].size(), 2);
    `checkd(queue_of_queue[0][0] === 4'b10xz, 1);
    `checkd(queue_of_queue[0][1] === 4'bz101, 1);
    queue_of_queue[0][1] = 4'bx01z;
    `checkd(queue_of_queue[0][1] === 4'bx01z, 1);

    dyn_value = new[2];
    dyn_value[0] = 4'b1zx0;
    dyn_value[1] = 4'b0xz1;
    dyn_of_dyn = new[1];
    dyn_of_dyn[0] = dyn_value;
    dyn_value[0] = 4'b0000;
    `checkd(dyn_of_dyn.size(), 1);
    `checkd(dyn_of_dyn[0].size(), 2);
    `checkd(dyn_of_dyn[0][0] === 4'b1zx0, 1);
    `checkd(dyn_of_dyn[0][1] === 4'b0xz1, 1);
    dyn_of_dyn[0][0] = 4'bzzxx;
    `checkd(dyn_of_dyn[0][0] === 4'bzzxx, 1);

    assoc_value["alpha"] = 4'bx10z;
    assoc_value["beta"] = 4'bz011;
    assoc_of_assoc[3] = assoc_value;
    assoc_value["alpha"] = 4'b0000;
    `checkd(assoc_of_assoc.size(), 1);
    `checkd(assoc_of_assoc[3].size(), 2);
    `checkd(assoc_of_assoc[3]["alpha"] === 4'bx10z, 1);
    `checkd(assoc_of_assoc[3]["beta"] === 4'bz011, 1);
    assoc_of_assoc[3]["beta"] = 4'b1x0z;
    `checkd(assoc_of_assoc[3]["beta"] === 4'b1x0z, 1);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
