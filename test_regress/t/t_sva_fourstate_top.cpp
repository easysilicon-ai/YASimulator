// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: Four-state top-level A/B C++ ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>

#include VM_PREFIX_INCLUDE

static void check(bool condition, const char* message) {
    if (!condition) VL_FATAL_MT(__FILE__, __LINE__, "", message);
}

int main(int argc, char** argv) {
    VerilatedContext context;
    context.commandArgs(argc, argv);
    VM_PREFIX top{&context};

    // The public four-state ABI exposes the canonical A plane under the original port name and
    // the B plane under the __Vxz suffix. A known-value write updates A and clears B.
    top.in1 = 1;
    top.in1__Vxz = 1;
    top.in33 = 0x1'01234567ULL;
    top.in33__Vxz = 0x1'00000001ULL;
    top.in65[0] = 0x01234567U;
    top.in65[1] = 0x89abcdefU;
    top.in65[2] = 1U;
    top.in65__Vxz[0] = 1U;
    top.in65__Vxz[1] = 0x80000000U;
    top.in65__Vxz[2] = 1U;
    top.io7 = 0x35U;
    top.io7__Vxz = 0x0cU;
    top.eval();
    check(top.out1 == top.in1 && top.out1__Vxz == top.in1__Vxz, "scalar X round-trip");
    check(top.out33 == top.in33 && top.out33__Vxz == top.in33__Vxz, "33-bit X/Z round-trip");
    for (int word = 0; word < 3; ++word) {
        check(top.out65[word] == top.in65[word], "65-bit A-plane round-trip");
        check(top.out65__Vxz[word] == top.in65__Vxz[word], "65-bit B-plane round-trip");
    }
    check(top.io7_observed == top.io7 && top.io7_observed__Vxz == top.io7__Vxz,
          "inout X/Z round-trip");

    top.in1 = 0;
    top.in1__Vxz = 0;
    top.in33 = 0x1'15555555ULL;
    top.in33__Vxz = 0;
    top.in65[0] = 0x76543210U;
    top.in65[1] = 0xfedcba98U;
    top.in65[2] = 0U;
    top.in65__Vxz[0] = 0;
    top.in65__Vxz[1] = 0;
    top.in65__Vxz[2] = 0;
    top.io7 = 0x52U;
    top.io7__Vxz = 0;
    top.eval();
    check(top.out1 == 0 && top.out1__Vxz == 0, "known scalar clears stale B");
    check(top.out33 == top.in33 && top.out33__Vxz == 0, "known 33-bit value clears stale B");
    for (int word = 0; word < 3; ++word) {
        check(top.out65[word] == top.in65[word], "known 65-bit A-plane round-trip");
        check(top.out65__Vxz[word] == 0, "known 65-bit value clears stale B");
    }
    check(top.io7_observed == top.io7 && top.io7_observed__Vxz == 0,
          "known inout value clears stale B");

    top.final();
    VL_PRINTF("*-* All Finished *-*\n");
    return 0;
}
