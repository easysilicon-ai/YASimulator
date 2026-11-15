// -*- mode: C++; c-file-style: "cc-mode" -*-
// DESCRIPTION: Verilator: Independent four-state process temporaries
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>
#include VM_PREFIX_INCLUDE

#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>

struct Word final {
    uint32_t value;
    uint32_t xz;
};

static constexpr uint32_t MASK = 0x7fffffffU;

// Per-bit reference: 0 and 1 are known; 2 is Z; 3 is X.
static unsigned symbol(Word word, unsigned bit) {
    return ((word.value >> bit) & 1U) | (((word.xz >> bit) & 1U) << 1U);
}

static Word binary(Word lhs, Word rhs, char op) {
    if (op == '+' || op == '-') {
        if (lhs.xz || rhs.xz) return {MASK, MASK};
        return {(op == '+' ? lhs.value + rhs.value : lhs.value - rhs.value) & MASK, 0};
    }
    Word result{0, 0};
    for (unsigned bit = 0; bit < 31; ++bit) {
        const unsigned x = symbol(lhs, bit);
        const unsigned y = symbol(rhs, bit);
        unsigned z;
        if (op == '^')
            z = (x >= 2 || y >= 2) ? 3 : x ^ y;
        else
            z = (x == 0 || y == 0) ? 0 : (x >= 2 || y >= 2) ? 3 : 1;
        result.value |= (z & 1U) << bit;
        result.xz |= (z >> 1U) << bit;
    }
    return result;
}

static Word conditional(unsigned condition, Word thenWord, Word elseWord) {
    if (condition < 2) return condition ? thenWord : elseWord;
    Word result{0, 0};
    for (unsigned bit = 0; bit < 31; ++bit) {
        const unsigned x = symbol(thenWord, bit);
        const unsigned y = symbol(elseWord, bit);
        const unsigned z = x == y ? x : 3;
        result.value |= (z & 1U) << bit;
        result.xz |= (z >> 1U) << bit;
    }
    return result;
}

static Word reference(Word lhs, Word rhs) {
    return conditional(symbol(lhs, 0),
                       conditional(symbol(rhs, 1), binary(lhs, rhs, '+'), binary(lhs, rhs, '-')),
                       conditional(symbol(rhs, 2), binary(lhs, rhs, '^'), binary(lhs, rhs, '&')));
}

int main(int argc, char** argv) {
    const std::unique_ptr<VerilatedContext> contextp{new VerilatedContext};
    contextp->commandArgs(argc, argv);
    const std::unique_ptr<VM_PREFIX> modelp{new VM_PREFIX{contextp.get()}};
    const std::array<CData*, 8> clocks{&modelp->clk0, &modelp->clk1, &modelp->clk2, &modelp->clk3,
                                       &modelp->clk4, &modelp->clk5, &modelp->clk6, &modelp->clk7};
    const std::array<CData*, 8> clockXz{&modelp->clk0__Vxz, &modelp->clk1__Vxz, &modelp->clk2__Vxz,
                                        &modelp->clk3__Vxz, &modelp->clk4__Vxz, &modelp->clk5__Vxz,
                                        &modelp->clk6__Vxz, &modelp->clk7__Vxz};
    const std::array<IData*, 8> a{&modelp->a0, &modelp->a1, &modelp->a2, &modelp->a3,
                                  &modelp->a4, &modelp->a5, &modelp->a6, &modelp->a7};
    const std::array<IData*, 8> aXz{&modelp->a0__Vxz, &modelp->a1__Vxz, &modelp->a2__Vxz,
                                    &modelp->a3__Vxz, &modelp->a4__Vxz, &modelp->a5__Vxz,
                                    &modelp->a6__Vxz, &modelp->a7__Vxz};
    const std::array<IData*, 8> b{&modelp->b0, &modelp->b1, &modelp->b2, &modelp->b3,
                                  &modelp->b4, &modelp->b5, &modelp->b6, &modelp->b7};
    const std::array<IData*, 8> bXz{&modelp->b0__Vxz, &modelp->b1__Vxz, &modelp->b2__Vxz,
                                    &modelp->b3__Vxz, &modelp->b4__Vxz, &modelp->b5__Vxz,
                                    &modelp->b6__Vxz, &modelp->b7__Vxz};
    const std::array<IData*, 8> q{&modelp->q0, &modelp->q1, &modelp->q2, &modelp->q3,
                                  &modelp->q4, &modelp->q5, &modelp->q6, &modelp->q7};
    const std::array<IData*, 8> qXz{&modelp->q0__Vxz, &modelp->q1__Vxz, &modelp->q2__Vxz,
                                    &modelp->q3__Vxz, &modelp->q4__Vxz, &modelp->q5__Vxz,
                                    &modelp->q6__Vxz, &modelp->q7__Vxz};
    std::array<Word, 8> expected{};
    uint32_t state = 0x12345678U;
    const auto random = [&state]() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    for (unsigned trial = 0; trial < 4096; ++trial) {
        for (unsigned channel = 0; channel < 8; ++channel) {
            *clocks[channel] = 0;
            *clockXz[channel] = 0;
        }
        modelp->eval();
        for (unsigned channel = 0; channel < 8; ++channel) {
            Word lhs{random() & MASK, 0};
            Word rhs{random() & MASK, 0};
            if (trial % 4 == 1) {
                lhs.xz = random() & MASK;
                rhs.xz = random() & MASK;
            } else if (trial % 4 == 2) {
                lhs.xz = 1;
                rhs.xz = 6;
            } else if (trial % 4 == 3) {
                lhs.xz = MASK;
                rhs.xz = MASK;
            }
            *a[channel] = lhs.value;
            *aXz[channel] = lhs.xz;
            *b[channel] = rhs.value;
            *bXz[channel] = rhs.xz;
            if (trial == 0 || ((random() & 3U) != 0)) {
                *clocks[channel] = 1;
                expected[channel] = reference(lhs, rhs);
            }
        }
        modelp->eval();
        for (unsigned channel = 0; channel < 8; ++channel) {
            if (*q[channel] != expected[channel].value || *qXz[channel] != expected[channel].xz) {
                std::fprintf(stderr, "Incorrect trial=%u channel=%u\n", trial, channel);
                return 1;
            }
        }
    }
    modelp->final();
    std::puts("*-* All Finished *-*");
    return 0;
}
