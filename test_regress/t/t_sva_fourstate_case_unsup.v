// DESCRIPTION: Verilator: Four-state procedural case item single-evaluation semantics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface t_wait_if;
  timeunit 1ns;
  timeprecision 1ps;
  logic clk = 1'b0;
  logic rst_n = 1'b1;

  clocking sampled_cb @(posedge clk);
    input #100ps rst_n;
  endclocking
endinterface

module t;
  timeunit 1ns;
  timeprecision 1ps;
  typedef struct packed {
    int sequence_id;
    integer transaction_id;
  } mixed_id_t;

  class wait_holder;
    virtual t_wait_if first_vif;
    virtual t_wait_if second_vif;

    task run();
      wait (first_vif.rst_n && second_vif.rst_n);
    endtask

    task monitor_event();
      forever @(first_vif.rst_n || second_vif.rst_n) begin
        break;
      end
    endtask
  endclass

  class id_source;
    function int get_sequence_id();
      return 17;
    endfunction

    function integer get_transaction_id();
      return 23;
    endfunction
  endclass

  class id_reporter;
    typedef struct packed {
      int sequence_id;
      integer transaction_id;
    } id_pair_t;
    bit [1:0] transaction_tasks[id_pair_t];

    function void report_done(id_source item);
      id_pair_t ids;
      ids.transaction_id = item.get_transaction_id();
      ids.sequence_id = item.get_sequence_id();
      assert (ids.sequence_id == 17);
      assert (ids.transaction_id == 23);
      transaction_tasks[ids] = 2'b11;
      assert (transaction_tasks.exists(ids));
    endfunction
  endclass

  t_wait_if first_if();
  t_wait_if second_if();
  wait_holder holder;
  id_source source;
  id_reporter reporter;
  mixed_id_t mixed_id;
  int unsigned clog2_value;
  logic [3:0] selector;
  int result3;
  int result4;
  int side_effects = 0;
  int fourstate_side_effects = 0;
  logic [12:0] onehot_items;
  logic wait_a = 1'b1;
  logic wait_b = 1'b1;
  logic [31:0] narrow_output;
  logic constant_toggle;

  assign constant_toggle = 1'b0;

  function automatic bit [3:0] impure_item(input bit [3:0] value);
    side_effects++;
    return value;
  endfunction

  function automatic logic [3:0] impure_fourstate_item(input logic [3:0] value);
    fourstate_side_effects++;
    return value;
  endfunction

  function automatic int unsigned safe_clog2(input int unsigned value);
    return value == 1 ? 1 : $clog2(value);
  endfunction

  function automatic integer fourstate_clog2(input integer value);
    return value == 1 ? 1 : $clog2(value);
  endfunction

  function automatic bit write_wide(output logic [63:0] value);
    value = 64'h0123_4567_89ab_cdef;
    return 1'b1;
  endfunction

  function automatic void fill_id(id_source item);
    mixed_id_t ids;
    ids.transaction_id = item.get_transaction_id();
    ids.sequence_id = item.get_sequence_id();
    assert (ids.sequence_id == 17);
    assert (ids.transaction_id == 23);
  endfunction

  initial begin
    selector = 4'b0010;
    case (selector)
      impure_item(4'b0001): result4 = 1;
      impure_item(4'b0010): result4 = 2;
      impure_item(4'b0011): result4 = 3;
      default: result4 = 0;
    endcase
    assert (result4 == 2);
    assert (side_effects == 2);

    // Once an earlier item matches, later impure item expressions remain unevaluated.
    case (selector)
      4'b0010: result3 = 10;
      impure_item(4'b0010): result3 = 11;
      default: result3 = 12;
    endcase
    assert (result3 == 10);
    assert (side_effects == 2);

    // A four-state function result carries its value and X/Z masks through one shared call.
    selector = 4'bx001;
    case (selector)
      (impure_fourstate_item(4'bx001) ^ 4'b0000): result4 = 20;
      default: result4 = 21;
    endcase
    assert (result4 == 20);
    assert (fourstate_side_effects == 1);

    // Generated register blocks commonly use a one-hot case whose item expressions select
    // individual bits from a four-state vector.
    onehot_items = 13'b0000000000100;
    case (1'b1)
      onehot_items[0]: result3 = 30;
      onehot_items[2]: result3 = 32;
      default: result3 = 31;
    endcase
    assert (result3 == 32);

    // Four-state short-circuit lowering may need item-local calculations in a wait condition.
    wait (wait_a && wait_b);

    // Virtual-interface member reads are lowered through expression-statement wrappers.
    holder = new;
    holder.first_vif = first_if;
    holder.second_vif = second_if;
    holder.run();

    // A two-state member may be selected from a packed aggregate containing four-state members.
    mixed_id.sequence_id = 17;
    mixed_id.transaction_id = 23;
    assert (mixed_id.sequence_id == 17);
    assert (mixed_id.transaction_id == 23);

    source = new;
    fill_id(source);
    reporter = new;
    reporter.report_done(source);

    // The integer-valued math system function remains two-state in four-state mode.
    clog2_value = $urandom_range(8, 8);
    assert (safe_clog2(clog2_value) == 3);
    assert (fourstate_clog2(clog2_value) == 3);

    // Widthing wraps a differently sized output actual in AstResizeLValue.  Both A/B planes
    // must retain that lvalue wrapper until task lowering performs the copy-out.
    assert (write_wide(narrow_output));
    assert (narrow_output == 32'h89ab_cdef);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
