// DESCRIPTION: Verilator: Repeated pure predicates preserve logical semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

typedef enum bit [6:0] {IDLE = 0, FIVE = 5, FOURTEEN = 14, TWENTY = 20} code_t;

class Base;
  code_t code;
  logic [6:0] value;
  int calls = 0;
endclass

class Derived extends Base;
  virtual function bit allowed();
    return (code == FOURTEEN) || (code == FOURTEEN) || (code == FIVE) || (code == TWENTY);
  endfunction
  virtual function bit both();
    return (code == FOURTEEN) && (code == FOURTEEN);
  endfunction
  function logic unknown_predicate();
    return (value == 7'd14) || (value == 7'd14);
  endfunction
  function bit bump();
    ++calls;
    return calls == 2;
  endfunction
  function bit side_effect_or();
    return bump() || bump();
  endfunction
  function bit side_effect_and();
    return !bump() && !bump();
  endfunction
  function bit nested_predicate();
    return (bump() == 0) || (bump() == 1);
  endfunction
  function logic [2:0] word();
    ++calls;
    return 3'b101;
  endfunction
  function bit reduced();
    return |word();
  endfunction
  function bit reduced_with_rhs();
    return (|word()) || bump();
  endfunction
endclass

module t;
  int module_calls = 0;
  function automatic bit module_bump(input bit wanted);
    ++module_calls;
    return wanted;
  endfunction
  function automatic bit module_logic();
    return module_bump(0) || module_bump(1);
  endfunction
  initial begin
    Derived obj;
    bit result;
    obj = new;
    result = module_logic();
    `checkd(result, 1);
    `checkd(module_calls, 2);
    for (int i = 0; i < 32; ++i) begin
      obj.code = code_t'(i);
      `checkd(obj.allowed(), i == 14 || i == 5 || i == 20);
      `checkd(obj.both(), i == 14);
    end
    result = obj.side_effect_or();
    `checkd(result, 1);
    `checkd(obj.calls, 2);
    obj.calls = 0;
    result = obj.side_effect_and();
    `checkd(result, 0);
    `checkd(obj.calls, 2);
    obj.calls = 0;
    result = obj.nested_predicate();
    `checkd(result, 1);
    `checkd(obj.calls, 1);
    obj.calls = 0;
    result = obj.reduced();
    `checkd(result, 1);
    `checkd(obj.calls, 1);
    obj.calls = 0;
    result = obj.reduced_with_rhs();
    `checkd(result, 1);
    `checkd(obj.calls, 1);
`ifdef TEST_FOURSTATE
    if ($test$plusargs("fourstate")) begin
      obj.value = 'x;
      `checkd(obj.unknown_predicate(), 1'bx);
      obj.value = 'z;
      `checkd(obj.unknown_predicate(), 1'bx);
    end
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
