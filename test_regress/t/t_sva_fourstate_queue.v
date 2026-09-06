// DESCRIPTION: Verilator: Four-state queue element storage and mutation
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
  bit clk = 0;
  int phase = 0;
  logic [3:0] queue[$];
  logic [3:0] popped;
  bit [3:0] popped_bit;
  logic [2:0] index;
  int hits[14];
  int index_calls = 0;
  int payload_calls = 0;

  function automatic int impure_index;
    index_calls++;
    return 1;
  endfunction

  function automatic logic [3:0] impure_payload;
    payload_calls++;
    return 4'bx0z1;
  endfunction

  c_empty: cover property (@(posedge clk)
      phase == 1 && queue.size() == 0 && $isunknown(queue[0]))
    hits[0]++;
  c_push: cover property (@(posedge clk)
      phase == 2 && queue.size() == 3
      && queue[0] === 4'bz101 && queue[1] === 4'b10xz && queue[2] === 4'b0101)
    hits[1]++;
  c_write: cover property (@(posedge clk)
      phase == 3 && queue[1] === 4'bzx10)
    hits[2]++;
  c_unknown_read: cover property (@(posedge clk)
      phase == 4 && $isunknown(queue[index]))
    hits[3]++;
  c_unknown_write: cover property (@(posedge clk)
      phase == 5 && queue.size() == 3 && queue[1] === 4'bzx10)
    hits[4]++;
  c_insert: cover property (@(posedge clk)
      phase == 6 && queue.size() == 4
      && queue[1] === 4'b1x0z && queue[2] === 4'bzx10)
    hits[5]++;
  c_erase: cover property (@(posedge clk)
      phase == 7 && queue.size() == 3
      && queue[0] === 4'bz101 && queue[1] === 4'b1x0z && queue[2] === 4'b0101)
    hits[6]++;
  c_pop_front: cover property (@(posedge clk)
      phase == 8 && popped === 4'bz101 && queue.size() == 2
      && queue[0] === 4'b1x0z)
    hits[7]++;
  c_pop_back: cover property (@(posedge clk)
      phase == 9 && popped === 4'bx11z && queue.size() == 2
      && queue[0] === 4'b1x0z && queue[1] === 4'b0101)
    hits[8]++;
  c_back_index: cover property (@(posedge clk)
      phase == 10 && queue[$] === 4'b0101)
    hits[9]++;
  c_back_write: cover property (@(posedge clk)
      phase == 11 && queue[$] === 4'bzx11)
    hits[10]++;
  c_discarded_pop: cover property (@(posedge clk)
      phase == 12 && queue.size() == 1 && queue[0] === 4'bzx11)
    hits[11]++;
  c_twostate_pop: cover property (@(posedge clk)
      phase == 13 && queue.size() == 0 && $isunknown(queue[0]))
    hits[12]++;
  c_delete: cover property (@(posedge clk)
      phase == 14 && queue.size() == 0 && $isunknown(queue[0]))
    hits[13]++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  initial begin
    phase = 1;
    tick();

    queue.push_back(4'b10xz);
    queue.push_front(4'bz101);
    queue.push_back(4'b0101);
    phase = 2;
    tick();

    queue[1] = 4'bzx10;
    phase = 3;
    tick();

    index = 3'bx;
    phase = 4;
    tick();

    queue[index] = 4'b1111;
    phase = 5;
    tick();

    queue.insert(impure_index(), 4'b1x0z);
    phase = 6;
    tick();

    queue.delete(2);
    phase = 7;
    tick();

    popped = queue.pop_front();
    phase = 8;
    tick();

    queue.push_back(4'bx11z);
    popped = queue.pop_back();
    phase = 9;
    tick();

    phase = 10;
    tick();

    queue[$] = 4'bzx11;
    phase = 11;
    tick();

    queue.pop_front();
    phase = 12;
    tick();

    popped_bit = queue.pop_back();
    phase = 13;
    tick();

    queue.push_back(impure_payload());
    queue.delete();
    phase = 14;
    tick();

    `checkd(index_calls, 1);
    `checkd(payload_calls, 1);
    foreach (hits[i]) `checkd(hits[i], 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
