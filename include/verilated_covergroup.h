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
/// \brief Verilated functional-coverage collection runtime
///
/// VlCoverpoint owns per-instance bin-count storage for one coverpoint,
/// computes coverage, builds bin names on demand, and registers bins with the
/// coverage database.  It implements the VlCoverpointIf read interface.
///
/// Generated covergroup code holds one VlCoverpoint per coverpoint, configures
/// it in the constructor (init + add*Namer), increments bins from sample(),
/// and registers via registerBins().
///
/// Collection and coverage queries are always available; only registerBins(),
/// which publishes bin counters to the coverage database, requires VM_COVERAGE.
///
//=============================================================================

#ifndef VERILATOR_VERILATED_COVERGROUP_H_
#define VERILATOR_VERILATED_COVERGROUP_H_

#include "verilatedos.h"

#include "verilated_cov_model.h"

#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

class VerilatedCovContext;

// How a namer builds the names of the bins it covers.
enum class VlCovBinNaming : uint8_t {
    Single,  // "<name>"      one bin
    Array,  // "<name>[i]"   bins b[N] value array
};

// Specifies the naming scheme for a range of bins, allowing the
// specific name to be computed on-demand.
// All name strings are borrowed literals from the generated code.
class VlCovNamer final {
    // MEMBERS
    VlCovBinKind m_set;  // which set the bins belong to
    uint32_t m_count;  // bins this namer covers (1 for Single)
    uint32_t m_base;  // first bin index (declaration order), assigned on append
    VlCovBinNaming m_naming;  // how bin names are built
    const char* m_name;  // bin name (Single) or array base name (Array)
    const char* m_file;  // declaration file
    int m_line;  // declaration line
    int m_col;  // declaration column

public:
    // CONSTRUCTORS
    VlCovNamer(VlCovBinKind set, uint32_t count, uint32_t base, VlCovBinNaming naming,
               const char* name, const char* file, int line, int col)
        : m_set{set}
        , m_count{count}
        , m_base{base}
        , m_naming{naming}
        , m_name{name}
        , m_file{file}
        , m_line{line}
        , m_col{col} {}

    // METHODS
    VlCovBinKind set() const { return m_set; }
    uint32_t count() const { return m_count; }
    uint32_t base() const { return m_base; }
    VlCovBinNaming naming() const { return m_naming; }
    const char* name() const { return m_name; }
    const char* file() const { return m_file; }
    int line() const { return m_line; }
    int col() const { return m_col; }
};

//=============================================================================
// VlCoverpoint
/// Per-instance coverpoint runtime.  Bins are stored in declaration order; a
/// bin's set/name come from the owning namer.  coverage() is computed on demand
/// by scanning bin counts, keeping the sample() hot path a plain counter bump.

// Base coverpoint runtime (read side + collection logic, no hit-list storage).
// VlCoverpointT<MaxHits> adds the inline hit-list array and the incrementBin write
// path; the cross holds VlCoverpoint* and reads via hitCount()/hitList().
class VlCoverpoint VL_NOT_FINAL : public VlCoverpointIf {
protected:
    // MEMBERS (protected so VlCoverpointT::incrementBin can update them)
    std::string m_hier;  // "covergroup.coverpoint"
    VerilatedCovContext* m_covcontextp = nullptr;  // Registered coverage database, if any
    bool m_perInstance = false;  // Report this instance separately
    uint32_t m_atLeast = 1;  // option.at_least (coverpoint-wide)
    uint32_t m_weight = 1;  // option.weight
    uint32_t m_goal = 100;  // option.goal
    const uint32_t* m_atLeastp = nullptr;  // Mutable coverpoint option, when exposed to SV
    const uint32_t* m_weightp = nullptr;
    const uint32_t* m_goalp = nullptr;
    uint32_t m_total = 0;  // bins across all sets
    uint32_t m_normal = 0;  // Normal bins (coverage denominator)
    uint32_t m_nextBase = 0;  // running append cursor
    std::vector<uint32_t> m_counts;  // [m_total], one per bin
    std::vector<VlCovNamer> m_namers;  // appended in declaration order
    // [m_total] full bin idx -> cross idx (Normal-only), -1 otherwise.  The only
    // signed index here: -1 marks a non-Normal bin, which incrementBin filters on.
    std::vector<int> m_crossIdx;
    // [m_normal] inverse of m_crossIdx: cross idx -> full bin idx, appended in cross-index order
    std::vector<uint32_t> m_crossToBin;
    uint32_t m_hitCount = 0;  // entries valid in the hit list this sample

private:
    // PRIVATE METHODS
    const VlCovNamer& namerFor(uint32_t i) const;  // obtain the bin-specific name producer
    void addNamer(VlCovBinKind set, uint32_t count, VlCovBinNaming naming, const char* name,
                  const char* file, int line, int col);

public:
    // CONSTRUCTORS
    VlCoverpoint() = default;

