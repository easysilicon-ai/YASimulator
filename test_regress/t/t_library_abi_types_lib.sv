// DESCRIPTION: Verilator: Independent library ABI and virtual interface declarations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps

interface LibraryLink;
  bit clk;
  int data;
  clocking monitor_cb @(posedge clk);
    input #0.1 data;
  endclocking
  clocking driver_cb @(posedge clk);
    output #0 data;
  endclocking
endinterface

interface ConfigLink;
  bit clk;
  int data;
endinterface

interface StaticLink;
  bit clk;
  int data;
  clocking monitor_cb @(posedge clk);
    input data;
  endclocking
endinterface

interface CellLink;
  bit [32:0] data;
endinterface

interface CellBank;
  CellLink leaves[3:1]();
  function virtual CellLink get_child(int index);
    case (index)
      2: return CellBank.leaves[2];
      3: return CellBank.leaves[3];
      default: return CellBank.leaves[1];
    endcase
  endfunction
  function virtual CellLink get_fixed_child();
    return $root.t.left_bank.leaves[2];
  endfunction
endinterface

package library_types;
  class CellReader;
    virtual CellBank bank;
    function new(virtual CellBank value);
      bank = value;
    endfunction
    function virtual CellLink get_child(int index);
      return bank.get_child(index);
    endfunction
    function virtual CellLink get_fixed_child();
      return bank.get_fixed_child();
    endfunction
  endclass

  class StaticHolder;
    static virtual StaticLink vif;
  endclass

  class StaticWorker extends StaticHolder;
    task run();
      @(vif.monitor_cb);
      vif.data += 5;
    endtask
  endclass

  class Getter #(
      type T = int
  );
    typedef T Vif;
    Vif vif;

    function new(Vif link);
      vif = link;
    endfunction
    function Vif get();
      return vif;
    endfunction
  endclass

  class Configuration;
    typedef virtual ConfigLink Vif;
    Vif link;
    function new(Vif vif);
      link = vif;
    endfunction
  endclass

  class ConfigReader;
    function int read_data(Configuration cfg);
      return cfg.link.data;
    endfunction
  endclass

  class InterfaceWorker;
    Configuration cfg;
    typedef virtual LibraryLink Vif;
    Vif vif;
    function new(Vif link);
      vif = link;
    endfunction
    function int read_data();
      return vif.data;
    endfunction
    function int read_sampled();
      return vif.monitor_cb.data;
    endfunction
    task run();
      @(vif.monitor_cb);
      vif.data = vif.data + 7;
      @(posedge cfg.link.clk);
      cfg.link.data = cfg.link.data + 3;
    endtask
    task drive(int value);
      @(vif.monitor_cb);
      vif.driver_cb.data <= value;
      @(vif.monitor_cb);
    endtask
  endclass

  class Worker;
    virtual task run();
      fork : workers
        begin
          #1;
        end
        begin
          #2;
        end
      join_any
      disable workers;
    endtask
  endclass
endpackage
