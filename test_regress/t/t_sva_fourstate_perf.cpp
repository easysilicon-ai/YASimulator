// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: Four-state known-value performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>

#ifndef VM_PREFIX
#define VM_PREFIX Vt_sva_fourstate_perf
#define VM_PREFIX_INCLUDE "Vt_sva_fourstate_perf.h"
#endif
#include VM_PREFIX_INCLUDE

#include <array>
#include <cstdlib>
#include <cstring>
#include <vector>

static void tick(VM_PREFIX& top) {
    top.clk = 0;
    top.eval();
    top.clk = 1;
    top.eval();
}

int main(int argc, char** argv) {
    VerilatedContext context;
    context.commandArgs(argc, argv);
    uint64_t cycles = 1000;
    for (int arg = 1; arg < argc; ++arg) {
        if (std::strncmp(argv[arg], "+cycles=", 8) == 0) {
            cycles = std::strtoull(argv[arg] + 8, nullptr, 10);
        }
    }

    struct Stimulus final {
        uint32_t addr = 0;
        std::array<uint32_t, 9> data{};
#ifdef VL_FOURSTATE_XZ_BENCH
        std::array<uint32_t, 9> dataXZ{};
#endif
    };
    constexpr size_t kStimulusCount = 4096;
    std::vector<Stimulus> stimuli(kStimulusCount);
    uint32_t state = 0x13579bdfU;
#ifdef VL_FOURSTATE_XZ_BENCH
    bool sawInputX = false;
    bool sawInputZ = false;
#endif
    for (Stimulus& stimulus : stimuli) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        stimulus.addr = state & 63U;
        for (int word = 0; word < 9; ++word) {
            state = state * 1664525U + 1013904223U;
            stimulus.data[word] = state;
#ifdef VL_FOURSTATE_XZ_BENCH
            // Keep both X and Z in the B plane while varying the A plane deterministically.
            const uint32_t unknown = state & (state >> 3) & (state >> 7);
            const uint32_t zBits = unknown & (state >> 1);
            stimulus.data[word] = (stimulus.data[word] | (unknown & ~zBits)) & ~zBits;
            stimulus.dataXZ[word] = unknown;
            sawInputX |= (unknown & ~zBits) != 0;
            sawInputZ |= zBits != 0;
#endif
        }
        stimulus.data[8] &= 1U;
#ifdef VL_FOURSTATE_XZ_BENCH
        stimulus.dataXZ[8] &= 1U;
#endif
    }

    VM_PREFIX top{&context};
    top.rst = 1;
    top.addr_i = 0;
    for (int word = 0; word < 9; ++word) top.data_i[word] = 0;
#ifdef VL_FOURSTATE_BENCH
    for (int word = 0; word < 9; ++word) top.data_i__Vxz[word] = 0;
#endif
    tick(top);
    top.rst = 0;

    uint32_t checksum = 0;
#ifdef VL_FOURSTATE_XZ_BENCH
    uint32_t xzChecksum = 0;
    bool sawUnknown = false;
#endif
    for (uint64_t cycle = 0; cycle < cycles; ++cycle) {
        const Stimulus& stimulus = stimuli[cycle % kStimulusCount];
        top.addr_i = stimulus.addr;
        for (int word = 0; word < 9; ++word) {
            top.data_i[word] = stimulus.data[word];
#ifdef VL_FOURSTATE_XZ_BENCH
            top.data_i__Vxz[word] = stimulus.dataXZ[word];
#endif
        }
        tick(top);
        checksum ^= top.data_o[cycle % 9];
#ifdef VL_FOURSTATE_XZ_BENCH
        xzChecksum ^= top.data_o__Vxz[cycle % 9];
        sawUnknown |= top.data_o__Vxz[cycle % 9] != 0;
#endif
    }
#ifdef VL_FOURSTATE_XZ_BENCH
    if (!sawInputX || !sawInputZ || !sawUnknown) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "X/Z workload did not exercise both X and Z");
    }
    if (cycles == 1000 && (checksum != 0xfffffffeU || xzChecksum != 0xfffffffeU)) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "X/Z workload checksum mismatch");
    }
#elif defined(VL_FOURSTATE_BENCH)
    for (int word = 0; word < 9; ++word) {
        if (top.data_o__Vxz[word]) {
            VL_FATAL_MT(__FILE__, __LINE__, "", "known-value workload produced X/Z");
        }
    }
#endif
#ifndef VL_FOURSTATE_XZ_BENCH
    if (cycles == 1000 && checksum != 0x0f8d00a0U) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "known-value workload checksum mismatch");
    }
#endif
    top.final();
#ifdef VL_FOURSTATE_XZ_BENCH
    VL_PRINTF("cycles=%" PRIu64 " checksum=%08x/%08x\n", cycles, checksum, xzChecksum);
#else
    VL_PRINTF("cycles=%" PRIu64 " checksum=%08x\n", cycles, checksum);
#endif
    VL_PRINTF("*-* All Finished *-*\n");
    return 0;
}
