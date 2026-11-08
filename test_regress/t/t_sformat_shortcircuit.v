// DESCRIPTION: Verilator: Formatting temporaries preserve conditional evaluation
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checks(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d: got=%s exp=%s\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Item;
  typedef enum logic [2:0] { A = 1, B = 5 } kind_t;
  string text = "payload";
  kind_t kind = B;
  logic [94:0] data = 95'd65;
endclass

class Formatter;
  Item item;
  int calls = 0;
  function string touch();
    ++calls;
    return $sformatf("%s", item.text);
  endfunction
  function string describe_touch();
    return $sformatf("[%s]", item != null ? $sformatf("%s", touch()) : "nil");
  endfunction
  function string bracket(input string value);
    return {"<", value, ">"};
  endfunction
  function string sequential_touch();
    begin
      string first;
      first = bracket(touch());
      return {first, bracket(touch())};
    end
  endfunction
  function string describe_wide();
    return $sformatf("[%s]", item != null ? $sformatf("%0h", item.data) : "nil");
  endfunction
  function string describe_reverse();
    return $sformatf("%s", item == null ? "nil" : $sformatf("%s", item.text));
  endfunction
  function string describe();
    return $sformatf("{%s|%s}",
                    ((item != null) && (item.text != "")) ? $sformatf("[%s]", item.text) : "nil",
                    (item != null) ? $sformatf("%s", item.kind.name()) : "nil");
  endfunction
  function bit conjunction();
    return item != null && $sformatf("%s", item.text) == "payload";
  endfunction
  function bit disjunction();
    return item == null || $sformatf("%s", item.text) == "payload";
  endfunction
  function bit implication();
    return (item != null) -> ($sformatf("%s", item.text) == "payload");
  endfunction
endclass

class NestedFormatter;
  typedef enum logic [2:0] { A = 1, B = 5 } kind_t;
  kind_t kind = A;
  int condition_calls = 0;
  function string condition_value();
    ++condition_calls;
    return kind.name();
  endfunction
  function bit condition_matches(input string value);
    ++condition_calls;
    return value == "B";
  endfunction
  function bit sequential_conditions();
    sequential_conditions = 0;
    if (condition_matches(condition_value())) sequential_conditions = 1;
    if (condition_matches(condition_value())) sequential_conditions &= 1;
  endfunction
  function string sequential(input kind_t next_kind);
    begin : keep_scope
      kind_t local_kind = kind;
      sequential = $sformatf("<%s>", local_kind.name());
      kind = next_kind;
      sequential = {sequential, $sformatf("<%s>", kind.name())};
    end
  endfunction
  function string uvm_like(input kind_t next_kind);
    begin
      kind_t local_kind;
      local_kind = kind;
      uvm_like = $sformatf("<%s>", local_kind.name());
      kind = next_kind;
      uvm_like = {uvm_like, $sformatf("<%s>", kind.name())};
    end
  endfunction
  function string declaration_init(input kind_t value);
    begin
      string formatted = $sformatf("<%s>", value.name());
      declaration_init = formatted;
    end
  endfunction
  function string case_like(input bit choose_second);
    begin
      kind_t local_kind;
      local_kind = kind;
      case (local_kind)
        B: begin
          if (!choose_second) case_like = $sformatf("<%s>", kind.name());
          if (choose_second) case_like = $sformatf("[%s]", kind.name());
        end
        default: case_like = "other";
      endcase
    end
  endfunction
  function string nested_condition(input bit choose_second);
    if ($sformatf("%s", kind.name()) == "B") begin
      if (!choose_second) nested_condition = $sformatf("<%s>", kind.name());
      if (choose_second) nested_condition = $sformatf("[%s]", kind.name());
    end else begin
      nested_condition = "other";
    end
  endfunction
  function string jump_like(input bit choose_second);
    if (kind != B) return "other";
    if (!choose_second) jump_like = $sformatf("<%s>", kind.name());
    if (choose_second) jump_like = $sformatf("[%s]", kind.name());
  endfunction
endclass

module t;
  Formatter formatter;
  NestedFormatter nested_formatter;
  initial begin
    formatter = new;
    `checks(formatter.describe(), "{nil|nil}");
    `checkh(formatter.conjunction(), 0);
    `checkh(formatter.disjunction(), 1);
    `checks(formatter.describe_touch(), "[nil]");
    `checks(formatter.describe_wide(), "[nil]");
    `checks(formatter.describe_reverse(), "nil");
    `checkh(formatter.implication(), 1);
    `checkh(formatter.calls, 0);
    formatter.item = new;
    `checks(formatter.describe(), "{[payload]|B}");
    `checkh(formatter.conjunction(), 1);
    `checkh(formatter.disjunction(), 1);
    `checks(formatter.describe_touch(), "[payload]");
    `checks(formatter.sequential_touch(), "<payload><payload>");
    `checks(formatter.describe_wide(), "[41]");
    `checks(formatter.describe_reverse(), "payload");
    `checkh(formatter.implication(), 1);
    `checkh(formatter.calls, 3);
    formatter.item = null;
    `checks(formatter.describe(), "{nil|nil}");
    `checks(formatter.describe_touch(), "[nil]");
    `checks(formatter.describe_wide(), "[nil]");
    `checks(formatter.describe_reverse(), "nil");
    `checkh(formatter.implication(), 1);
    `checkh(formatter.calls, 3);
    nested_formatter = new;
    `checks(nested_formatter.sequential(NestedFormatter::B), "<A><B>");
    nested_formatter.kind = NestedFormatter::A;
    `checks(nested_formatter.uvm_like(NestedFormatter::B), "<A><B>");
    `checks(nested_formatter.declaration_init(NestedFormatter::A), "<A>");
    `checks(nested_formatter.case_like(1'b0), "<B>");
    `checks(nested_formatter.case_like(1'b1), "[B]");
    `checks(nested_formatter.nested_condition(1'b0), "<B>");
    `checks(nested_formatter.nested_condition(1'b1), "[B]");
    `checks(nested_formatter.jump_like(1'b0), "<B>");
    `checks(nested_formatter.jump_like(1'b1), "[B]");
    `checkh(nested_formatter.sequential_conditions(), 1);
    `checkh(nested_formatter.condition_calls, 4);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