    // METHODS
    // ---- configuration (from generated constructor) ----
    void init(const char* hier, uint32_t atLeast, uint32_t nBins);
    void setScoring(uint32_t weight, uint32_t goal) {
        m_weight = weight;
        m_goal = goal;
    }
    /// Bind the SV-visible instance options; subsequent assignments affect coverage queries.
    void bindOptions(const uint32_t* atLeastp, const uint32_t* weightp, const uint32_t* goalp) {
        m_atLeastp = atLeastp;
        m_weightp = weightp;
        m_goalp = goalp;
    }
    void addSingleNamer(VlCovBinKind set, const char* name, const char* file, int line, int col) {
        addNamer(set, 1, VlCovBinNaming::Single, name, file, line, col);
    }
    void addArrayNamer(VlCovBinKind set, uint32_t count, const char* name, const char* file,
                       int line, int col) {
        addNamer(set, count, VlCovBinNaming::Array, name, file, line, col);
    }
    void registerBins(VerilatedCovContext* covcontextp, const char* page, bool perInstance);
    void setInstanceName(const std::string& name);

    // ---- hot path (from generated sample()) ----
    // Clear the hit list at the start of each sample() for a cross-fed coverpoint.
    void clearHitList() { m_hitCount = 0; }
    // Ignore/Illegal/Default: count only; never propagates to cross coverage.
    void recordHit(uint32_t i) { ++m_counts[i]; }
    // incrementBin (Normal bin: count + hit-list append) lives in VlCoverpointT<MaxHits>,
    // where MaxHits is the gen-time max per-sample bin overlap.

    // ---- cross support (read by VlCoverCross) ----
    uint32_t hitCount() const { return m_hitCount; }
    virtual const uint32_t* hitList() const = 0;  // provided by VlCoverpointT
    uint32_t normalBinCount() const override { return m_normal; }
    uint32_t normalBinHits(uint32_t i) const override { return m_counts[m_crossToBin[i]]; }
    uint32_t atLeast() const override { return m_atLeastp ? *m_atLeastp : m_atLeast; }
    uint32_t weight() const override { return m_weightp ? *m_weightp : m_weight; }
    uint32_t goal() const override { return m_goalp ? *m_goalp : m_goal; }
    std::string normalBinName(uint32_t crossIdx) const;  // name of the crossIdx-th Normal bin

    // ---- VlCoverpointIf ----
    uint32_t binCount() const override { return m_total; }
    std::string binName(uint32_t i) const override;
    // Deliberately not on VlCoverpointIf: only registerBins() needs it, via the
    // concrete coverpoint.  A cross has all-Normal bins and exposes no kind, so the
    // interface omits it; add it back only if a writer needs it polymorphically.
    VlCovBinKind binKind(uint32_t i) const { return namerFor(i).set(); }
    void coverageParts(double& covered, double& total) const override {
        // Count Normal bins that reached option.at_least on demand, so the hot
        // path (incrementBin) stays a plain counter bump.
        uint32_t numCovered = 0;
        const uint32_t minHits = atLeast();
        for (const VlCovNamer& nm : m_namers) {
            if (nm.set() != VlCovBinKind::KIND_NORMAL) continue;
            for (uint32_t i = nm.base(); i < nm.base() + nm.count(); ++i) {
                if (m_counts[i] >= minHits) ++numCovered;
            }
        }
        covered = numCovered;
        total = m_normal;
    }
};

//=============================================================================
// VlCoverpointT
/// Concrete coverpoint with an inline hit-list array sized to MaxHits -- the
/// gen-time maximum number of Normal bins one sample value can match (1 for the
/// common non-overlapping case).  The bound is a compile-time constant, so for
/// MaxHits == 1 incrementBin collapses to a single store.  Generated code holds
/// the coverpoint as VlCoverpointT<K> and calls incrementBin via the concrete
/// type; the cross reads it polymorphically through VlCoverpoint*.

