// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Clocking sample queue retention and skew lookup
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#include "verilated.h"

#include "TestCheck.h"

int errors = 0;

struct SampleValue final {
    static int s_live;
    uint64_t m_value = 0;

    SampleValue() { ++s_live; }
    SampleValue(const SampleValue& other)
        : m_value{other.m_value} {
        ++s_live;
    }
    SampleValue& operator=(const SampleValue&) = default;
    ~SampleValue() { --s_live; }
};

int SampleValue::s_live = 0;

int main() {
    {
        VlSampleQueue<SampleValue> queue;
        SampleValue input;
        SampleValue sampled;
        // A clock can remain stopped while its input changes indefinitely.
        for (uint64_t time = 0; time < 200000; ++time) {
            input.m_value = time;
            queue.push(time, input, 7);
        }
        TEST_CHECK(SampleValue::s_live, 10, SampleValue::s_live <= 10);
        queue.pop(199999, 7, sampled);
        TEST_CHECK_EQ(sampled.m_value, 199992);
        // Repeated updates within a time slot need only the last value.
        for (uint64_t update = 0; update < 200000; ++update) {
            input.m_value = update;
            queue.push(200000, input, 7);
        }
        TEST_CHECK(SampleValue::s_live, 10, SampleValue::s_live <= 10);
        queue.pop(200007, 7, sampled);
        TEST_CHECK_EQ(sampled.m_value, 199999);
    }
    TEST_CHECK_EQ(SampleValue::s_live, 0);
    {
        VlSampleQueue<uint64_t> queue;
        uint64_t sampled = 123;
        queue.push(0, 17, 7);
        queue.pop(3, 7, sampled);
        TEST_CHECK_EQ(sampled, 123);
        // A long gap between changes must preserve the old value for a skewed read.
        queue.push(100, 29, 7);
        queue.pop(100, 7, sampled);
        TEST_CHECK_EQ(sampled, 17);
        queue.pop(107, 7, sampled);
        TEST_CHECK_EQ(sampled, 29);
    }
    if (errors) return 1;
    VL_PRINTF("*-* All Finished *-*\n");
    return 0;
}
