// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
   import "DPI-C" function void dpi_finish();

   bit did_finish;
   bit did_more_virtual;
   bit did_more_recursive;

   class BaseFinisher;
      virtual function void finish_now();
      endfunction
   endclass

   class DerivedFinisher extends BaseFinisher;
      virtual function void finish_now();
         did_finish = 1;
         dpi_finish();
         did_more_virtual = 1;
      endfunction
   endclass

   function void recurse(BaseFinisher finisher, int depth);
      if (depth != 0) begin
         recurse(finisher, depth - 1);
      end else begin
         finisher.finish_now();
      end
      did_more_recursive = 1;
   endfunction

   initial begin
      BaseFinisher finisher;
      DerivedFinisher derived;
      derived = new;
      finisher = derived;
      recurse(finisher, 3);
      $stop;
   end

   final begin
      if (!did_finish) $stop;
      if (did_more_virtual) $stop;
      if (did_more_recursive) $stop;
      $display("*-* All Finished *-*");
   end
endmodule
