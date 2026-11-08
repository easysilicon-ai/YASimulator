// DESCRIPTION: Verilator: Deep-block helpers preserve function arguments
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

class Cls;
  int calls = 0;
  function bit check(input string name, input bit [94:0] value, input int index);
    int count;
    count = index;
    if (name == "value") begin
      if (index == 3) begin
        if (value[3]) begin
          ++calls;
          count += calls;
          check = 1'b1;
        end else begin
          check = 1'b0;
        end
      end else begin
        check = 1'b0;
      end
    end else begin
      check = 1'b0;
    end
    if (name == "value") `checkd(count, index + calls);
  endfunction

  function bit check_process(input int index, input process expected);
    if (index > 0) begin
      if (index < 4) begin
        if (index == 3) begin
          ++calls;
          check_process = (process::self() == expected);
        end else begin
          check_process = 0;
        end
      end else begin
        check_process = 0;
      end
    end else begin
      check_process = 0;
    end
  endfunction

  function bit check_refs(const ref string name, const ref bit [94:0] value,
                          input real scale, input chandle handle);
    check_refs = 0;
    if (name == "value") begin
      if (value[3]) begin
        if (scale == 2.5) begin
          check_refs = handle == null;
        end
      end
    end
  endfunction

  function logic [94:0] check_logic(input int index, input logic [94:0] payload);
    check_logic = '0;
    if (index > 0) begin
      if (index < 4) begin
        if (index == 3) begin
          check_logic = payload;
        end
      end
    end
  endfunction

  function int plain_return(input int index);
    if (index == 0) return 11;
    if (index > 0) begin
      if (index < 4) begin
        if (index == 3) begin
          return 23;
        end
      end
    end
    return 31;
  endfunction

  function int with_deep(input int values[$]);
    int found_values[$];
    with_deep = 0;
    if (values.size() > 0) begin
      if (values.size() < 8) begin
        if (values[0] == 1) begin
          found_values = values.find(item) with (item == 3);
          with_deep = found_values.size();
        end
      end
    end
  endfunction

  task delayed_check(input int index, output int result);
    result = 0;
    if (index > 0) begin
      if (index < 4) begin
        if (index == 3) begin
          #1;
          ++calls;
          result = calls;
        end
      end
    end
  endtask

  task early_return(input int index, output int result);
    result = 0;
    if (index == 0) return;
    for (int i = 0; i < index; ++i) begin
      if (i == 1) continue;
      if (i == 3) break;
      result += i;
    end
    if (index > 0) begin
      if (index < 4) begin
        if (index == 3) begin
          #1;
          ++calls;
          result = calls;
        end
      end
    end
  endtask

  function void finish_deep(input int index);
    if (index > 0) begin
      if (index < 4) begin
        if (index == 3) begin
          ++calls;
          $finish;
        end
      end
    end
    calls = 100;
  endfunction
endclass

module t;
  Cls obj;
  initial begin
    process caller;
    int result;
    string name;
    bit [94:0] value;
    logic [94:0] logic_value;
    logic [94:0] logic_result;
    int values[$];
    obj = new;
    caller = process::self();
    name = "value";
    value = 95'h8;
    `checkd(obj.check_refs(name, value, 2.5, null), 1);
    `checkd(obj.check_refs(name, value, 1.5, null), 0);
    logic_value = 95'h123456789abcdef;
    logic_result = obj.check_logic(3, logic_value);
    `checkd(logic_result, logic_value);
    `checkd(obj.plain_return(0), 11);
    `checkd(obj.plain_return(3), 23);
    `checkd(obj.plain_return(5), 31);
    values = '{1, 3, 3, 4};
    `checkd(obj.with_deep(values), 2);
    if ($test$plusargs("fourstate")) begin
      logic_value = {31'hx, 32'hz, 32'h12345678};
      logic_result = obj.check_logic(3, logic_value);
      `checkd(logic_result, logic_value);
      `checkd($isunknown(logic_result), 1);
    end
    repeat (3) begin
      `checkd(obj.check("value", 95'h8, 3), 1);
      `checkd(obj.check("other", 95'h8, 3), 0);
    end
    `checkd(obj.calls, 3);
    `checkd(obj.check_process(3, caller), 1);
    `checkd(obj.calls, 4);
    obj.delayed_check(3, result);
    `checkd(result, 5);
    `checkd(obj.calls, 5);
    obj.early_return(0, result);
    `checkd(result, 0);
    `checkd(obj.calls, 5);
    obj.early_return(3, result);
    `checkd(result, 6);
    `checkd(obj.calls, 6);
    obj.finish_deep(3);
    `stop;
  end
  final begin
    `checkd(obj.calls, 7);
    $write("*-* All Finished *-*\n");
  end
endmodule
