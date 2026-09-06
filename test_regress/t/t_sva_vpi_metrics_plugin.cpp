// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Reusable Assertion VPI metrics plugin
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#include "verilated_vpi.h"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

struct Config final {
    std::string match;
    uint64_t expectMatches = UINT64_MAX;
    uint64_t minNonvacuous = 0;
    uint64_t maxFailures = UINT64_MAX;
};

Config config;

uint64_t metricCount(vpiHandle coveragep, PLI_INT32 metric) {
    vpiHandle metricp = vpi_handle(metric, coveragep);
    if (!metricp) return UINT64_MAX;
    const PLI_INT64 count = vpi_get64(vpiCoveredCount, metricp);
    vpi_release_handle(metricp);
    return static_cast<uint64_t>(count);
}

bool parseUint(const char* textp, uint64_t& value) {
    if (!textp || !*textp) return false;
    char* endp = nullptr;
    const unsigned long long parsed = std::strtoull(textp, &endp, 10);
    if (!endp || *endp) return false;
    value = static_cast<uint64_t>(parsed);
    return true;
}

void parseArgs() {
    s_vpi_vlog_info info{};
    if (!vpi_get_vlog_info(&info)) return;
    constexpr const char* MATCH = "+sva_metrics_match=";
    constexpr const char* EXPECT_MATCHES = "+sva_metrics_expect_matches=";
    constexpr const char* MIN_NONVACUOUS = "+sva_metrics_min_nonvacuous=";
    constexpr const char* MAX_FAILURES = "+sva_metrics_max_failures=";
    for (PLI_INT32 i = 0; i < info.argc; ++i) {
        const char* const argp = info.argv[i];
        if (!std::strncmp(argp, MATCH, std::strlen(MATCH))) {
            config.match = argp + std::strlen(MATCH);
        } else if (!std::strncmp(argp, EXPECT_MATCHES, std::strlen(EXPECT_MATCHES))) {
            if (!parseUint(argp + std::strlen(EXPECT_MATCHES), config.expectMatches)) {
                std::abort();
            }
        } else if (!std::strncmp(argp, MIN_NONVACUOUS, std::strlen(MIN_NONVACUOUS))) {
            if (!parseUint(argp + std::strlen(MIN_NONVACUOUS), config.minNonvacuous)) {
                std::abort();
            }
        } else if (!std::strncmp(argp, MAX_FAILURES, std::strlen(MAX_FAILURES))) {
            if (!parseUint(argp + std::strlen(MAX_FAILURES), config.maxFailures)) { std::abort(); }
        }
    }
}

PLI_INT32 endOfSimulation(p_cb_data) {
    uint64_t matches = 0;
    uint64_t active = 0;
    uint64_t attempts = 0;
    uint64_t successes = 0;
    uint64_t failures = 0;
    uint64_t vacuous = 0;
    uint64_t disabled = 0;
    uint64_t killed = 0;
    vpiHandle iteratorp = vpi_iterate(vpiAssertion, nullptr);
    while (iteratorp) {
        vpiHandle assertionp = vpi_scan(iteratorp);
        if (!assertionp) break;
        const char* const fullnamep = vpi_get_str(vpiFullName, assertionp);
        if (fullnamep && (config.match.empty() || std::strstr(fullnamep, config.match.c_str()))) {
            vpiHandle coveragep = vpi_handle(vpiAssertCoverage, assertionp);
            if (!coveragep) std::abort();
            const uint64_t assertionAttempts = metricCount(coveragep, vpiAssertAttemptCovered);
            const uint64_t assertionSuccesses = metricCount(coveragep, vpiAssertSuccessCovered);
            const uint64_t assertionFailures = metricCount(coveragep, vpiAssertFailureCovered);
            const uint64_t assertionVacuous
                = metricCount(coveragep, vpiAssertVacuousSuccessCovered);
            const uint64_t assertionDisabled = metricCount(coveragep, vpiAssertDisableCovered);
            const uint64_t assertionKilled = metricCount(coveragep, vpiAssertKillCovered);
            vpi_release_handle(coveragep);
            if (assertionAttempts == UINT64_MAX || assertionSuccesses == UINT64_MAX
                || assertionFailures == UINT64_MAX || assertionVacuous == UINT64_MAX
                || assertionDisabled == UINT64_MAX || assertionKilled == UINT64_MAX) {
                std::abort();
            }
            ++matches;
            if (assertionSuccesses || assertionFailures) ++active;
            attempts += assertionAttempts;
            successes += assertionSuccesses;
            failures += assertionFailures;
            vacuous += assertionVacuous;
            disabled += assertionDisabled;
            killed += assertionKilled;
        }
        vpi_release_handle(assertionp);
    }
    const uint64_t nonvacuous = successes + failures;
    vpi_printf(const_cast<PLI_BYTE8*>("SVA_METRICS_SUMMARY matched=%" PRIu64 " active=%" PRIu64
                                      " attempts=%" PRIu64 " successes=%" PRIu64
                                      " failures=%" PRIu64 " vacuous=%" PRIu64 " disabled=%" PRIu64
                                      " killed=%" PRIu64 " nonvacuous=%" PRIu64 "\n"),
               matches, active, attempts, successes, failures, vacuous, disabled, killed,
               nonvacuous);
    if ((config.expectMatches != UINT64_MAX && matches != config.expectMatches)
        || nonvacuous < config.minNonvacuous || failures > config.maxFailures) {
        std::fprintf(stderr, "Assertion VPI metric requirement failed\n");
        std::abort();
    }
    return 0;
}

PLI_INT32 startOfSimulation(p_cb_data) {
    // A runtime-loaded bootstrap is invoked while Verilator is still parsing command arguments.
    // Delay vpi_get_vlog_info until the standard start-of-simulation callback to avoid recursively
    // taking the command-argument mutex.
    parseArgs();
    return 0;
}

void registerCallbacks() {
    s_cb_data cbData{};
    s_vpi_time time{};
    time.type = vpiSuppressTime;
    cbData.reason = cbStartOfSimulation;
    cbData.cb_rtn = startOfSimulation;
    cbData.time = &time;
    if (!vpi_register_cb(&cbData)) std::abort();
    cbData.reason = cbEndOfSimulation;
    cbData.cb_rtn = endOfSimulation;
    if (!vpi_register_cb(&cbData)) std::abort();
}

}  // namespace

extern "C" {
void (*vlog_startup_routines[])() = {registerCallbacks, nullptr};
void sva_metrics_bootstrap() { registerCallbacks(); }
}
