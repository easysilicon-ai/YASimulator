// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: Four-state fixed-memory performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>

#ifndef VM_PREFIX
#define VM_PREFIX Vt_sva_fourstate_perf_memory
#define VM_PREFIX_INCLUDE "Vt_sva_fourstate_perf_memory.h"
#endif
#include VM_PREFIX_INCLUDE

#include <array>
#include <cstdlib>
#include <cstring>
#include <vector>

static void mix(uint32_t& checksum, uint32_t value) {
    checksum = (checksum << 5) | (checksum >> 27);
    checksum ^= value + 0x9e3779b9U;
}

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
        uint16_t addr = 0;
        bool write = false;
        std::array<uint32_t, 9> data{};
#ifdef VL_FOURSTATE_BENCH
        std::array<uint32_t, 9> dataXZ{};
#endif
    };
    constexpr size_t kStimulusCount = 8192;
    std::vector<Stimulus> stimuli(kStimulusCount);
    uint32_t state = 0x1badf00dU;
#ifdef VL_FOURSTATE_XZ_BENCH
    bool sawInputX = false;
    bool sawInputZ = false;
#endif
    for (size_t index = 0; index < stimuli.size(); ++index) {
        Stimulus& stimulus = stimuli[index];
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        stimulus.addr = (index & 1U) ? static_cast<uint16_t>(state & 4095U)
                                     : static_cast<uint16_t>(index & 4095U);
        stimulus.write = index % 5U != 0;
        for (int word = 0; word < 9; ++word) {
            state = state * 1664525U + 1013904223U;
            stimulus.data[word] = state;
#ifdef VL_FOURSTATE_XZ_BENCH
            const uint32_t unknown = state & (state >> 3) & (state >> 7);
            const uint32_t zBits = unknown & (state >> 1);
            stimulus.data[word] = (stimulus.data[word] | (unknown & ~zBits)) & ~zBits;
            stimulus.dataXZ[word] = unknown;
            sawInputX |= (unknown & ~zBits) != 0;
            sawInputZ |= zBits != 0;
#endif
        }
        stimulus.data[8] &= 1U;
#ifdef VL_FOURSTATE_BENCH
        stimulus.dataXZ[8] &= 1U;
#endif
    }

    VM_PREFIX top{&context};
    top.clk = 0;
    top.we_i = 0;
    top.addr_i = 0;
    for (int word = 0; word < 9; ++word) {
        top.data_i[word] = 0;
#ifdef VL_FOURSTATE_BENCH
        top.data_i__Vxz[word] = 0;
#endif
    }
    top.eval();

#ifndef VL_FOURSTATE_PERF_ONLY
    std::array<uint32_t, 16> ref8{};
    std::array<uint32_t, 256> ref32{};
    std::vector<std::array<uint32_t, 3>> ref65(1024);
    std::vector<std::array<uint32_t, 9>> ref257(4096);
#ifdef VL_FOURSTATE_BENCH
    std::array<uint32_t, 16> ref8XZ{};
    std::array<uint32_t, 256> ref32XZ{};
    std::vector<std::array<uint32_t, 3>> ref65XZ(1024);
    std::vector<std::array<uint32_t, 9>> ref257XZ(4096);
#endif
#endif
    uint32_t checksum = 0;
#ifdef VL_FOURSTATE_BENCH
    uint32_t xzChecksum = 0;
    bool sawOutputX = false;
    bool sawOutputZ = false;
