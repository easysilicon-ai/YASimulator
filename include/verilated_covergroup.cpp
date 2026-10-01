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
/// \brief Verilated functional-coverage collection runtime implementation
///
/// Linked when covergroups are present.  The coverage-database registration
/// is compiled only with "verilator --coverage".
///
//=============================================================================

#include "verilatedos.h"

#include "verilated_covergroup.h"

#include "verilated.h"

#include <algorithm>

// This file is compiled whenever covergroups are used, with or without
// "verilator --coverage" (see V3Global::verilatedCppFiles).  Bin counts are
// members of the covergroup objects themselves, so sampling, bin naming, and
// coverage queries such as get_inst_coverage() all work with no coverage
// database present.  VL_COVER_INSERT does not copy a count; it hands the
// database the address of a counter to read at write time.  Only that
// publication step needs verilated_cov.cpp, which is compiled solely under
// --coverage, so only the registerBins() bodies are gated on VM_COVERAGE.
#if VM_COVERAGE
#include "verilated_cov.h"
#endif

void VlCoverpoint::init(const char* hier, uint32_t atLeast, uint32_t nBins) {
    m_hier = hier;
    m_atLeast = atLeast;
    m_total = nBins;
    m_counts.assign(nBins, 0);
    m_crossIdx.assign(nBins, -1);
    m_crossToBin.clear();
}

void VlCoverpoint::addNamer(VlCovBinKind set, uint32_t count, VlCovBinNaming naming,
                            const char* name, const char* file, int line, int col) {
    m_namers.emplace_back(set, count, m_nextBase, naming, name, file, line, col);
    if (set == VlCovBinKind::KIND_NORMAL) {
        // Assign each Normal bin a cross index, and record the inverse map.
        for (uint32_t b = m_nextBase; b < m_nextBase + count; ++b) {
            m_crossIdx[b] = static_cast<int>(m_crossToBin.size());
            m_crossToBin.push_back(b);
        }
        m_normal += count;
    }
    m_nextBase += count;
}

std::string VlCoverpoint::normalBinName(uint32_t crossIdx) const {
    // Build the bin name based on the bin index
    return binName(m_crossToBin[crossIdx]);
}

const VlCovNamer& VlCoverpoint::namerFor(uint32_t i) const {
    // Namers are appended in ascending order covering [0, m_total),
    for (const VlCovNamer& nm : m_namers) {
        if (i < nm.base() + nm.count()) return nm;
    }
    VL_UNREACHABLE;  // LCOV_EXCL_LINE
}

std::string VlCoverpoint::binName(uint32_t i) const {
    const VlCovNamer& nm = namerFor(i);
    std::string name = nm.name();
    if (nm.naming() == VlCovBinNaming::Array) name += '[' + std::to_string(i - nm.base()) + ']';
    return name;
}

void VlCoverpoint::setInstanceName(const std::string& name) {
    const size_t dot = m_hier.find('.');
    m_hier = name + (dot != std::string::npos ? m_hier.substr(dot) : std::string{});
#if VM_COVERAGE
    if (m_covcontextp && m_perInstance) {
        for (uint32_t i = 0; i < binCount(); ++i) {
            m_covcontextp->renameHier(&m_counts[i], m_hier + "." + binName(i));
        }
    }
#endif
}

#if VM_COVERAGE
void VlCoverpoint::registerBins(VerilatedCovContext* covcontextp, const char* page,
                                bool perInstance) {
    m_covcontextp = covcontextp;
    m_perInstance = perInstance;
    for (uint32_t i = 0; i < binCount(); ++i) {
        const VlCovNamer& nm = namerFor(i);
        const VlCovBinKind kind = binKind(i);
        const std::string binp = binName(i);
        const std::string full = m_hier + "." + binp;
        const std::string lineStr = std::to_string(nm.line());
        const std::string colStr = std::to_string(nm.col());
        if (kind == VlCovBinKind::KIND_NORMAL) {
            VL_COVER_INSERT(covcontextp, full.c_str(), &m_counts[i], "page", page, "filename",
                            nm.file(), "lineno", lineStr.c_str(), "column", colStr.c_str(), "bin",
                            binp.c_str(), "per_instance", perInstance ? "1" : "0");
        } else {
            const char* const binType = kind == VlCovBinKind::KIND_IGNORE    ? "ignore"
                                        : kind == VlCovBinKind::KIND_ILLEGAL ? "illegal"
                                                                             : "default";
            VL_COVER_INSERT(covcontextp, full.c_str(), &m_counts[i], "page", page, "filename",
                            nm.file(), "lineno", lineStr.c_str(), "column", colStr.c_str(), "bin",
                            binp.c_str(), "bin_type", binType, "per_instance",
                            perInstance ? "1" : "0");
        }
    }
}

