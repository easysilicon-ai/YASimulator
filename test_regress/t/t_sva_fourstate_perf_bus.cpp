// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: Four-state multi-driver performance workload
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>

#ifndef VM_PREFIX
#define VM_PREFIX Vt_sva_fourstate_perf_bus
#define VM_PREFIX_INCLUDE "Vt_sva_fourstate_perf_bus.h"
#endif
#include VM_PREFIX_INCLUDE

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

static void mix(uint32_t& checksum, uint32_t value) {
    checksum = (checksum << 5) | (checksum >> 27);
    checksum ^= value + 0x9e3779b9U;
}

static void observe(VM_PREFIX& top, uint32_t& checksum
#ifdef VL_FOURSTATE_BENCH
                    ,
                    uint32_t& xzChecksum, bool& sawOutputX, bool& sawOutputZ
#endif
) {
    mix(checksum, top.result_8_1);
    mix(checksum, top.result_8_2);
    mix(checksum, top.result_8_4);
    mix(checksum, top.result_8_16);
    mix(checksum, top.result_32_1);
    mix(checksum, top.result_32_2);
    mix(checksum, top.result_32_4);
    mix(checksum, top.result_32_16);
    for (int word = 0; word < 4; ++word) {
        mix(checksum, top.result_128_1[word]);
        mix(checksum, top.result_128_2[word]);
        mix(checksum, top.result_128_4[word]);
        mix(checksum, top.result_128_16[word]);
    }
#ifdef VL_FOURSTATE_BENCH
#define OBSERVE_XZ(signal) \
    do { \
        const uint32_t aval = top.signal; \
        const uint32_t bval = top.signal##__Vxz; \
        mix(xzChecksum, bval); \
        sawOutputX |= (aval & bval) != 0; \
        sawOutputZ |= (~aval & bval) != 0; \
    } while (false)
    OBSERVE_XZ(result_8_1);
    OBSERVE_XZ(result_8_2);
    OBSERVE_XZ(result_8_4);
    OBSERVE_XZ(result_8_16);
    OBSERVE_XZ(result_32_1);
    OBSERVE_XZ(result_32_2);
    OBSERVE_XZ(result_32_4);
    OBSERVE_XZ(result_32_16);
#undef OBSERVE_XZ
    for (int word = 0; word < 4; ++word) {
        const uint32_t a1 = top.result_128_1[word];
        const uint32_t a2 = top.result_128_2[word];
        const uint32_t a4 = top.result_128_4[word];
        const uint32_t a16 = top.result_128_16[word];
        const uint32_t b1 = top.result_128_1__Vxz[word];
        const uint32_t b2 = top.result_128_2__Vxz[word];
        const uint32_t b4 = top.result_128_4__Vxz[word];
        const uint32_t b16 = top.result_128_16__Vxz[word];
        mix(xzChecksum, b1);
        mix(xzChecksum, b2);
        mix(xzChecksum, b4);
        mix(xzChecksum, b16);
        sawOutputX |= ((a1 & b1) | (a2 & b2) | (a4 & b4) | (a16 & b16)) != 0;
        sawOutputZ |= ((~a1 & b1) | (~a2 & b2) | (~a4 & b4) | (~a16 & b16)) != 0;
    }
#endif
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
        uint16_t enable = 1;
        std::array<uint32_t, 64> data{};
#ifdef VL_FOURSTATE_BENCH
        std::array<uint32_t, 64> dataXZ{};
#endif
    };
    constexpr size_t kStimulusCount = 4096;
    std::vector<Stimulus> stimuli(kStimulusCount);
    uint32_t state = 0x2468ace1U;
#ifdef VL_FOURSTATE_XZ_BENCH
    bool sawInputX = false;
    bool sawInputZ = false;
#endif
    for (size_t index = 0; index < kStimulusCount; ++index) {
        Stimulus& stimulus = stimuli[index];
        for (int word = 0; word < 64; ++word) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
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
#ifdef VL_FOURSTATE_XZ_BENCH
        switch (index & 15U) {
        case 0: stimulus.enable = 0; break;
        case 1: stimulus.enable = 1; break;
        case 2: stimulus.enable = 3; break;
        case 3: stimulus.enable = 0xffffU; break;
        default: stimulus.enable = static_cast<uint16_t>(state | 1U); break;
        }
#endif
    }

    VM_PREFIX top{&context};
    uint32_t checksum = 0;
#ifdef VL_FOURSTATE_BENCH
    uint32_t xzChecksum = 0;
    bool sawOutputX = false;
    bool sawOutputZ = false;
#ifndef VL_FOURSTATE_PERF_ONLY
    bool referenceOk = true;
