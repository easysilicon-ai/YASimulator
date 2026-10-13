// DESCRIPTION: Verilator: Separate stable library output groups
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

import stable_lib_pkg::*;

typedef enum logic [1:0] {
  USER_ENUM_ZERO,
  USER_ENUM_ONE,
  USER_ENUM_TWO
} UserEnum;

`ifndef TOP_NAME
`define TOP_NAME t
`endif

interface UserIf;
  logic value;
endinterface

virtual class UserBase;
  pure virtual function int value;
endclass

class UserItem #(
    int N = 0
) extends UserBase;
  function int value;
    return N;
  endfunction
endclass

`ifdef ADD_USER_CLASS
class AddedUserItem;
  function int value;
    return 1;
  endfunction
endclass

class AddedUserCallback extends StableProcessBase;
  task callback;
    $finish;
  endtask
endclass
`endif

module `TOP_NAME (
    input clk
);

  localparam COUNT = 32;
  UserIf user_if();
  StableBase stable_items[$];
  UserBase user_items[$];
  logic [511:0] project_only_state /* verilator public */ = '0;

  always @(posedge clk) project_only_state <= project_only_state + 1'b1;

  initial begin
    automatic virtual UserIf vif = user_if;
    automatic StableRandEnumOwner random_item = new;
    automatic StableTyped#(virtual UserIf) typed_item = new(vif);
    automatic StableWrapper#(virtual UserIf) wrapped_item = new(vif);
    automatic StableVeryWide wide_item = new;
    automatic UserEnum user_enum = USER_ENUM_ONE;
    if (random_item.randomize() == 0) $stop;
    if (user_enum.name() != "USER_ENUM_ONE") $stop;
    typed_item.item.value = 1'b1;
    wrapped_item.wrapped.item.value = 1'b1;
    if (wide_item.differs('0)) $stop;
  end

`ifdef ADD_LIBRARY_SPECIALIZATION
  initial begin
    automatic StableParam#(101) project_specialization = new;
    if (project_specialization.value() != 101) $stop;
  end
`endif

`ifdef ADD_USER_CLASS
  initial begin
    automatic AddedUserCallback callback = new;
    callback.call_callback();
  end
`endif

  generate
    for (genvar i = 0; i < COUNT; ++i) begin
      initial begin
        automatic StableItem #(i) stable_item = new;
        automatic UserItem #(i) user_item = new;
        stable_items.push_back(stable_item);
        user_items.push_back(user_item);
        fork
          stable_item.delayed_check("stable");
        join_none
      end
    end
  endgenerate

endmodule