#endif

    for (uint64_t cycle = 0; cycle < cycles; ++cycle) {
        const Stimulus& stimulus = stimuli[cycle % stimuli.size()];
        top.we_i = stimulus.write;
        top.addr_i = stimulus.addr;
        for (int word = 0; word < 9; ++word) {
            top.data_i[word] = stimulus.data[word];
#ifdef VL_FOURSTATE_BENCH
            top.data_i__Vxz[word] = stimulus.dataXZ[word];
#endif
        }
        tick(top);

#ifndef VL_FOURSTATE_PERF_ONLY
        if (stimulus.write) {
            ref8[stimulus.addr & 15U] = stimulus.data[0] & 0xffU;
            ref32[stimulus.addr & 255U] = stimulus.data[0];
            for (int word = 0; word < 3; ++word) {
                ref65[stimulus.addr & 1023U][word]
                    = stimulus.data[word] & (word == 2 ? 1U : 0xffffffffU);
            }
            for (int word = 0; word < 9; ++word) {
                ref257[stimulus.addr][word] = stimulus.data[word] & (word == 8 ? 1U : 0xffffffffU);
            }
#ifdef VL_FOURSTATE_BENCH
            ref8XZ[stimulus.addr & 15U] = stimulus.dataXZ[0] & 0xffU;
            ref32XZ[stimulus.addr & 255U] = stimulus.dataXZ[0];
            for (int word = 0; word < 3; ++word) {
                ref65XZ[stimulus.addr & 1023U][word]
                    = stimulus.dataXZ[word] & (word == 2 ? 1U : 0xffffffffU);
            }
            for (int word = 0; word < 9; ++word) {
                ref257XZ[stimulus.addr][word]
                    = stimulus.dataXZ[word] & (word == 8 ? 1U : 0xffffffffU);
            }
#endif
        }
        bool referenceOk = top.rdata8_o == ref8[stimulus.addr & 15U]
                           && top.rdata32_o == ref32[stimulus.addr & 255U];
        for (int word = 0; word < 3; ++word) {
            referenceOk &= top.rdata65_o[word] == ref65[stimulus.addr & 1023U][word];
        }
        for (int word = 0; word < 9; ++word) {
            referenceOk &= top.rdata257_o[word] == ref257[stimulus.addr][word];
        }
#ifdef VL_FOURSTATE_BENCH
        referenceOk &= top.rdata8_o__Vxz == ref8XZ[stimulus.addr & 15U]
                       && top.rdata32_o__Vxz == ref32XZ[stimulus.addr & 255U];
        for (int word = 0; word < 3; ++word) {
            referenceOk &= top.rdata65_o__Vxz[word] == ref65XZ[stimulus.addr & 1023U][word];
        }
        for (int word = 0; word < 9; ++word) {
            referenceOk &= top.rdata257_o__Vxz[word] == ref257XZ[stimulus.addr][word];
        }
#endif
        if (!referenceOk) {
            VL_FATAL_MT(__FILE__, __LINE__, "", "fixed-memory result disagrees with reference");
        }
#endif

        mix(checksum, top.rdata8_o);
        mix(checksum, top.rdata32_o);
        for (int word = 0; word < 3; ++word) mix(checksum, top.rdata65_o[word]);
        for (int word = 0; word < 9; ++word) mix(checksum, top.rdata257_o[word]);
#ifdef VL_FOURSTATE_BENCH
        const auto observeXZ
            = [&sawOutputX, &sawOutputZ, &xzChecksum](uint32_t aval, uint32_t bval) {
                  mix(xzChecksum, bval);
                  sawOutputX |= (aval & bval) != 0;
                  sawOutputZ |= (~aval & bval) != 0;
              };
        observeXZ(top.rdata8_o, top.rdata8_o__Vxz);
        observeXZ(top.rdata32_o, top.rdata32_o__Vxz);
        for (int word = 0; word < 3; ++word) {
            observeXZ(top.rdata65_o[word], top.rdata65_o__Vxz[word]);
        }
        for (int word = 0; word < 9; ++word) {
            observeXZ(top.rdata257_o[word], top.rdata257_o__Vxz[word]);
        }
#endif
    }

#ifdef VL_FOURSTATE_XZ_BENCH
    if (!sawInputX || !sawInputZ || !sawOutputX || !sawOutputZ) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "X/Z workload did not exercise X and Z");
    }
#elif defined(VL_FOURSTATE_BENCH)
    if (sawOutputX || sawOutputZ) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "known-value workload produced X/Z");
    }
#endif
    top.final();
#ifdef VL_FOURSTATE_BENCH
    VL_PRINTF("cycles=%" PRIu64 " checksum=%08x/%08x\n", cycles, checksum, xzChecksum);
#else
    VL_PRINTF("cycles=%" PRIu64 " checksum=%08x\n", cycles, checksum);
#endif
    VL_PRINTF("*-* All Finished *-*\n");
    return 0;
}
