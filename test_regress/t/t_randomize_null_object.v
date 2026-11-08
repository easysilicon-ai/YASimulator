// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
`define check_range(gotv,minv,maxv) do if ((gotv) < (minv) || (gotv) > (maxv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d-%0d\n", `__FILE__,`__LINE__, (gotv), (minv), (maxv)); `stop; end while(0);
// verilog_format: on

class SimpleRandClass;
  rand bit [7:0] value;
  constraint value_con {value > 0 && value < 200;}
  function new();
  endfunction
endclass

module t;
  SimpleRandClass obj;
  int rand_result;
  int receiver_calls;
  SimpleRandClass items[2];
  int item_index;

  function SimpleRandClass get_obj(bit return_null);
    ++receiver_calls;
    return return_null ? null : obj;
  endfunction

  function int choose();
    return get_obj(0).randomize();
  endfunction

  initial begin
    obj = null;
    rand_result = obj.randomize();
    `checkd(rand_result, 0);

    obj = new();
    rand_result = obj.randomize();
    `checkd(rand_result, 1);
    `check_range(obj.value, 1, 199);

    receiver_calls = 0;
    rand_result = get_obj(0).randomize();
    `checkd(rand_result, 1);
    `checkd(receiver_calls, 1);
    rand_result = get_obj(1).randomize();
    `checkd(rand_result, 0);
    `checkd(receiver_calls, 2);
    rand_result = obj.randomize() with { value == 13; };
    `checkd(rand_result, 1);
    `checkd(obj.value, 13);
    `checkd(receiver_calls, 2);
    rand_result = int'((obj.value[6] != 0) && (get_obj(0).randomize() != 0));
    `checkd(rand_result, 0);
    `checkd(receiver_calls, 2);
    rand_result = int'(obj.value[0] || (get_obj(0).randomize() != 0));
    `checkd(rand_result, 1);
    `checkd(receiver_calls, 2);
    rand_result = obj.value[6] ? get_obj(0).randomize() : 19;
    `checkd(rand_result, 19);
    `checkd(receiver_calls, 2);
    rand_result = obj.value[0] ? get_obj(0).randomize() : 19;
    `checkd(rand_result, 1);
    `checkd(receiver_calls, 3);
    rand_result = choose();
    `checkd(rand_result, 1);
    `checkd(receiver_calls, 4);
    for (int i = 0; i < 3; ++i) begin
      rand_result = get_obj(bit'(i)).randomize();
      `checkd(rand_result, 1 - (i & 1));
      `checkd(receiver_calls, 5 + i);
    end
    items[0] = obj;
    items[1] = null;
    item_index = 0;
    rand_result = items[item_index++].randomize() with { value == 53; };
    `checkd(rand_result, 1);
    `checkd(obj.value, 53);
    `checkd(item_index, 1);
    rand_result = items[item_index++].randomize();
    `checkd(rand_result, 0);
    `checkd(item_index, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