#endif  // VM_COVERAGE

//=============================================================================
// VlCoverCross

void VlCoverCross::setInstanceName(const std::string& name) {
    const size_t dot = m_hier.find('.');
    m_hier = name + (dot != std::string::npos ? m_hier.substr(dot) : std::string{});
#if VM_COVERAGE
    if (m_covcontextp && m_perInstance) {
        for (const uint32_t flat : m_activeAuto) {
            m_covcontextp->renameHier(&m_flatCounts[flat], m_hier + "." + autoBinName(flat));
        }
        if (m_explicitNames.empty()) {
            for (uint32_t flat = 0; flat < m_numAutoBins; ++flat) {
                m_covcontextp->renameHier(&m_flatCounts[flat], m_hier + "." + autoBinName(flat));
            }
        }
        for (uint32_t i = 0; i < m_explicitNames.size(); ++i) {
            m_covcontextp->renameHier(&m_explicitCounts[i], m_hier + "." + m_explicitNames[i]);
        }
    }
#endif
}

void VlCoverCross::init(const char* hier, uint32_t dims, VlCoverpoint* const* cps,
                        const char* file, int line, int col) {
    m_hier = hier;
    m_file = file;
    m_line = line;
    m_col = col;
    m_dims = dims;
    m_cps.assign(cps, cps + dims);
    m_cpBinCounts.resize(dims);
    // Accumulate in 64 bits so the overflow check itself cannot overflow.
    uint64_t product = 1;
    for (uint32_t d = 0; d < dims; ++d) {
        m_cpBinCounts[d] = cps[d]->normalBinCount();
        product *= m_cpBinCounts[d];
        if (VL_UNLIKELY(product > UINT32_MAX)) {  // LCOV_EXCL_START
            VL_FATAL_MT(file, line, "", "Cross has too many auto bins to represent");
        }  // LCOV_EXCL_STOP
    }
    m_numAutoBins = static_cast<uint32_t>(product);
    // stride[d] = product of the Normal bin counts of all dimensions after d.
    // Counts down with an offset so the unsigned index never wraps below zero.
    m_stride.assign(dims, 1);
    for (uint32_t d = dims; d > 1; --d) m_stride[d - 2] = m_stride[d - 1] * m_cpBinCounts[d - 1];
    m_flatCounts.assign(m_numAutoBins, 0);
    m_autoEnabled.assign(m_numAutoBins, true);
    m_ignored.assign(m_numAutoBins, false);
}

void VlCoverCross::addExplicitBin(const char* name, VlCovBinKind kind,
                                  std::initializer_list<uint32_t> tuples) {
    const uint32_t explicitIdx = static_cast<uint32_t>(m_explicitNames.size());
    m_explicitNames.emplace_back(name);
    m_explicitKinds.push_back(kind);
    m_explicitCounts.push_back(0);
    m_explicitEpochs.push_back(0);
    if (kind == VlCovBinKind::KIND_NORMAL) m_normalExplicit.push_back(explicitIdx);
    for (const uint32_t flat : tuples) {
        if (flat >= m_numAutoBins) continue;
        m_autoEnabled[flat] = false;
        if (kind == VlCovBinKind::KIND_IGNORE) { m_ignored[flat] = true; }
        m_tupleExplicit[flat].push_back(explicitIdx);
    }
}

void VlCoverCross::finalizeSelections() {
    m_activeAuto.clear();
    if (m_explicitNames.empty()) return;
    for (uint32_t flat = 0; flat < m_numAutoBins; ++flat) {
        if (m_autoEnabled[flat] && !m_ignored[flat]) m_activeAuto.push_back(flat);
    }
}

