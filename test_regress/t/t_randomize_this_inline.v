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

// Test: 'this' keyword inside inline randomize() with {} constraint blocks.
// 'this' should refer to the object being randomized (IEEE 1800-2023 18.7).

class DataItem;
  rand bit [7:0] value;
  rand bit [7:0] limit;
  constraint default_con {limit inside {[8'd50 : 8'd200]};}
endclass

// Test 4: 'this' in inline constraint called from another class method.
// 'this' must bind to the randomized object, not the calling class.
class Caller;
  rand bit [7:0] own_value;
  function int do_rand(DataItem item);
    return item.randomize() with {
      this.value > 8'd30;
      this.value < 8'd40;
    };
  endfunction
endclass

class InheritedItem extends DataItem;
  rand bit enabled;
  constraint enabled_con {enabled == 1;}

  function int randomize_inherited_value();
    return this.randomize(value) with {value > 8'd0;};
  endfunction
endclass

class InheritedCaller;
  function int randomize_with_local(InheritedItem item, bit [7:0] value = 8'd73);
    return item.randomize() with {value == local::value;};
  endfunction
endclass

class ParamItem #(type T = bit [7:0]);
  rand T value;
endclass

class ParamInheritedItem extends ParamItem #(bit [7:0]);
  rand bit enabled;
endclass

class ParamCaller;
  function int randomize_with_local(ParamInheritedItem item, bit [7:0] value = 8'd91);
    return item.randomize() with {value == local::value;};
  endfunction
endclass

class ShiftItem;
  rand bit [1:0] size;
  rand bit [7:0] addr;
  constraint size_range {size inside {[1:2]};}

  function int randomize_misaligned();
    size = 0;
    return randomize() with {(addr & ((1 << size) - 1)) != 0;};
  endfunction
endclass

module t;
  initial begin
    automatic DataItem item = new();
    automatic Caller caller = new();
    automatic InheritedItem inherited_item = new();
    automatic InheritedCaller inherited_caller = new();
    automatic ParamInheritedItem param_item = new();
    automatic ParamCaller param_caller = new();
    automatic ShiftItem shift_item = new();
    automatic int rand_ok;

    // Test 1: 'this.member' in inline constraint from module-level code
    rand_ok = item.randomize() with {
      this.value > 8'd10;
      this.value < 8'd50;
    };
    `checkd(rand_ok, 1)
    `check_range(item.value, 11, 49)
    `check_range(item.limit, 50, 200)

    // Test 2: multiple 'this.member' references
    rand_ok = item.randomize() with {
      this.value > 8'd20;
      this.value < 8'd30;
    };
    `checkd(rand_ok, 1)
    `check_range(item.value, 21, 29)

    // Test 3: mix of 'this.member' and unqualified member
    rand_ok = item.randomize() with {
      this.value > 8'd5;
      this.value < 8'd100;
      limit > 8'd150;
    };
    `checkd(rand_ok, 1)
    `check_range(item.value, 6, 99)
    `check_range(item.limit, 151, 200)

    // Test 4: 'this' binds to randomized object, not calling class
    rand_ok = caller.do_rand(item);
    `checkd(rand_ok, 1)
    `check_range(item.value, 31, 39)

    // Test 5: an inherited member selected inside a method remains a solver variable.
    rand_ok = inherited_item.randomize();
    `checkd(rand_ok, 1)
    inherited_item.value = 0;
    rand_ok = inherited_item.randomize_inherited_value();
    `checkd(rand_ok, 1)
    `check_range(inherited_item.value, 1, 255)
    `checkd(inherited_item.enabled, 1)

    // Test 6: an inherited field in an inline constraint on another object.
    inherited_item.value = 0;
    rand_ok = inherited_item.randomize() with {value == 8'd42;};
    `checkd(rand_ok, 1)
    `checkd(inherited_item.value, 42)

    // Test 7: local:: must select the caller's variable, not the target field.
    rand_ok = inherited_caller.randomize_with_local(inherited_item);
    `checkd(rand_ok, 1)
    `checkd(inherited_item.value, 73)

    // Test 8: inherited field from a parameterized base class.
    rand_ok = param_caller.randomize_with_local(param_item);
    `checkd(rand_ok, 1)
    `checkd(param_item.value, 91)

    // Test 9: a rand field under a shift remains symbolic in an inline constraint.
    rand_ok = shift_item.randomize_misaligned();
    `checkd(rand_ok, 1)
    `check_range(shift_item.size, 1, 2)
    `checkd((shift_item.addr & ((1 << shift_item.size) - 1)) != 0, 1)

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