#endif
#endif
    for (uint64_t cycle = 0; cycle < cycles; ++cycle) {
        const Stimulus& stimulus = stimuli[cycle % kStimulusCount];
        top.enable_i = stimulus.enable;
        for (int word = 0; word < 64; ++word) {
            top.drive_i[word] = stimulus.data[word];
#ifdef VL_FOURSTATE_BENCH
            top.drive_i__Vxz[word] = stimulus.dataXZ[word];
#endif
        }
        top.eval();
#if defined(VL_FOURSTATE_BENCH) && !defined(VL_FOURSTATE_PERF_ONLY)
        if (cycles == 1000) {
            const auto expectedWord
                = [&stimulus](const int width, const int drivers,
                              const int word) -> std::pair<uint32_t, uint32_t> {
                uint32_t aval = 0;
                uint32_t bval = 0;
                const int validBits = std::min(32, width - word * 32);
                for (int bit = 0; bit < validBits; ++bit) {
                    bool saw0 = false;
                    bool saw1 = false;
                    bool sawX = false;
                    for (int driver = 0; driver < drivers; ++driver) {
                        if (!(stimulus.enable & (1U << driver))) continue;
                        const int inputWord = driver * 4 + word;
                        const bool a = (stimulus.data[inputWord] >> bit) & 1U;
                        const bool b = (stimulus.dataXZ[inputWord] >> bit) & 1U;
                        if (a && b) {
                            sawX = true;
                        } else if (!b && a) {
                            saw1 = true;
                        } else if (!b) {
                            saw0 = true;
                        }
                    }
                    const bool resultX = sawX || (saw0 && saw1);
                    const bool resultZ = !sawX && !saw0 && !saw1;
                    if (resultX || saw1) aval |= 1U << bit;
                    if (resultX || resultZ) bval |= 1U << bit;
                }
                return {aval, bval};
            };
            const auto checkWord = [&referenceOk](const uint32_t actualA, const uint32_t actualB,
                                                  const std::pair<uint32_t, uint32_t>& expected) {
                referenceOk &= actualA == expected.first && actualB == expected.second;
            };
#define CHECK_NARROW(width, drivers) \
    checkWord(top.result_##width##_##drivers, top.result_##width##_##drivers##__Vxz, \
              expectedWord(width, drivers, 0))
            CHECK_NARROW(8, 1);
            CHECK_NARROW(8, 2);
            CHECK_NARROW(8, 4);
            CHECK_NARROW(8, 16);
            CHECK_NARROW(32, 1);
            CHECK_NARROW(32, 2);
            CHECK_NARROW(32, 4);
            CHECK_NARROW(32, 16);
#undef CHECK_NARROW
            for (int word = 0; word < 4; ++word) {
#define CHECK_WIDE(drivers) \
    checkWord(top.result_128_##drivers[word], top.result_128_##drivers##__Vxz[word], \
              expectedWord(128, drivers, word))
                CHECK_WIDE(1);
                CHECK_WIDE(2);
                CHECK_WIDE(4);
                CHECK_WIDE(16);
#undef CHECK_WIDE
            }
        }
#endif
        observe(top, checksum
#ifdef VL_FOURSTATE_BENCH
                ,
                xzChecksum, sawOutputX, sawOutputZ
#endif
        );
    }
#ifdef VL_FOURSTATE_XZ_BENCH
#ifndef VL_FOURSTATE_PERF_ONLY
    if (!referenceOk) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "four-state bus resolution disagrees with reference");
    }
#endif
    if (!sawInputX || !sawInputZ || !sawOutputX || !sawOutputZ) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "X/Z workload did not exercise X and Z");
    }
    if (cycles == 1000 && (checksum != 0xcad35ec3U || xzChecksum != 0x014cc250U)) {
        VL_PRINTF("Unexpected X/Z checksum=%08x/%08x\n", checksum, xzChecksum);
        VL_FATAL_MT(__FILE__, __LINE__, "", "X/Z workload checksum mismatch");
    }
#elif defined(VL_FOURSTATE_BENCH)
#ifndef VL_FOURSTATE_PERF_ONLY
    if (!referenceOk) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "four-state bus resolution disagrees with reference");
    }
#endif
    if (sawOutputX || sawOutputZ) {
        VL_FATAL_MT(__FILE__, __LINE__, "", "known-value workload produced X/Z");
    }
#endif
#ifndef VL_FOURSTATE_XZ_BENCH
    if (cycles == 1000 && checksum != 0xad6315e8U) {
        VL_PRINTF("Unexpected known-value checksum=%08x\n", checksum);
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