void VlCoverCross::iterateProduct(VlCoverpoint* const* cps, uint32_t dim, uint32_t baseIdx,
                                  const bool* explicitEnabled) {
    const uint32_t hits = cps[dim]->hitCount();
    const uint32_t* const list = cps[dim]->hitList();
    const bool last = (dim == m_dims - 1);
    const uint32_t stride = m_stride[dim];
    for (uint32_t hit = 0; hit < hits; ++hit) {
        const uint32_t idx = baseIdx + list[hit] * stride;
        if (last) {
            incrementTuple(idx, explicitEnabled);
        } else {
            iterateProduct(cps, dim + 1, idx, explicitEnabled);
        }
    }
}

void VlCoverCross::sample(VlCoverpoint* const* cps, std::initializer_list<bool> explicitEnabled) {
    if (++m_sampleEpoch == 0) {
        std::fill(m_explicitEpochs.begin(), m_explicitEpochs.end(), 0);
        ++m_sampleEpoch;
    }
    // Fast path: if any dimension had no Normal-bin hit, the cross cannot hit.
    for (uint32_t d = 0; d < m_dims; ++d) {
        if (cps[d]->hitCount() == 0) return;
    }
    iterateProduct(cps, 0, 0, explicitEnabled.size() ? explicitEnabled.begin() : nullptr);
}

VlCovergroupInstance::~VlCovergroupInstance() {
    if (m_registryp) m_registryp->remove(this);
}

void VlCovergroupInstance::attach(VlCovergroupRegistry* registryp,
                                  std::initializer_list<const VlCoverpointIf*> items,
                                  const uint32_t* weightp, const uint32_t* goalp) {
    if (m_registryp) m_registryp->remove(this);
    m_items.assign(items);
    m_weightp = weightp;
    m_goalp = goalp;
    m_registryp = registryp;
    registryp->add(this);
}

VlCovergroupRegistry::~VlCovergroupRegistry() {
    for (VlCovergroupInstance* const instancep : m_instances) instancep->detach();
}

void VlCovergroupRegistry::add(VlCovergroupInstance* instancep) {
    m_instances.push_back(instancep);
}

void VlCovergroupRegistry::remove(VlCovergroupInstance* instancep) {
    const auto it = std::find(m_instances.begin(), m_instances.end(), instancep);
    if (it != m_instances.end()) m_instances.erase(it);
}

double VlCovergroupInstance::coverage() const {
    double weightedScore = 0.0;
    double totalWeight = 0.0;
    for (const VlCoverpointIf* const itemp : m_items) {
        weightedScore += itemp->weight() * itemp->coverageScore();
        totalWeight += itemp->weight();
    }
    const double raw = totalWeight != 0.0 ? weightedScore / totalWeight : 100.0;
    return VlCovergroupRegistry::applyGoal(raw, *m_goalp);
}

double VlCovergroupRegistry::coverage(bool mergeInstances) const {
    if (m_instances.empty()) return 100.0;
    if (!mergeInstances) {
        double total = 0.0;
        double totalWeight = 0.0;
        for (const VlCovergroupInstance* const instancep : m_instances) {
            total += instancep->weight() * instancep->coverage();
            totalWeight += instancep->weight();
        }
        return totalWeight != 0.0 ? total / totalWeight : 100.0;
    }
    const std::vector<const VlCoverpointIf*>& first = m_instances.front()->items();
    double weightedScore = 0.0;
    double totalWeight = 0.0;
    for (uint32_t item = 0; item < first.size(); ++item) {
        const VlCoverpointIf* const exemplar = first[item];
        if (exemplar->weight() == 0) continue;
        double covered = 0.0;
        double total = 0.0;
        for (uint32_t bin = 0; bin < exemplar->normalBinCount(); ++bin) {
            uint64_t hits = 0;
            for (const VlCovergroupInstance* const instancep : m_instances) {
                hits += instancep->items()[item]->normalBinHits(bin);
            }
            covered += hits >= exemplar->atLeast() ? 1.0 : 0.0;
            total += 1.0;
        }
        const double raw = total != 0.0 ? 100.0 * covered / total : 100.0;
        const double score = exemplar->goal() != 0 ? 100.0 * raw / exemplar->goal() : 100.0;
        weightedScore += exemplar->weight() * (score < 100.0 ? score : 100.0);
        totalWeight += exemplar->weight();
    }
    return totalWeight != 0.0 ? weightedScore / totalWeight : 100.0;
}

