// DESCRIPTION: Verilator: Opaque handles for typed array selection
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

extern "C" void* array_test_handle(const int index_value) {
    static int markers[2] = {};
    return &markers[index_value & 1];
}
