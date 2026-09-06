// DESCRIPTION: Verilator: Four-state associative-array element storage and mutation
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
  typedef logic [3:0] byte_assoc_t[bit [7:0]];

  class Holder;
    logic [3:0] data[string];
  endclass

  bit clk = 0;
  int phase = 0;
  byte_assoc_t values;
  byte_assoc_t copied;
  byte_assoc_t port_value;
  logic [3:0] names[string];
  logic [3:0] patterned[string];
  logic [3:0] indexed[logic [3:0]];
  logic [3:0] bad_index;
  Holder holder;
  int hits[18];
  int key_calls = 0;
  int string_key_calls = 0;
  int unknown_key_calls = 0;

  function automatic bit [7:0] impure_key;
    key_calls++;
    return 8'h03;
  endfunction

  function automatic string impure_string_key;
    string_key_calls++;
    return "alpha";
  endfunction

  function automatic logic [3:0] impure_unknown_key;
    unknown_key_calls++;
    return 4'bx;
  endfunction

  c_empty: cover property (@(posedge clk)
      phase == 1 && values.size() == 0 && $isunknown(values[8'h55]))
    hits[0]++;
  c_store: cover property (@(posedge clk)
      phase == 2 && values.size() == 2
      && values[8'h03] === 4'b10xz && values[8'h07] === 4'bz101)
    hits[1]++;
  c_overwrite: cover property (@(posedge clk)
      phase == 3 && values.size() == 2 && values[8'h03] === 4'bzx10)
    hits[2]++;
  c_delete: cover property (@(posedge clk)
      phase == 4 && values.size() == 1 && !values.exists(8'h07)
      && $isunknown(values[8'h07]))
    hits[3]++;
  c_copy: cover property (@(posedge clk)
      phase == 5 && copied.size() == 1 && copied[8'h03] === 4'bzx10)
    hits[4]++;
  c_clear: cover property (@(posedge clk)
      phase == 6 && values.size() == 0 && $isunknown(values[8'h03])
      && copied[8'h03] === 4'bzx10)
    hits[5]++;
  c_string: cover property (@(posedge clk)
      phase == 7 && names.size() == 2
      && names["alpha"] === 4'bx001 && names["beta"] === 4'b10z1)
    hits[6]++;
  c_string_delete: cover property (@(posedge clk)
      phase == 8 && names.size() == 1 && $isunknown(names["alpha"])
      && names["beta"] === 4'b10z1)
    hits[7]++;
  c_string_clear: cover property (@(posedge clk)
      phase == 9 && names.size() == 0 && $isunknown(names["beta"]))
    hits[8]++;
  c_invalid_read: cover property (@(posedge clk)
      phase == 10 && indexed.size() == 1 && indexed[4'h2] === 4'bz01x
      && $isunknown(indexed[bad_index]))
    hits[9]++;
  c_invalid_write: cover property (@(posedge clk)
      phase == 11 && indexed.size() == 1 && indexed[4'h2] === 4'bz01x)
    hits[10]++;
  c_task_copy: cover property (@(posedge clk)
      phase == 12 && copied[8'h03] === 4'bzx10)
    hits[11]++;
  c_class: cover property (@(posedge clk)
      phase == 13 && holder.data.size() == 1 && holder.data["member"] === 4'b1xz0)
    hits[12]++;
  c_pattern: cover property (@(posedge clk)
      phase == 14 && patterned.size() == 1
      && patterned["known"] === 4'b10xz && patterned["missing"] === 4'bz0x1)
    hits[13]++;
  c_pattern_delete: cover property (@(posedge clk)
      phase == 15 && patterned.size() == 0
      && patterned["known"] === 4'bz0x1 && patterned["other"] === 4'bz0x1)
    hits[14]++;
  c_task_output: cover property (@(posedge clk)
      phase == 16 && port_value.size() == 1 && port_value[8'h11] === 4'bx01z)
    hits[15]++;
  c_task_inout: cover property (@(posedge clk)
      phase == 17 && port_value.size() == 2
      && port_value[8'h11] === 4'bx01z && port_value[8'h22] === 4'b1zx0)
    hits[16]++;
  c_task_ref: cover property (@(posedge clk)
      phase == 18 && port_value.size() == 2
      && port_value[8'h11] === 4'bz111 && port_value[8'h22] === 4'b1zx0)
    hits[17]++;

  task automatic tick;
    #1 clk = 1;
    #1 clk = 0;
  endtask

  task automatic check_copy(input byte_assoc_t arg);
    byte_assoc_t local_copy;
    local_copy = arg;
    `checkd(local_copy.size(), 1);
    `checkd(local_copy[8'h03] === 4'bzx10, 1);
    local_copy[8'h03] = 4'bx111;
    `checkd(arg[8'h03] === 4'bzx10, 1);
  endtask

  task automatic drive_output(output byte_assoc_t arg);
    arg.delete();
    arg[8'h11] = 4'bx01z;
  endtask

  task automatic update_inout(inout byte_assoc_t arg);
    arg[8'h22] = 4'b1zx0;
  endtask

  task automatic update_ref(ref byte_assoc_t arg);
    arg[8'h11] = 4'bz111;
  endtask

  initial begin
    phase = 1;
    tick();

    values[8'h03] = 4'b10xz;
    values[8'h07] = 4'bz101;
    phase = 2;
    tick();

    values[8'h03] = 4'bzx10;
    phase = 3;
    tick();

    values.delete(8'h07);
    phase = 4;
    tick();

    copied = values;
    phase = 5;
    tick();

    values.delete();
    phase = 6;
    tick();

    names["alpha"] = 4'bx001;
    names["beta"] = 4'b10z1;
    phase = 7;
    tick();

    names.delete(impure_string_key());
    phase = 8;
    tick();

    names.delete();
    phase = 9;
    tick();

    indexed[4'h2] = 4'bz01x;
    bad_index = 4'bx;
    phase = 10;
    tick();

    indexed[bad_index] = 4'b1111;
    phase = 11;
    tick();

    check_copy(copied);
    phase = 12;
    tick();

    holder = new;
    holder.data["member"] = 4'b1xz0;
    phase = 13;
    tick();

    patterned = '{"known": 4'b10xz, default: 4'bz0x1};
    phase = 14;
    tick();

    patterned.delete("known");
    phase = 15;
    tick();

    drive_output(port_value);
    phase = 16;
    tick();

    update_inout(port_value);
    phase = 17;
    tick();

    update_ref(port_value);
    phase = 18;
    tick();

    `checkd(copied[impure_key()] === 4'bzx10, 1);
    `checkd(key_calls, 1);
    `checkd($isunknown(indexed[impure_unknown_key()]), 1);
    `checkd(string_key_calls, 1);
    `checkd(unknown_key_calls, 1);
    foreach (hits[i]) `checkd(hits[i], 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
