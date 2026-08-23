// DESCRIPTION: Verilator: Verify that public class member variables named
// like Verilator-generated class methods ('clone', 'typeName') are
// privatized, so --public-flat-rw does not produce a C++ redefinition.
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

class Concrete;
  bit clone;
  bit typeName;
  int data;
endclass

virtual class Virt;
  bit clone;  // No clone() generated for virtual classes; still must work
endclass

module t;
  initial begin
    Concrete c;
    c = new;
    c.clone = 1;
    c.typeName = 1;
    c.data = 7;
    if (!c.clone || !c.typeName || c.data != 7) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