template <uint32_t MaxHits>
class VlCoverpointT final : public VlCoverpoint {
    // MEMBERS
    uint32_t m_hits[MaxHits];  // cross indices of Normal bins hit this sample

public:
    // CONSTRUCTORS
    VlCoverpointT() = default;

    // METHODS
    // Normal bin: bump count and append the bin's cross index to the hit list.
    // m_hitCount can never exceed MaxHits (the gen-time overlap bound), so no hit
    // is ever dropped; the bound check is a compile-time-folded safety net.
    void incrementBin(uint32_t i) {
        ++m_counts[i];
        // m_crossIdx is signed only to carry the -1 "not a Normal bin" marker;
        // the >= 0 test below is what makes every stored hit index unsigned-safe.
        const int cx = m_crossIdx[i];
        if (cx >= 0 && m_hitCount < MaxHits) m_hits[m_hitCount++] = static_cast<uint32_t>(cx);
    }
    const uint32_t* hitList() const override { return m_hits; }
};

//=============================================================================
// VlCoverCross
/// Per-instance auto cross runtime.  Holds flat uint32_t[] storage over the
/// Cartesian product of the feeding coverpoints' Normal bins.  Each sample()
/// walks the coverpoint hit lists (O(hits), not O(product)).  Bin names are
/// built on demand from the coverpoints, so no per-bin name is stored.

class VlCoverCross final : public VlCoverpointIf {
    // MEMBERS
    std::string m_hier;  // "covergroup.cross"
    VerilatedCovContext* m_covcontextp = nullptr;  // Registered coverage database, if any
    bool m_perInstance = false;  // Report this instance separately
    const char* m_file = nullptr;  // Cross declaration file (registration metadata)
    int m_line = 0;  // Cross declaration line
    int m_col = 0;  // Cross declaration column
    uint32_t m_dims = 0;  // Number of feeding coverpoints
    // Cross bin indexes are unsigned, like the coverpoint bin indexes they are
    // built from.  init() fatals if the product would exceed UINT32_MAX, so every
    // index computed here provably fits.  That bound is far beyond anything
    // storable anyway: m_flatCounts alone would need 16GB.
    uint32_t m_numAutoBins = 0;  // Product of per-dim Normal bin counts
    uint32_t m_numCovered = 0;  // Distinct bins hit >= 1 (maintained incrementally)
    uint32_t m_atLeast = 1;  // option.at_least (cross-wide)
    uint32_t m_weight = 1;  // option.weight
    uint32_t m_goal = 100;  // option.goal
    std::vector<uint32_t> m_cpBinCounts;  // [m_dims] Normal bin count per dimension
    std::vector<uint32_t> m_stride;  // [m_dims] Flat-index stride per dimension
    std::vector<uint32_t> m_flatCounts;  // [m_numAutoBins] Per-bin hit counts
    std::vector<bool> m_autoEnabled;  // Auto tuple remains after explicit-bin selection
    std::vector<bool> m_ignored;  // Tuple excluded by ignore_bins
    std::vector<uint32_t> m_activeAuto;  // Enabled auto tuple indices, if any explicit bins
    std::map<uint32_t, std::vector<uint32_t>> m_tupleExplicit;  // Tuple -> explicit bin indices
    std::vector<std::string> m_explicitNames;  // Names of explicit bins
    std::vector<VlCovBinKind> m_explicitKinds;  // Normal/ignore/illegal
    std::vector<uint32_t> m_explicitCounts;  // Explicit bin hit counts
    std::vector<uint32_t> m_explicitEpochs;  // Prevent duplicate hits in one sample
    std::vector<uint32_t> m_normalExplicit;  // Normal explicit-bin indices
    uint32_t m_sampleEpoch = 0;  // Current sample generation
    std::vector<VlCoverpoint*> m_cps;  // Feeding coverpoints (the only name source)

    // PRIVATE METHODS
    void iterateProduct(VlCoverpoint* const* cps, uint32_t dim, uint32_t baseIdx,
                        const bool* explicitEnabled);
    std::string autoBinName(uint32_t flat) const;
    void incrementTuple(uint32_t idx, const bool* explicitEnabled) {
        const auto it = m_tupleExplicit.find(idx);
        if (it != m_tupleExplicit.end()) {
            for (const uint32_t explicitIdx : it->second) {
                if (explicitEnabled && !explicitEnabled[explicitIdx]) continue;
                if (m_ignored[idx] && m_explicitKinds[explicitIdx] != VlCovBinKind::KIND_IGNORE)
                    continue;
                if (m_explicitEpochs[explicitIdx] != m_sampleEpoch) {
                    ++m_explicitCounts[explicitIdx];
                    m_explicitEpochs[explicitIdx] = m_sampleEpoch;
                }
            }
        }
        if (m_ignored[idx]) return;
        if (m_autoEnabled[idx] && m_flatCounts[idx]++ == 0) ++m_numCovered;
    }

public:
    // CONSTRUCTORS
    VlCoverCross() = default;

