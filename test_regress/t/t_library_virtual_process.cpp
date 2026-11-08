// -*- mode: C++; c-file-style: "cc-mode" -*-
// DESCRIPTION: Verilator: Library process arguments must preserve the DPI C ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "svdpi.h"

extern "C" int library_bump(int value) { return value + 3; }
extern "C" int library_pure_bump(int value) { return value + 5; }
extern "C" int library_context_bump(int value) { return svGetScope() ? value + 7 : -1000; }

extern "C" int library_set(int value, int* resultp) {
    *resultp = value + 11;
    return 0;
}
extern "C" int library_context_set(int value, int* resultp) {
    *resultp = svGetScope() ? value + 13 : -1000;
    return 0;
}
