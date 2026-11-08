// DESCRIPTION: Verilator: Process signatures on library virtual overrides
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package library_process;
  import "DPI-C" function int library_bump(input int value);
  import "DPI-C" pure function int library_pure_bump(input int value);
  import "DPI-C" context function int library_context_bump(input int value);
  import "DPI-C" task library_set(input int value, output int result);
  import "DPI-C" context task library_context_set(input int value, output int result);
  task imported_task_sum(int value, output int result);
    int plain_value;
    int context_value;
    library_set(value, plain_value);
    library_context_set(value, context_value);
    result = plain_value + context_value;
  endtask
  function int imported_sum(int value);
    return library_bump(value) + library_pure_bump(value) + library_context_bump(value);
  endfunction

  class Base;
    virtual function int value();
      return 1;
    endfunction
    virtual function int unused();
      return 3;
    endfunction
  endclass

  class State;
  endclass

  class Machine;
    State current_state;
    event state_changed;
    function new();
      current_state = new;
    endfunction
    virtual function State get_current_state();
      return current_state;
    endfunction
    task activate(State state);
      current_state = state;
      -> state_changed;
    endtask
  endclass

  class Link;
    Machine machine;
    State activate_state;
    bit sent;
    bit has_request;
    bit service_request;
    bit halt_activation;
    function new();
      machine = new;
      activate_state = new;
    endfunction
    task start();
      State state = machine.get_current_state();
      fork
        begin
          fork
            begin
              wait(has_request);
            end
            begin
              wait(!halt_activation);
              state = machine.get_current_state();
              while (state != activate_state) begin
                @(machine.state_changed);
                state = machine.get_current_state();
              end
            end
            begin
              wait(service_request);
              state = machine.get_current_state();
              while (state != activate_state) begin
                @(machine.state_changed);
                state = machine.get_current_state();
              end
            end
          join_any
          disable fork;
        end
      join
      sent = 1;
    endtask
  endclass
endpackage