    // METHODS
    // ---- configuration (from generated constructor, after coverpoints init'd) ----
    void init(const char* hier, uint32_t dims, VlCoverpoint* const* cps, const char* file,
              int line, int col);
    void addExplicitBin(const char* name, VlCovBinKind kind,
                        std::initializer_list<uint32_t> tuples);
    void finalizeSelections();
    void setScoring(uint32_t atLeast, uint32_t weight, uint32_t goal) {
        m_atLeast = atLeast;
        m_weight = weight;
        m_goal = goal;
    }
    void registerBins(VerilatedCovContext* covcontextp, const char* page, bool perInstance);
    void setInstanceName(const std::string& name);

    // ---- hot path (from generated sample(), after all coverpoints sampled) ----
    /// Sample cross tuples, optionally gating each explicit bin in declaration order.
    void sample(VlCoverpoint* const* cps, std::initializer_list<bool> explicitEnabled = {});

    // ---- VlCoverpointIf ----
    // A cross is a coverpoint whose bins are the auto cross bins (all Normal).
    uint32_t binCount() const override { return normalBinCount(); }
    uint32_t normalBinCount() const override {
        return (m_explicitNames.empty() ? m_numAutoBins
                                        : static_cast<uint32_t>(m_activeAuto.size()))
               + static_cast<uint32_t>(m_normalExplicit.size());
    }
    uint32_t normalBinHits(uint32_t i) const override {
        const uint32_t autoCount
            = m_explicitNames.empty() ? m_numAutoBins : static_cast<uint32_t>(m_activeAuto.size());
        return i < autoCount ? m_flatCounts[m_explicitNames.empty() ? i : m_activeAuto[i]]
                             : m_explicitCounts[m_normalExplicit[i - autoCount]];
    }
    uint32_t atLeast() const override { return m_atLeast; }
    uint32_t weight() const override { return m_weight; }
    uint32_t goal() const override { return m_goal; }
    std::string binName(uint32_t flat) const override;
    void coverageParts(double& covered, double& total) const override {
        if (m_atLeast == 1 && m_explicitNames.empty()) {
            covered = m_numCovered;
        } else {
            covered = 0;
            for (uint32_t i = 0; i < normalBinCount(); ++i) {
                if (normalBinHits(i) >= m_atLeast) ++covered;
            }
        }
        total = normalBinCount();
    }
};

class VlCovergroupRegistry;

/// One live covergroup instance and its coverage items, registered with its type.
class VlCovergroupInstance final {
    VlCovergroupRegistry* m_registryp = nullptr;
    std::vector<const VlCoverpointIf*> m_items;
    const uint32_t* m_weightp = nullptr;
    const uint32_t* m_goalp = nullptr;

public:
    VlCovergroupInstance() = default;
    VlCovergroupInstance(const VlCovergroupInstance&) {}
    ~VlCovergroupInstance();
    void attach(VlCovergroupRegistry* registryp,
                std::initializer_list<const VlCoverpointIf*> items, const uint32_t* weightp,
                const uint32_t* goalp);
    const std::vector<const VlCoverpointIf*>& items() const { return m_items; }
    uint32_t weight() const { return *m_weightp; }
    double coverage() const;
    void detach() { m_registryp = nullptr; }
};

/// Per-model covergroup type registry. Its lifetime is the generated class package.
class VlCovergroupRegistry final {
    std::vector<VlCovergroupInstance*> m_instances;
    uint64_t m_nextInstanceId = 0;

public:
    VlCovergroupRegistry() = default;
    ~VlCovergroupRegistry();
    void add(VlCovergroupInstance* instancep);
    void remove(VlCovergroupInstance* instancep);
    std::string nextName(const char* typeName) {
        return std::string{typeName} + "[" + std::to_string(m_nextInstanceId++) + "]";
    }
    double coverage(bool mergeInstances) const;
    static double applyGoal(double raw, uint32_t goal) {
        if (goal == 0) return 100.0;
        const double score = raw * 100.0 / goal;
        return score < 100.0 ? score : 100.0;
    }
};

#endif  // Guard
