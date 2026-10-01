// -*- mode: C++; c-file-style: "cc-mode" -*-
//=============================================================================
//
// Code available from: https://verilator.org
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2024-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//=============================================================================
///
/// \file
/// \brief Verilated functional-coverage model interfaces
///
/// Defines interface classes to runtime covergroup coverage-collection classes.
/// These are used to query coverage achievement at runtime, and (future)
/// when writing coverage to the coverage database.
///
//=============================================================================

#ifndef VERILATOR_VERILATED_COV_MODEL_H_
#define VERILATOR_VERILATED_COV_MODEL_H_

#include "verilatedos.h"

#include <cstdint>
#include <string>

// Per-bin classification.  A bin's kind is which set it lives in (structural),
// not a per-bin field.  Only Normal feeds coverage(); the rest are recorded.
// Enumerators are 'KIND_'-prefixed because the bare LRM terms collide with
// <windows.h> macros (e.g. IGNORE), which the preprocessor would expand.
enum class VlCovBinKind : uint8_t {
    KIND_NORMAL = 0,  // Base coverage-collecting bin
    KIND_DEFAULT = 1,  // Bin declared with 'default' range (which is excluded per LRM)
    KIND_IGNORE = 2,  // Ignore bin
    KIND_ILLEGAL = 3  // Illegal bin
};

//=============================================================================
// VlCoverpointIf
/// Read-side view of a coverpoint -- a named, index-addressable set of bins
/// with a coverage fraction.  A cross is also a coverpoint from this view: its
/// auto cross bins (one per element of the Cartesian product of the feeding
/// coverpoints' Normal bins) are all Normal, and their names are built on
/// demand by concatenating the feeding coverpoints' bin names.  The writer
/// queries bins by index; the implementor computes names/kinds on demand.
/// Bounded bin count, so random access by index is the primary usage.

class VlCoverpointIf VL_NOT_FINAL {
public:
    // CONSTRUCTORS
    virtual ~VlCoverpointIf() = default;

    // METHODS
    // All bins, across every set; index range [0, binCount()).
    virtual uint32_t binCount() const = 0;
    /// Number of normal bins contributing to coverage.
    virtual uint32_t normalBinCount() const = 0;
    /// Hit count of a normal bin in cross-index order.
    virtual uint32_t normalBinHits(uint32_t i) const = 0;
    /// Required number of hits for a normal bin to be covered.
    virtual uint32_t atLeast() const = 0;
    /// Relative contribution of this coverage item to its covergroup.
    virtual uint32_t weight() const = 0;
    /// Target percentage at which this item is fully covered.
    virtual uint32_t goal() const = 0;
    // Bin name in declaration order (e.g. "myBin" or "b[3]"); for a cross,
    // the concatenated cross bin name (e.g. "b1_x_b2_x_b3")
    virtual std::string binName(uint32_t i) const = 0;
    // Bins covered / effective total (Normal set only) for the coverage calc
    virtual void coverageParts(double& covered, double& total) const = 0;
    double coverageScore() const {
        if (weight() == 0 || goal() == 0) return 100.0;
        double covered = 0.0;
        double total = 0.0;
        coverageParts(covered, total);
        const double raw = total != 0.0 ? 100.0 * covered / total : 100.0;
        const double score = 100.0 * raw / goal();
        return score < 100.0 ? score : 100.0;
    }
};

#endif  // Guard
