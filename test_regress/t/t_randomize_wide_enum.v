// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef enum bit [511:0] {
   WIDE_ZERO = 512'b0,
   WIDE_ONES = {512{1'b1}},
   WIDE_ALT0 = {256{2'b01}},
   WIDE_ALT1 = {256{2'b10}}
} wide_enum_t;

class WideEnumArray;
   rand wide_enum_t values[];

   function new;
      values = new[8];
   endfunction
endclass

module t;
   initial begin
      WideEnumArray obj;
      bit [3:0] seen;
      obj = new;
      seen = '0;
      repeat (100) begin
         if (obj.randomize() == 0) $stop;
         foreach (obj.values[i]) begin
            case (obj.values[i])
              WIDE_ZERO: seen[0] = 1'b1;
              WIDE_ONES: seen[1] = 1'b1;
              WIDE_ALT0: seen[2] = 1'b1;
              WIDE_ALT1: seen[3] = 1'b1;
              default: $stop;
            endcase
         end
      end
      if (seen != 4'b1111) $stop;
      $write("*-* All Finished *-*\n");
      $finish;
   end
endmodule