std::string VlCoverCross::autoBinName(uint32_t flat) const {
    // Built on demand by concatenating each coverpoint's own bin name.
    std::string name;
    for (uint32_t d = 0; d < m_dims; ++d) {
        const uint32_t crossIdx = (flat / m_stride[d]) % m_cpBinCounts[d];
        if (d > 0) name += "_x_";
        name += m_cps[d]->normalBinName(crossIdx);
    }
    return name;
}

std::string VlCoverCross::binName(uint32_t i) const {
    const uint32_t autoCount
        = m_explicitNames.empty() ? m_numAutoBins : static_cast<uint32_t>(m_activeAuto.size());
    return i < autoCount ? autoBinName(m_explicitNames.empty() ? i : m_activeAuto[i])
                         : m_explicitNames[m_normalExplicit[i - autoCount]];
}

#if VM_COVERAGE
void VlCoverCross::registerBins(VerilatedCovContext* covcontextp, const char* page,
                                bool perInstance) {
    m_covcontextp = covcontextp;
    m_perInstance = perInstance;
    // Register every auto cross bin (zero-count bins included), so the report
    // shows the full Cartesian product of cross bins.  Names are built on the fly.
    const std::string lineStr = std::to_string(m_line);
    const std::string colStr = std::to_string(m_col);
    for (uint32_t index = 0;
         index
         < (m_explicitNames.empty() ? m_numAutoBins : static_cast<uint32_t>(m_activeAuto.size()));
         ++index) {
        const uint32_t flat = m_explicitNames.empty() ? index : m_activeAuto[index];
        const std::string bin = autoBinName(flat);  // "b1_x_b2_x_..."
        // cross_bins metadata: the same components joined by ',' (not read by the report)
        std::string crossBins;
        for (uint32_t d = 0; d < m_dims; ++d) {
            const uint32_t crossIdx = (flat / m_stride[d]) % m_cpBinCounts[d];
            if (d > 0) crossBins += ",";
            crossBins += m_cps[d]->normalBinName(crossIdx);
        }
        const std::string full = m_hier + "." + bin;
        VL_COVER_INSERT(covcontextp, full.c_str(), &m_flatCounts[flat], "page", page, "filename",
                        m_file, "lineno", lineStr.c_str(), "column", colStr.c_str(), "bin",
                        bin.c_str(), "cross", "1", "cross_bins", crossBins.c_str(), "per_instance",
                        perInstance ? "1" : "0");
    }
    for (uint32_t i = 0; i < m_explicitNames.size(); ++i) {
        const std::string full = m_hier + "." + m_explicitNames[i];
        const char* const kind = m_explicitKinds[i] == VlCovBinKind::KIND_IGNORE    ? "ignore"
                                 : m_explicitKinds[i] == VlCovBinKind::KIND_ILLEGAL ? "illegal"
                                                                                    : "";
        if (m_explicitKinds[i] == VlCovBinKind::KIND_NORMAL) {
            VL_COVER_INSERT(covcontextp, full.c_str(), &m_explicitCounts[i], "page", page,
                            "filename", m_file, "lineno", lineStr.c_str(), "column",
                            colStr.c_str(), "bin", m_explicitNames[i].c_str(), "cross", "1",
                            "per_instance", perInstance ? "1" : "0");
        } else {
            VL_COVER_INSERT(covcontextp, full.c_str(), &m_explicitCounts[i], "page", page,
                            "filename", m_file, "lineno", lineStr.c_str(), "column",
                            colStr.c_str(), "bin", m_explicitNames[i].c_str(), "cross", "1",
                            "bin_type", kind, "per_instance", perInstance ? "1" : "0");
        }
    }
}
#endif  // VM_COVERAGE
