// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: NFA-based multi-cycle SVA assertion evaluation
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2005-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
// V3AssertNfa's Transformations:
//
//  - Convert multi-cycle SVA sequences/properties into NFA graphs.
//  - Attach inherited assertion clocks before moving sampled-value functions.
//  - Emit module-level state registers driven by AstAlways blocks.
//  - Replace converted assertions with combinational match/reject checks
//    so V3AssertPre sees no multi-cycle SExpr (unsupported ones fall through).
//
//  Members marked OWNED hold an AST tree this pass allocated and must delete;
//  they are not linked into the netlist.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3AssertNfa.h"

#include "V3Assert.h"
#include "V3Const.h"
#include "V3Graph.h"
#include "V3Stats.h"
#include "V3Task.h"
#include "V3UniqueNames.h"
#include "V3Width.h"

#include <set>
#include <unordered_set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################
// NFA Graph Data Structures (V3Graph-derived per upstream convention)

namespace {

class SvaStateVertex;

// Per-vertex algorithm data, stored via V3GraphVertex::userp() during lowering
struct SvaVertexData final {
    AstVar* stateVarp = nullptr;  // NBA state register for this vertex
    AstVar* delayRingVarp = nullptr;  // Bitset ring buffer
    AstVar* delayRingIdxVarp = nullptr;  // Next slot written in delayRingVarp
    AstVar* delayRingLiveCountVarp = nullptr;  // Number of set bits in delayRingVarp
    AstVar* delayRingWrappedVarp = nullptr;  // All slots written since the last clear
    AstVar* doneLVarp = nullptr;  // SAnd LHS done-latch
    AstVar* doneRVarp = nullptr;  // SAnd RHS done-latch
    AstNodeExpr* stateSigp = nullptr;  // Combinational state signal; OWNED during lowering
    bool needsReg = false;  // True if vertex has incoming clocked edge
};

// NFA state vertex -- one per NFA position in the sequence evaluation
class SvaStateVertex final : public V3GraphVertex {
    VL_RTTI_IMPL(SvaStateVertex, V3GraphVertex)
public:
    // True if this is the sequence-match terminal vertex
    bool m_isMatch = false;
    // OWNED throughout-guard condition clones; IEEE 1800-2023 16.9.9
    std::vector<AstNodeExpr*> m_throughoutConds;
    // Nonzero for a bitset ring-buffer vertex for ## delays.
    bool m_isFixedDelayRing = false;
    unsigned m_delayRingSize = 0;  // Fixed delay cycles. Range: max-min+1.
    AstNodeExpr* m_delayRingClearCondp = nullptr;  // local RHS for pure-boolean range
    // OWNED; enclosing-abort fire condition clearing in-flight ring bits
    AstNodeExpr* m_abortClearp = nullptr;
    // Liveness terminal (IEEE weak semantics): reject must not fire from this source
    bool m_isUnbounded = false;
    // Temporal sequence AND combiner; IEEE 1800-2023 16.9.5
    bool m_isAndCombiner = false;
    SvaStateVertex* m_andLhsTermp = nullptr;  // LHS sub-NFA terminal vertex
    SvaStateVertex* m_andRhsTermp = nullptr;  // RHS sub-NFA terminal vertex
    std::vector<SvaStateVertex*> m_andLhsMidSources;  // LHS ranged-delay early endpoints
    std::vector<SvaStateVertex*> m_andRhsMidSources;  // RHS ranged-delay early endpoints
    AstNodeExpr* m_andLhsCondp = nullptr;  // OWNED; LHS final condition (may be nullptr)
    AstNodeExpr* m_andRhsCondp = nullptr;  // OWNED; RHS final condition (may be nullptr)
    // Reject sink for SAnd rejectOnFail wiring; not a state-signal source
    bool m_isRejectSink = false;
    // In-window vertex of a strong s_always[m:n]: if its state is still set at
    // end-of-simulation the universal-quantifier window never completed, which is
    // a liveness failure (IEEE 1800-2023 16.12.11 strong semantics).
    bool m_strongPending = false;
    // Ring carrying attempts whose enclosing strong property still requires a future tick.
    bool m_strongPendingRing = false;
    // Pending state introduced specifically by s_nexttime, whose end-of-simulation
    // failure must execute the corresponding assertion action block.
    bool m_strongNexttimePending = false;

    // CONSTRUCTORS
    explicit SvaStateVertex(V3Graph* graphp)
        : V3GraphVertex{graphp} {}
    ~SvaStateVertex() override {
        for (AstNodeExpr* cp : m_throughoutConds) VL_DO_DANGLING(cp->deleteTree(), cp);
        if (m_delayRingClearCondp)
            VL_DO_DANGLING(m_delayRingClearCondp->deleteTree(), m_delayRingClearCondp);
        if (m_abortClearp) VL_DO_DANGLING(m_abortClearp->deleteTree(), m_abortClearp);
        if (m_andLhsCondp) VL_DO_DANGLING(m_andLhsCondp->deleteTree(), m_andLhsCondp);
        if (m_andRhsCondp) VL_DO_DANGLING(m_andRhsCondp->deleteTree(), m_andRhsCondp);
    }
    // METHODS
    // LCOV_EXCL_START -- Graphviz dump only
    string name() const override {
        string name = "s" + cvtToStr(color());
        if (m_delayRingSize) {
            name += "\\n";
            name += m_isFixedDelayRing ? "fixed chain " : "range chain ";
            name += cvtToStr(m_delayRingSize) + " bits";
        }
        return name;
    }
    string dotColor() const override {
        if (m_isMatch) return "red";
        if (m_delayRingSize) return "blue";
        if (m_isAndCombiner) return "purple";
        return "black";
    }
    // LCOV_EXCL_STOP
    // Access per-vertex algorithm data (valid only during lowering phase)
    SvaVertexData* datap() const { return static_cast<SvaVertexData*>(userp()); }
};

// NFA transition edge -- clocked (##1) or combinational link (##0)
class SvaTransEdge final : public V3GraphEdge {
    VL_RTTI_IMPL(SvaTransEdge, V3GraphEdge)
public:
    AstNodeExpr* m_condp;  // Transition condition; nullptr = unconditional; OWNED
    bool m_consumesCycle;  // true = clocked edge (##1), false = link (##0/boolean)
    // Reject when source is active and condp is false; set only on
    // outermost required-step Link
    bool m_rejectOnFail = false;
    // Optional dynamic condition vertex for m_rejectOnFail. Used when the
    // success condition is another NFA state rather than a static expression.
    SvaStateVertex* m_condVtxp = nullptr;

    // CONSTRUCTORS
    SvaTransEdge(V3Graph* graphp, V3GraphVertex* fromp, V3GraphVertex* top, AstNodeExpr* condp,
                 bool consumesCycle)
        : V3GraphEdge{graphp, fromp, top, /*weight=*/1}
        , m_condp{condp}
        , m_consumesCycle{consumesCycle} {}
    ~SvaTransEdge() override {
        if (m_condp) VL_DO_DANGLING(m_condp->deleteTree(), m_condp);
    }
    // METHODS
    // LCOV_EXCL_START -- Graphviz dump only
    string dotLabel() const override { return m_consumesCycle ? "##1" : "link"; }
    string dotStyle() const override { return m_consumesCycle ? "" : "dashed"; }
    // LCOV_EXCL_STOP
    // Typed accessors for NFA vertices
    SvaStateVertex* fromVtxp() const { return static_cast<SvaStateVertex*>(fromp()); }
    SvaStateVertex* toVtxp() const { return static_cast<SvaStateVertex*>(top()); }
};

// NFA graph container
class SvaGraph final {
public:
    V3Graph m_graph;  // Owns all vertices and edges
    SvaStateVertex* m_startVertexp = nullptr;  // Trigger/start vertex
    SvaStateVertex* m_matchVertexp = nullptr;  // Sequence-match terminal vertex

    // Create a new state vertex
    SvaStateVertex* createStateVertex() { return new SvaStateVertex{&m_graph}; }
    // Create the match terminal vertex
    SvaStateVertex* createMatchVertex() {
        SvaStateVertex* const vtxp = createStateVertex();
        vtxp->m_isMatch = true;
        m_matchVertexp = vtxp;
        return vtxp;
    }
    // Add a clocked transition edge (##1)
    SvaTransEdge* addClockedEdge(SvaStateVertex* fromp, SvaStateVertex* top,
                                 AstNodeExpr* condp = nullptr) {
        return new SvaTransEdge{&m_graph, fromp, top, condp, /*consumesCycle=*/true};
    }
    // Add a combinational link (##0 / boolean condition)
    SvaTransEdge* addLink(SvaStateVertex* fromp, SvaStateVertex* top,
                          AstNodeExpr* condp = nullptr) {
        return new SvaTransEdge{&m_graph, fromp, top, condp, /*consumesCycle=*/false};
    }
    // Collect all edges into a flat vector for iteration.
    // Used by the lowering phase which needs global edge scans.
    std::vector<const SvaTransEdge*> allEdges() const {
        std::vector<const SvaTransEdge*> result;
        for (const V3GraphVertex& vtxr : m_graph.vertices()) {
            for (const V3GraphEdge& edger : vtxr.outEdges()) {
                result.push_back(static_cast<const SvaTransEdge*>(&edger));
            }
        }
        return result;
    }
};

//######################################################################
// Builder result: terminal vertex + optional final condition (match Link condition).
struct BuildResult final {
    SvaStateVertex* termVertexp;  // Primary terminal; contributes to both match and reject
    AstNodeExpr* finalCondp;  // nullptr = unconditional
    // Mid-window sources for range delays (pure boolean RHS): match-only (isUnbounded)
    std::vector<SvaStateVertex*> midSources;
    bool errorEmitted = false;  // Builder already emitted specific error; skip generic
    // For cover_sequence: when true, midSources already enumerate every
    // end-of-match, so wireMatchAndMidSources must NOT add the main
    // termVtxp -> matchVertex Link (would double-count via the merge vertex).
    bool termIsMidMerge = false;
    bool valid() const { return termVertexp != nullptr; }
    static BuildResult fail(bool errored = false) { return {nullptr, nullptr, {}, errored}; }
    static BuildResult failWithError() { return {nullptr, nullptr, {}, true}; }
};

// Parser-marked SAnd of overlapped implications: a property if/else/case.
static bool hasPropertyControlConjunction(const AstNodeExpr* nodep) {
    return nodep->exists([](const AstSAnd* andp) { return andp->propertyControl(); });
}

static AstConst* newTypedConstp(FileLine* const flp, const AstNodeDType* const dtypep,
                                const uint32_t value) {
    AstConst* const constp = new AstConst{flp, AstConst::DTyped{}, dtypep};
    constp->num().setLong(value);
    return constp;
}

static AstNodeExpr* sampled(AstNodeExpr* exprp) {
    return new AstSampled{exprp->fileline(), exprp, exprp->dtypep(), true};
}

static AstCExpr* assertCtlGetExpr(FileLine* flp, const char* query, VAssertType type,
                                  VAssertDirectiveType directiveType, AstVar* statep, int width) {
    AstCExpr* const exprp = new AstCExpr{flp, AstCExpr::Pure{}};
    if (statep) {
        exprp->add(new AstVarRef{flp, statep, VAccess::READ});
        exprp->add(".assertCtlGet(vlSymsp->_vm_contextp__, VerilatedAssertCtlQuery::"s + query
                   + ", "s + std::to_string(type) + ", "s + std::to_string(directiveType) + ")"s);
    } else {
        exprp->add("vlSymsp->_vm_contextp__->assertCtlGet(VerilatedAssertCtlQuery::"s + query
                   + ", "s + std::to_string(type) + ", "s + std::to_string(directiveType) + ")"s);
    }
    exprp->dtypeSetBitSized(width, VSigning::UNSIGNED);
    return exprp;
}

static const char* assertPassOnQuery(bool vacuous) {
    static constexpr const char* queries[2]
        = {"ASSERT_CTL_PASS_ON_NONVACUOUS", "ASSERT_CTL_PASS_ON_VACUOUS"};
    return queries[vacuous];
}

static AstNodeExpr* assertOnCond(FileLine* flp, VAssertType type,
                                 VAssertDirectiveType directiveType, AstVar* statep) {
    if (!v3Global.opt.assertOn()) { return new AstConst{flp, AstConst::BitFalse{}}; }
    return assertCtlGetExpr(flp, "ASSERT_CTL_ON", type, directiveType, statep, 1);
}

static AstNodeExpr* assertKillGet(FileLine* flp, VAssertType type,
                                  VAssertDirectiveType directiveType, AstVar* statep) {
    return assertCtlGetExpr(flp, "ASSERT_CTL_KILL", type, directiveType, statep, 32);
}

static AstNodeExpr* assertPassOnCond(FileLine* flp, VAssertType type,
                                     VAssertDirectiveType directiveType, bool vacuous,
                                     AstVar* statep) {
    if (!v3Global.opt.assertOn()) return new AstConst{flp, AstConst::BitFalse{}};
    return assertCtlGetExpr(flp, assertPassOnQuery(vacuous), type, directiveType, statep, 1);
}

static AstNodeExpr* assertFailOnCond(FileLine* flp, VAssertType type,
                                     VAssertDirectiveType directiveType, AstVar* statep) {
    if (!v3Global.opt.assertOn()) return new AstConst{flp, AstConst::BitFalse{}};
    return assertCtlGetExpr(flp, "ASSERT_CTL_FAIL_ON", type, directiveType, statep, 1);
}

static AstIf* newPassOnIf(FileLine* flp, AstNodeExpr* firep, AstNode* bodyp, VAssertType type,
                          VAssertDirectiveType directiveType, bool vacuous, AstVar* statep) {
    AstNodeExpr* const condp
        = new AstLogAnd{flp, firep, assertPassOnCond(flp, type, directiveType, vacuous, statep)};
    AstIf* const ifp = new AstIf{flp, condp, bodyp};
    ifp->isBoundsCheck(true);
    ifp->user1(true);
    return ifp;
}

static AstNodeStmt* newIfAssertFailOn(AstNode* bodyp, VAssertDirectiveType directiveType,
                                      VAssertType type, AstVar* statep) {
    FileLine* const flp = bodyp->fileline();
    AstNodeExpr* const condp = assertFailOnCond(flp, type, directiveType, statep);
    AstIf* const ifp = new AstIf{flp, condp, bodyp};
    ifp->isBoundsCheck(true);
    ifp->user1(true);
    return ifp;
}

//######################################################################
// NFA Builder

class SvaNfaBuilder final {
    static constexpr unsigned kRangeChainLimit = 256;

    SvaGraph& m_graph;  // NFA graph being built
    AstNodeModule* const m_modp;  // Module to receive hoisted sampled-prop temps
    V3UniqueNames& m_propTempNames;  // Module-shared temp-var name source
    std::vector<AstNodeExpr*> m_temporalGuardStack;  // Guards active across nested temporal states
    // Outer abort conditions, AND-ed as !cond into inner abort edges
    // (IEEE 1800-2023 16.12.14 outer-wraps-inner).
    std::vector<AstNodeExpr*> m_outerAbortStack;
    bool m_inUnboundedScope = false;  // Sticky: nodes created after inherit liveness
    bool m_markStrongPending = false;  // Mark new vertices as strong-property pending
    bool m_markStrongNexttimePending = false;  // Mark s_nexttime alignment vertices
    bool m_inFirstMatch = false;  // Suppress later endpoints beneath first_match
    // IEEE 1800-2023 16.14.3 cover sequence: each end-of-match fires the action,
    // not just the first. Builder builds parallel-branch (no first-match-wins)
    // topology when true. Default false preserves cover_property semantics.
    bool m_isCoverSeq = false;
    // Unsupported endpoint topology must reject, not ignore, or the wait hangs
    bool m_isSeqEvent = false;

    struct RangeDelayRejectInfo final {
        SvaStateVertex* startp = nullptr;
        unsigned range = 0;
        int rhsLen = 0;
    };

    bool enumerateAllEndpoints() const { return m_isCoverSeq && !m_inFirstMatch; }

    void warnEndpointUnsupported(FileLine* flp, const string& what) const {
        if (m_isSeqEvent) {
            flp->v3warn(E_UNSUPPORTED,
                        "Unsupported: sequence used as an event control with " << what);
        } else {
            flp->v3warn(COVERIGN, "Ignoring unsupported: cover sequence with " << what);
        }
    }

    AstNodeExpr* throughoutCond(AstNodeExpr* baseCondp, FileLine* flp) {
        if (m_temporalGuardStack.empty()) return baseCondp;
        // AND all active temporal guards (supports nesting)
        // Each must use $sampled values.
        AstNodeExpr* guardp = nullptr;
        for (AstNodeExpr* const condp : m_temporalGuardStack) {
            AstNodeExpr* const clonep = sampled(condp->cloneTreePure(false));
            if (!guardp) {
                guardp = clonep;
            } else {
                guardp = new AstLogAnd{flp, guardp, clonep};
            }
        }
        if (baseCondp) { guardp = new AstLogAnd{flp, baseCondp, guardp}; }
        return guardp;
    }

    static unsigned getConstUInt(AstNodeExpr* exprp) {
        AstNodeExpr* const constp = V3Const::constifyEdit(exprp->cloneTreePure(false));
        const AstConst* const cp = VN_CAST(constp, Const);
        const unsigned val = cp ? cp->toUInt() : 0;
        VL_DO_DANGLING(constp->deleteTree(), constp);
        return val;
    }

    // Static fixed-length analysis: clock ticks from entry to terminal, or -1.
    // Used by SIntersect to verify IEEE 1800-2023 16.9.6 equal-length precondition.
    //
    // Supported:
    //  - Boolean leaf (default)              -> 0
    //  - AstSExpr with fixed cycle delay     -> pre + N + body
    //  - AstSExpr with range delay M==N      -> pre + N + body
    //  - AstSThroughout                      -> length of rhsp (the seq)
    // Unsupported (returns -1):
    //  - Range delays with M != N            -> variable
    //  - Unbounded waits ##[M:$]             -> infinite/variable
    //  - ConsRep / SGotoRep / SAnd / SOr     -> defer (rare in intersect)
    //  - SIntersect nested in SIntersect     -> defer
    static int fixedLength(AstNodeExpr* nodep) {
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay()) return -1;
            unsigned delayCycles;
            if (delayp->isRangeDelay()) {
                if (delayp->isUnbounded()) return -1;  // LCOV_EXCL_LINE
                const unsigned minD = getConstUInt(delayp->lhsp());
                const unsigned maxD = getConstUInt(delayp->rhsp());
                if (minD != maxD) return -1;
                delayCycles = minD;
            } else {
                delayCycles = getConstUInt(delayp->lhsp());
            }
            int preLen = 0;
            if (AstNodeExpr* const prep = sexprp->preExprp()) {
                preLen = fixedLength(prep);
                if (preLen < 0) return -1;  // LCOV_EXCL_LINE
            }
            const int bodyLen = fixedLength(sexprp->exprp());
            if (bodyLen < 0) return -1;  // LCOV_EXCL_LINE
            return preLen + delayCycles + bodyLen;
        }
        if (AstSThroughout* const throughp = VN_CAST(nodep, SThroughout)) {
            return fixedLength(throughp->rhsp());
        }
        if (AstSOr* const orp = VN_CAST(nodep, SOr)) {
            // Alternatives must share one end cycle; buildSWithin relies on
            // this to pair the OR with an SIntersect.
            const int lhsLen = fixedLength(orp->lhsp());
            const int rhsLen = fixedLength(orp->rhsp());
            if (lhsLen < 0 || rhsLen < 0 || lhsLen != rhsLen) return -1;
            return lhsLen;
        }
        if (AstSWithin* const withinp = VN_CAST(nodep, SWithin)) {
            // `seq1 within seq2` ends at seq2's end cycle (IEEE 16.9.10).
            const int lhsLen = fixedLength(withinp->lhsp());
            const int rhsLen = fixedLength(withinp->rhsp());
            if (lhsLen < 0 || rhsLen < 0 || lhsLen > rhsLen) return -1;
            return rhsLen;
        }
        // LCOV_EXCL_START -- defensive: V3AssertPre rejects composite SVA ops
        // nested in an intersect arm before fixedLength runs (clock-context
        // resolution fails). Kept as a guard in case future parser relaxations
        // permit it.
        if (nodep->isMultiCycleSva()) return -1;
        // LCOV_EXCL_STOP
        // Plain boolean expression (no SVA constructs) -- 0 cycles.
        return 0;
    }

    // True for a fixed-length sequence whose one attempt has at most one endpoint.  Followed-by
    // starts a separate consequent for every antecedent endpoint; endpoint-multiplying operators
    // such as sequence 'or', 'within', and repetitions therefore need the dynamic attempt path
    // even when all of their possible matches happen to have the same length.
    static bool isSingleEndpointFixedSequence(AstNodeExpr* nodep) {
        if (nodep->exists([](const AstExprStmt*) { return true; })) return false;
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()) return false;
            if (delayp->isRangeDelay()
                && getConstUInt(delayp->lhsp()) != getConstUInt(delayp->rhsp())) {
                return false;
            }
            return (!sexprp->preExprp() || isSingleEndpointFixedSequence(sexprp->preExprp()))
                   && isSingleEndpointFixedSequence(sexprp->exprp());
        }
        if (AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            return !throughoutp->lhsp()->isMultiCycleSva()
                   && isSingleEndpointFixedSequence(throughoutp->rhsp());
        }
        return !nodep->isMultiCycleSva();
    }

    // Contiguous match-length range [lo,hi] for an operand whose length varies
    // from AT MOST ONE ranged cycle delay; {-1,-1} otherwise. Drives the
    // variable-length `intersect` lowering (IEEE 1800-2023 16.9.6): more than
    // one ranged delay would make the per-length realization ambiguous, so it
    // is reported unsupported rather than mis-paired.
    static std::pair<int, int> lengthRange(AstNodeExpr* nodep) {
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay()) return {-1, -1};
            std::pair<int, int> delayRange;
            if (delayp->isRangeDelay()) {
                if (delayp->isUnbounded()) return {-1, -1};
                const unsigned minD = getConstUInt(delayp->lhsp());
                const unsigned maxD = getConstUInt(delayp->rhsp());
                delayRange = {minD, maxD};
            } else {
                const unsigned d = getConstUInt(delayp->lhsp());
                delayRange = {d, d};
            }
            std::pair<int, int> preRange{0, 0};
            if (AstNodeExpr* const prep = sexprp->preExprp()) {
                preRange = lengthRange(prep);
                if (preRange.first < 0) return {-1, -1};
            }
            const std::pair<int, int> bodyRange = lengthRange(sexprp->exprp());
            if (bodyRange.first < 0) return {-1, -1};
            const int variableParts = (preRange.first != preRange.second)
                                      + (delayRange.first != delayRange.second)
                                      + (bodyRange.first != bodyRange.second);
            if (variableParts > 1) return {-1, -1};
            return {preRange.first + delayRange.first + bodyRange.first,
                    preRange.second + delayRange.second + bodyRange.second};
        }
        if (AstSThroughout* const throughp = VN_CAST(nodep, SThroughout)) {
            return lengthRange(throughp->rhsp());
        }
        if (nodep->isMultiCycleSva()) return {-1, -1};
        return {0, 0};  // plain boolean -- 0 cycles
    }

    // Clone `operand` with its sole variable ranged cycle delay pinned so the
    // total match length is exactly `len`. `lo` is the operand's minimum length
    // (lengthRange().first). A fixed operand has no such delay and is returned
    // as a plain clone (callers only request its single achievable length).
    static AstNodeExpr* realizeAtLength(AstNodeExpr* operand, int len, int lo) {
        AstNodeExpr* const clonep = operand->cloneTreePure(false);
        AstDelay* rangeDelayp = nullptr;
        clonep->foreach([&](AstDelay* dp) {
            if (!rangeDelayp && dp->isRangeDelay() && !dp->isUnbounded()
                && getConstUInt(dp->lhsp()) != getConstUInt(dp->rhsp())) {
                rangeDelayp = dp;
            }
        });
        if (rangeDelayp) {
            FileLine* const flp = rangeDelayp->fileline();
            const unsigned pinned = getConstUInt(rangeDelayp->lhsp()) + (len - lo);
            AstNodeExpr* const oldMinp = rangeDelayp->lhsp();
            oldMinp->replaceWith(new AstConst{flp, pinned});
            VL_DO_DANGLING(oldMinp->deleteTree(), oldMinp);
            // Drop the max bound so it lowers as a fixed `##d`, not `##[d:d]`.
            AstNode* const oldMaxp = rangeDelayp->rhsp()->unlinkFrBack();
            VL_DO_DANGLING(oldMaxp->deleteTree(), oldMaxp);
        }
        return clonep;
    }

    // Cuts AST size from O(N * sizeof(exprp)) to O(N) + O(sizeof(exprp)) by
    // sharing a single `VarRef` across N check edges. Hoist also matches the
    // IEEE 1800-2023 16.9.9 "single preponed-region snapshot" semantic for
    // any exprp -- even an impure one would now evaluate exactly once per
    // clock instead of N times. Orphan temps from failed builds are unused
    // MODULETEMPs and are removed by V3Dead.
    AstVar* tryHoistSampled(AstNodeExpr* exprp, FileLine* flp, unsigned cloneCount) {
        constexpr unsigned kHoistThreshold = 2;
        if (cloneCount < kHoistThreshold) return nullptr;
        AstVar* const tempVarp
            = new AstVar{flp, VVarType::MODULETEMP, m_propTempNames.get(exprp), exprp->dtypep()};
        m_modp->addStmtsp(tempVarp);
        AstAssign* const assignp = new AstAssign{flp, new AstVarRef{flp, tempVarp, VAccess::WRITE},
                                                 sampled(exprp->cloneTreePure(false))};
        m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::ALWAYS_COMB, nullptr, assignp});
        return tempVarp;
    }

    static AstNodeExpr* sampledRefOrClone(AstVar* hoistVarp, AstNodeExpr* exprp, FileLine* flp) {
        if (hoistVarp) return new AstVarRef{flp, hoistVarp, VAccess::READ};
        return sampled(exprp->cloneTreePure(false));
    }

    // Reject concurrent assertions whose unrolled vertex count would exceed
    // --assert-unroll-limit, so a pathological count cannot blow up compile time.
    static bool exceedsAssertUnrollLimit(AstNode* nodep, unsigned requested) {
        const int limit = v3Global.opt.assertUnrollLimit();
        if (limit >= 0 && requested <= static_cast<unsigned>(limit)) return false;
        nodep->v3error("Concurrent assertion repetition count "
                       << requested << " exceeds --assert-unroll-limit (" << limit
                       << "); raise '--assert-unroll-limit' to compile");
        return true;
    }

    // Create vertex and inherit temporal guards from the current scope.
    SvaStateVertex* scopedCreateVertex() {
        SvaStateVertex* const vtxp = m_graph.createStateVertex();
        for (AstNodeExpr* const cp : m_temporalGuardStack) {
            vtxp->m_throughoutConds.push_back(cp->cloneTreePure(false));
        }
        if (m_inUnboundedScope) vtxp->m_isUnbounded = true;
        if (m_markStrongPending) vtxp->m_strongPending = true;
        if (m_markStrongNexttimePending) vtxp->m_strongNexttimePending = true;
        return vtxp;
    }

    // AND current temporal guards into every edge/link.
    SvaTransEdge* guardedLink(SvaStateVertex* fromp, SvaStateVertex* top, AstNodeExpr* condp,
                              FileLine* flp) {
        return m_graph.addLink(fromp, top, throughoutCond(condp, flp));
    }
    SvaTransEdge* guardedLink(SvaStateVertex* fromp, SvaStateVertex* top, FileLine* flp) {
        return m_graph.addLink(fromp, top, throughoutCond(nullptr, flp));
    }
    SvaTransEdge* guardedEdge(SvaStateVertex* fromp, SvaStateVertex* top, AstNodeExpr* condp,
                              FileLine* flp) {
        return m_graph.addClockedEdge(fromp, top, throughoutCond(condp, flp));
    }
    SvaTransEdge* guardedEdge(SvaStateVertex* fromp, SvaStateVertex* top, FileLine* flp) {
        return m_graph.addClockedEdge(fromp, top, throughoutCond(nullptr, flp));
    }

    SvaStateVertex* addDelayChain(SvaStateVertex* startp, unsigned size, FileLine* flp,
                                  bool isFixed = true, AstNodeExpr* clearCondp = nullptr) {
        if (isFixed && size == 0) return startp;
        UASSERT_OBJ(size > 0, startp, "Delay chain needs at least one slot");
        if (isFixed && size == 1) {
            SvaStateVertex* const nextp = scopedCreateVertex();
            guardedEdge(startp, nextp, flp);
            return nextp;
        }
        SvaStateVertex* const ringVtxp = scopedCreateVertex();
        ringVtxp->m_isFixedDelayRing = isFixed;
        ringVtxp->m_delayRingSize = size;
        if (clearCondp) {
            UASSERT_OBJ(!isFixed, startp, "Fixed delay cannot have a clear condition");
            ringVtxp->m_delayRingClearCondp = clearCondp->cloneTreePure(false);
        }
        if (isFixed) {
            guardedEdge(startp, ringVtxp, flp);
        } else {
            guardedLink(startp, ringVtxp, flp);
        }
        return ringVtxp;
    }

    // Build NFA for an SExpr. finalCond = RHS (not yet added as a vertex).
    // isTopLevelStep: marks outermost required boolean check as rejectOnFail.
    // Apply a range delay `##[M:N]` to currentp. Returns true on success. On
    // failure, sets outErrorEmitted per semantic-error policy and returns false.
    bool applyRangeDelay(AstDelay* delayp, AstNodeExpr* rhsExprp, SvaStateVertex*& currentp,
                         std::vector<SvaStateVertex*>& midSources, FileLine* flp,
                         bool& outErrorEmitted, RangeDelayRejectInfo* rangeRejectInfop = nullptr) {
        const unsigned minDelay = getConstUInt(delayp->lhsp());
        if (delayp->isUnbounded()) {
            // `##[M:$]`: wait M cycles, then self-loop waiting for the match
            // condition. Unbounded = liveness, so no reject.
            currentp = addDelayChain(currentp, minDelay, flp);
            guardedEdge(currentp, currentp, flp);
            currentp->m_isUnbounded = true;
            m_inUnboundedScope = true;
            return true;
        }
        const unsigned maxDelay = getConstUInt(delayp->rhsp());
        if (minDelay == maxDelay) {
            currentp = addDelayChain(currentp, minDelay, flp);
            return true;
        }
        const unsigned range = maxDelay - minDelay;
        currentp = addDelayChain(currentp, minDelay, flp);
        // kChainLimit bounds per-attempt unrolled vertices. Above this, a
        // ring buffer (constant-size state) is used instead, so the vertex
        // count is O(1) in range regardless of user input; no adversarial N
        // blowup is possible.
        // IEEE 1800-2023 16.14.3: only a small bounded range before a plain
        // boolean enumerates every end-of-match below. The counter FSM drops
        // overlapping ends and the nested-sequence merge collapses them, so
        // reject those for a cover sequence rather than under-count.
        if (enumerateAllEndpoints() && (range > kRangeChainLimit || VN_IS(rhsExprp, SExpr))) {
            warnEndpointUnsupported(flp, "this ranged cycle delay");
            outErrorEmitted = true;
            return false;
        }
        if (range > kRangeChainLimit) {
            currentp = addDelayChain(currentp, range + 1U, flp, false,
                                     rhsExprp->isMultiCycleSva() ? nullptr : rhsExprp);
        } else if (VN_IS(rhsExprp, SExpr)) {
            // Nested-SExpr RHS: merge all [M,N] positions. Candidate-local misses
            // are not assertion rejects while a later position can still match.
            if (rangeRejectInfop) {
                const int rhsLen = fixedLength(rhsExprp);
                if (rhsLen >= 0) *rangeRejectInfop = {currentp, range, rhsLen};
            }
            SvaStateVertex* const mergeVtxp = scopedCreateVertex();
            mergeVtxp->m_isUnbounded = true;
            guardedLink(currentp, mergeVtxp, flp);
            for (unsigned i = 0; i < range; ++i) {
                SvaStateVertex* const nextVtxp = scopedCreateVertex();
                guardedEdge(currentp, nextVtxp, flp);
                guardedLink(nextVtxp, mergeVtxp, flp);
                currentp = nextVtxp;
            }
            currentp = mergeVtxp;
            m_inUnboundedScope = true;
        } else {
            // Pure boolean RHS: register chain. Each mid-position links to
            // match (match-only); last position is the reject source.
            // For cover_sequence (IEEE 1800-2023 16.14.3) the advance edge is
            // unconditional so every (start, end) pair fires independently --
            // dropping NOT(b) turns "first-match-wins" into "every end fires".
            AstVar* const hoistVarp
                = enumerateAllEndpoints() ? nullptr : tryHoistSampled(rhsExprp, flp, range);
            midSources.push_back(currentp);
            for (unsigned i = 0; i < range; ++i) {
                SvaStateVertex* const nextVtxp = scopedCreateVertex();
                if (enumerateAllEndpoints()) {
                    guardedEdge(currentp, nextVtxp, flp);
                } else {
                    AstNodeExpr* const notExprp
                        = new AstLogNot{flp, sampledRefOrClone(hoistVarp, rhsExprp, flp)};
                    guardedEdge(currentp, nextVtxp, notExprp, flp);
                }
                if (i < range - 1) midSources.push_back(nextVtxp);
                currentp = nextVtxp;
            }
        }
        return true;
    }

    void addFiniteRangeReject(const RangeDelayRejectInfo& info, const BuildResult& result,
                              FileLine* flp) {
        if (!info.startp) return;

        SvaStateVertex* const expiryVtxp
            = addDelayChain(info.startp, info.range + info.rhsLen, flp);
        SvaStateVertex* const expiryMatchp = scopedCreateVertex();
        std::vector<SvaStateVertex*> sources = result.midSources;
        sources.push_back(result.termVertexp);
        for (SvaStateVertex* const srcp : sources) {
            AstNodeExpr* const condp
                = result.finalCondp ? sampled(result.finalCondp->cloneTreePure(false)) : nullptr;
            SvaStateVertex* const successNowp = scopedCreateVertex();
            guardedLink(srcp, successNowp, condp, flp);
            SvaStateVertex* stagep = successNowp;
            guardedLink(stagep, expiryMatchp, flp);
            for (unsigned i = 0; i < info.range; ++i) {
                SvaStateVertex* const nextp = scopedCreateVertex();
                guardedEdge(stagep, nextp, flp);
                stagep = nextp;
                guardedLink(stagep, expiryMatchp, flp);
            }
        }

        SvaStateVertex* const sinkVtxp = m_graph.createStateVertex();
        sinkVtxp->m_isRejectSink = true;
        SvaTransEdge* const rejectp = m_graph.addLink(expiryVtxp, sinkVtxp);
        rejectp->m_rejectOnFail = true;
        rejectp->m_condVtxp = expiryMatchp;
    }

    static bool isExactEmptySequence(const AstNodeExpr* nodep) {
        const AstSConsRep* const repp = VN_CAST(nodep, SConsRep);
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        return countp && countp->isZero() && !repp->unbounded() && !repp->maxCountp();
    }

    static bool isZeroMinRep(const AstNodeExpr* nodep) {
        if (const AstSGotoRep* const repp = VN_CAST(nodep, SGotoRep)) {
            const AstConst* const countp = VN_CAST(repp->countp(), Const);
            return countp && countp->isZero();
        }
        if (const AstSNonConsRep* const repp = VN_CAST(nodep, SNonConsRep)) {
            const AstConst* const countp = VN_CAST(repp->countp(), Const);
            return countp && countp->isZero();
        }
        return false;
    }

    BuildResult buildZeroMinConcat(AstSExpr* sexprp, SvaStateVertex* entryVtxp,
                                   bool isTopLevelStep) {
        FileLine* const flp = sexprp->fileline();
        AstNodeExpr* const repp = sexprp->preExprp();
        AstNodeExpr* positiveRepp = nullptr;
        AstNodeExpr* zeroCountTailp = nullptr;
        AstNodeExpr* maxCountp = nullptr;
        AstNodeExpr* repeatedExprp = nullptr;
        if (const AstSGotoRep* const gotop = VN_CAST(repp, SGotoRep)) {
            maxCountp = gotop->maxCountp();
            repeatedExprp = gotop->exprp();
            if (maxCountp && (VN_IS(maxCountp, Unbounded) || getConstUInt(maxCountp) != 0)) {
                positiveRepp
                    = new AstSGotoRep{flp, repeatedExprp->cloneTreePure(false),
                                      new AstConst{flp, 1U}, maxCountp->cloneTreePure(false)};
            }
        } else {
            const AstSNonConsRep* const nonconsp = VN_AS(repp, SNonConsRep);
            maxCountp = nonconsp->maxCountp();
            repeatedExprp = nonconsp->exprp();
            if (maxCountp && (VN_IS(maxCountp, Unbounded) || getConstUInt(maxCountp) != 0)) {
                positiveRepp
                    = new AstSNonConsRep{flp, repeatedExprp->cloneTreePure(false),
                                         new AstConst{flp, 1U}, maxCountp->cloneTreePure(false)};
            }
            // The zero-count case of nonconsecutive repetition is not only an empty match. It
            // may extend through any positive run of !expr before the first occurrence.
            zeroCountTailp
                = new AstSConsRep{flp, new AstLogNot{flp, repeatedExprp->cloneTreePure(false)},
                                  new AstConst{flp, 1U}, nullptr, /*unbounded=*/true};
            zeroCountTailp->dtypeSetBit();
        }
        if (positiveRepp) positiveRepp->dtypeSetBit();

        AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
        AstNodeExpr* emptyBranchp = nullptr;
        if (delayp->isRangeDelay()) {
            const unsigned lo = getConstUInt(delayp->lhsp());
            if (delayp->isUnbounded() || getConstUInt(delayp->rhsp()) != 0) {
                const unsigned shiftedLo = lo ? lo - 1 : 0;
                AstDelay* const shiftedp
                    = new AstDelay{flp, new AstConst{flp, shiftedLo}, /*isCycle=*/true};
                shiftedp->rhsp(delayp->isUnbounded()
                                   ? static_cast<AstNodeExpr*>(new AstUnbounded{flp})
                                   : static_cast<AstNodeExpr*>(
                                         new AstConst{flp, getConstUInt(delayp->rhsp()) - 1}));
                emptyBranchp = new AstSExpr{flp, shiftedp, sexprp->exprp()->cloneTreePure(false)};
                emptyBranchp->dtypeSetBit();
            }
        } else {
            const unsigned delay = getConstUInt(delayp->lhsp());
            if (delay == 1) {
                emptyBranchp = sexprp->exprp()->cloneTreePure(false);
            } else if (delay > 1) {
                AstDelay* const shiftedp
                    = new AstDelay{flp, new AstConst{flp, delay - 1}, /*isCycle=*/true};
                emptyBranchp = new AstSExpr{flp, shiftedp, sexprp->exprp()->cloneTreePure(false)};
                emptyBranchp->dtypeSetBit();
            }
        }
        if (!emptyBranchp) emptyBranchp = new AstConst{flp, AstConst::BitFalse{}};

        AstNodeExpr* loweringp = emptyBranchp;
        if (zeroCountTailp) {
            AstSExpr* const tailBranchp
                = new AstSExpr{flp, zeroCountTailp, delayp->cloneTreePure(false),
                               sexprp->exprp()->cloneTreePure(false)};
            tailBranchp->dtypeSetBit();
            loweringp = new AstSOr{flp, loweringp, tailBranchp};
            loweringp->dtypeSetBit();
        }
        if (positiveRepp) {
            AstSExpr* const positiveBranchp
                = new AstSExpr{flp, positiveRepp, delayp->cloneTreePure(false),
                               sexprp->exprp()->cloneTreePure(false)};
            positiveBranchp->dtypeSetBit();
            loweringp = new AstSOr{flp, loweringp, positiveBranchp};
            loweringp->dtypeSetBit();
        }
        return buildFromLoweringTree(loweringp, entryVtxp, isTopLevelStep);
    }

    BuildResult buildSExpr(AstSExpr* sexprp, SvaStateVertex* entryVtxp,
                           bool isTopLevelStep = false) {
        AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
        if (!delayp || !delayp->isCycleDelay()) return BuildResult::fail();

        FileLine* const flp = sexprp->fileline();
        AstNodeExpr* const exprp = sexprp->exprp();

        // A cover sequence executes its action for every end-of-match.  The ordinary NFA
        // range path merges a multi-cycle RHS and therefore loses which delay branch reached
        // the endpoint.  For a bounded range around single-endpoint fixed sequences, retain
        // that identity by lowering each legal delay to an independent sequence-or branch.
        // buildOrMerge then exposes every branch endpoint separately to cover lowering.
        const bool boundedSingleEndpointCoverRange
            = enumerateAllEndpoints() && delayp->isRangeDelay() && !delayp->isUnbounded()
              && isSingleEndpointFixedSequence(exprp)
              && (!sexprp->preExprp() || isSingleEndpointFixedSequence(sexprp->preExprp()));
        const unsigned coverRangeLo
            = boundedSingleEndpointCoverRange ? getConstUInt(delayp->lhsp()) : 0U;
        const unsigned coverRangeHi
            = boundedSingleEndpointCoverRange ? getConstUInt(delayp->rhsp()) : 0U;
        if (boundedSingleEndpointCoverRange && coverRangeHi >= coverRangeLo
            && !exprp->isMultiCycleSva() && coverRangeHi - coverRangeLo > kRangeChainLimit) {
            // The compact static ring loses endpoint multiplicity.  Leave a wide Boolean range
            // intact for V3AssertPre's per-attempt runtime endpoint enumerator.
            return BuildResult::fail();
        }
        if (boundedSingleEndpointCoverRange && coverRangeHi >= coverRangeLo
            && exprp->isMultiCycleSva()) {
            const unsigned lo = coverRangeLo;
            const unsigned hi = coverRangeHi;
            if (hi < lo) return BuildResult::fail();  // Diagnosed during width/type checking.
            const uint64_t endpointCount = static_cast<uint64_t>(hi) - lo + 1U;
            const int limit = v3Global.opt.assertUnrollLimit();
            if (limit >= 0 && endpointCount > static_cast<uint64_t>(limit)) {
                warnEndpointUnsupported(flp, "this ranged cycle delay");
                return BuildResult::failWithError();
            }
            SvaStateVertex* const mergeVtxp = scopedCreateVertex();
            std::vector<SvaStateVertex*> endpoints;
            endpoints.reserve(static_cast<size_t>(endpointCount));
            for (unsigned delay = lo;; ++delay) {
                AstDelay* const fixedDelayp
                    = new AstDelay{flp, new AstConst{flp, delay}, /*isCycle=*/true};
                AstSExpr* const branchp
                    = sexprp->preExprp()
                          ? new AstSExpr{flp, sexprp->preExprp()->cloneTreePure(false),
                                         fixedDelayp, exprp->cloneTreePure(false)}
                          : new AstSExpr{flp, fixedDelayp, exprp->cloneTreePure(false)};
                branchp->dtypeSetBit();
                const BuildResult branch = buildExpr(branchp, entryVtxp, isTopLevelStep);
                if (!branch.valid()) {
                    VL_DO_DANGLING(branchp->deleteTree(), branchp);
                    return BuildResult::fail(branch.errorEmitted);
                }
                UASSERT_OBJ(branch.midSources.empty() && !branch.termIsMidMerge, branchp,
                            "Single-endpoint range branch produced multiple endpoints");
                SvaStateVertex* const endpointp = scopedCreateVertex();
                if (branch.finalCondp) {
                    guardedLink(branch.termVertexp, endpointp,
                                sampled(branch.finalCondp->cloneTreePure(false)), flp);
                } else {
                    guardedLink(branch.termVertexp, endpointp, flp);
                }
                guardedLink(endpointp, mergeVtxp, flp);
                endpoints.push_back(endpointp);
                VL_DO_DANGLING(branchp->deleteTree(), branchp);
                if (delay == hi) break;
            }
            BuildResult result{mergeVtxp, nullptr, std::move(endpoints)};
            result.termIsMidMerge = true;
            return result;
        }
        if (enumerateAllEndpoints() && delayp->isRangeDelay() && !delayp->isUnbounded()
            && exprp->isMultiCycleSva() && exprp->exists([](const AstDelay* nestedp) {
                   return nestedp->isCycleDelay() && nestedp->isRangeDelay()
                          && !nestedp->isUnbounded();
               })) {
            // V3AssertPre expands the finite Cartesian endpoint set into independent attempt
            // branches, retaining simultaneous endpoints instead of merging their state bits.
            return BuildResult::fail();
        }

        if (sexprp->preExprp() && isZeroMinRep(sexprp->preExprp())) {
            return buildZeroMinConcat(sexprp, entryVtxp, isTopLevelStep);
        }

        // IEEE 1800-2023 16.9.2.1 gives empty matches special concatenation rules; an
        // empty sequence is not Boolean true. Handle the exact-zero cases before the general
        // graph builder loses the distinction between an empty match and an endpoint match.
        const bool preIsEmpty = sexprp->preExprp() && isExactEmptySequence(sexprp->preExprp());
        const bool rhsIsEmpty = isExactEmptySequence(exprp);
        if ((preIsEmpty || rhsIsEmpty) && !delayp->isRangeDelay()) {
            const unsigned delayCycles = getConstUInt(delayp->lhsp());
            if (delayCycles == 0 || (preIsEmpty && rhsIsEmpty)) {
                return {entryVtxp, new AstConst{flp, AstConst::BitFalse{}}, {}};
            }
            if (preIsEmpty) {
                SvaStateVertex* const currentp = addDelayChain(entryVtxp, delayCycles - 1, flp);
                return buildExpr(exprp, currentp, isTopLevelStep);
            }

            const BuildResult pre = buildExpr(sexprp->preExprp(), entryVtxp, isTopLevelStep);
            if (!pre.valid()) return pre;
            SvaStateVertex* currentp = pre.termVertexp;
            if (pre.finalCondp) {
                SvaStateVertex* const condVtxp = scopedCreateVertex();
                guardedLink(currentp, condVtxp, sampled(pre.finalCondp->cloneTreePure(false)),
                            flp);
                freeUnlinkedCondp(pre.finalCondp);
                currentp = condVtxp;
            }
            currentp = addDelayChain(currentp, delayCycles - 1, flp);
            return {currentp, new AstConst{flp, AstConst::BitTrue{}}, {}};
        }

        // Handle LHS (preExpr)
        SvaStateVertex* currentp = entryVtxp;
        if (AstNodeExpr* const preExprp = sexprp->preExprp()) {
            const BuildResult pre = buildExpr(preExprp, currentp, isTopLevelStep);
            if (!pre.valid()) return BuildResult::fail(pre.errorEmitted);  // LCOV_EXCL_LINE
            if (pre.finalCondp) {
                SvaStateVertex* const condVtxp = scopedCreateVertex();
                SvaTransEdge* const edgep = guardedLink(
                    pre.termVertexp, condVtxp, sampled(pre.finalCondp->cloneTreePure(false)), flp);
                if (isTopLevelStep && !pre.termVertexp->m_isUnbounded && !m_inUnboundedScope) {
                    // Do not mark liveness sources: first boolean check is deferred.
                    edgep->m_rejectOnFail = true;
                }
                freeUnlinkedCondp(pre.finalCondp);
                currentp = condVtxp;
            } else {
                currentp = pre.termVertexp;
            }
        }

        // Handle delay
        std::vector<SvaStateVertex*> rangeMidSources;
        RangeDelayRejectInfo rangeRejectInfo;
        const bool addRangeReject = isTopLevelStep && !m_inUnboundedScope;
        if (delayp->isRangeDelay()) {
            bool errorEmitted = false;
            if (!applyRangeDelay(delayp, sexprp->exprp(), currentp, rangeMidSources, flp,
                                 errorEmitted, addRangeReject ? &rangeRejectInfo : nullptr)) {
                return BuildResult::fail(errorEmitted);
            }
        } else {
            const unsigned delayCycles = getConstUInt(delayp->lhsp());
            currentp = addDelayChain(currentp, delayCycles, flp);
        }

        // Multi-cycle RHS: recurse (only plain boolean is returned as finalCondp).
        if (exprp->isMultiCycleSva()) {
            const BuildResult result = buildExpr(exprp, currentp, isTopLevelStep);
            if (result.valid()) addFiniteRangeReject(rangeRejectInfo, result, flp);
            return result;
        }
        return {currentp, exprp, std::move(rangeMidSources)};
    }

    BuildResult buildConsRep(AstSConsRep* repp, SvaStateVertex* entryVtxp,
                             bool isTopLevelStep = false) {
        FileLine* const flp = repp->fileline();
        AstNodeExpr* const exprp = repp->exprp();
        // Multi-cycle expr in ConsRep not yet supported; bail to avoid invalid AST.
        if (exprp->isMultiCycleSva()) {
            repp->v3warn(E_UNSUPPORTED, "Unsupported: multi-cycle sequence expression inside"
                                        " consecutive repetition (IEEE 1800-2023 16.9.2)");
            return BuildResult::failWithError();
        }
        const unsigned minN = getConstUInt(repp->countp());

        // Sum sites across prefix + unbounded/range tail so one hoist covers
        // every check edge of this repetition.
        unsigned totalSites = minN;
        if (repp->unbounded()) {
            totalSites += 1;
        } else if (repp->maxCountp()) {
            totalSites += getConstUInt(repp->maxCountp()) - minN;
        }
        if (exceedsAssertUnrollLimit(repp, totalSites)) return BuildResult::failWithError();
        AstVar* const hoistVarp = tryHoistSampled(exprp, flp, totalSites);

        // Cover-sequence (IEEE 1800-2023 16.14.3): collect each end-of-match
        // position so they all fire the action, not just the merged terminal.
        std::vector<SvaStateVertex*> consMidSources;

        SvaStateVertex* currentp = entryVtxp;
        for (unsigned i = 0; i < minN; ++i) {
            if (i > 0) {
                SvaStateVertex* const nextp = scopedCreateVertex();
                guardedEdge(currentp, nextp, flp);
                currentp = nextp;
            }
            // Every repetition in the minimum prefix is required.
            SvaStateVertex* const condVtxp = scopedCreateVertex();
            SvaTransEdge* const linkp
                = guardedLink(currentp, condVtxp, sampledRefOrClone(hoistVarp, exprp, flp), flp);
            if (isTopLevelStep) linkp->m_rejectOnFail = true;
            currentp = condVtxp;
        }
        // After minN: currentp is the first valid end-of-match position for [*m:n].
        if (enumerateAllEndpoints() && (repp->unbounded() || repp->maxCountp())) {
            consMidSources.push_back(currentp);
        }

        if (repp->unbounded()) {
            if (minN == 0) {
                SvaStateVertex* const waitVtxp = scopedCreateVertex();
                guardedEdge(currentp, waitVtxp, flp);
                SvaStateVertex* const checkVtxp = scopedCreateVertex();
                guardedLink(waitVtxp, checkVtxp, sampledRefOrClone(hoistVarp, exprp, flp), flp);
                guardedEdge(checkVtxp, waitVtxp, flp);
                guardedLink(currentp, checkVtxp, flp);
                currentp = checkVtxp;
            } else {
                SvaStateVertex* const loopBackVtxp = scopedCreateVertex();
                guardedEdge(currentp, loopBackVtxp, flp);
                SvaStateVertex* const reCheckVtxp = scopedCreateVertex();
                guardedLink(loopBackVtxp, reCheckVtxp, sampledRefOrClone(hoistVarp, exprp, flp),
                            flp);
                guardedEdge(reCheckVtxp, loopBackVtxp, flp);
                guardedLink(reCheckVtxp, currentp, flp);
            }
            currentp->m_isUnbounded = true;
            m_inUnboundedScope = true;
        } else if (repp->maxCountp()) {
            const unsigned maxN = getConstUInt(repp->maxCountp());
            SvaStateVertex* const mergeVtxp = scopedCreateVertex();
            guardedLink(currentp, mergeVtxp, flp);
            for (unsigned i = minN; i < maxN; ++i) {
                SvaStateVertex* const nextVtxp = scopedCreateVertex();
                guardedEdge(currentp, nextVtxp, flp);
                SvaStateVertex* const checkVtxp = scopedCreateVertex();
                guardedLink(nextVtxp, checkVtxp, sampledRefOrClone(hoistVarp, exprp, flp), flp);
                guardedLink(checkVtxp, mergeVtxp, flp);
                currentp = checkVtxp;
                if (enumerateAllEndpoints()) consMidSources.push_back(checkVtxp);
            }
            currentp = mergeVtxp;
        }
        // finalCond = nullptr (already checked via Links)
        BuildResult res;
        res.termVertexp = currentp;
        res.finalCondp = nullptr;
        res.midSources = std::move(consMidSources);
        // mergeVtxp is the OR of all the end-positions we already pushed to
        // midSources, so the main termVtxp -> matchVertex Link would duplicate.
        res.termIsMidMerge = enumerateAllEndpoints() && !res.midSources.empty();
        return res;
    }

    // always[lo:hi] / s_always[lo:hi] (IEEE 1800-2023 16.12.11).
    BuildResult buildPropAlways(AstPropAlways* nodep, SvaStateVertex* entryVtxp,
                                bool isTopLevelStep = false) {
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const propp = nodep->propp();
        const unsigned lo = getConstUInt(nodep->loBoundp());
        if (VN_IS(nodep->hiBoundp(), Unbounded)) {
            // Weak always [lo:$]: unbounded upper bound (IEEE 1800-2023 16.12.11).
            // p must hold at every clock tick at least lo cycles after the attempt
            // start; those ticks are not required to exist, so there is no
            // end-of-trace obligation (weak). The self-loop keeps the attempt live
            // every cycle; each observed cycle is a safety obligation, so a false p
            // rejects immediately.
            UASSERT_OBJ(!nodep->isStrong(), nodep, "Unbounded always must be weak (V3Width)");
            SvaStateVertex* const livep = addDelayChain(entryVtxp, lo, flp);
            livep->m_isUnbounded = true;
            guardedEdge(livep, livep, flp);  // stay active every subsequent cycle
            SvaStateVertex* const sinkp = m_graph.createStateVertex();
            sinkp->m_isRejectSink = true;
            SvaTransEdge* const rejEdgep
                = guardedLink(livep, sinkp, sampled(propp->cloneTreePure(false)), flp);
            if (isTopLevelStep) rejEdgep->m_rejectOnFail = true;
            return {livep, nullptr, {}};
        }
        const unsigned hi = getConstUInt(nodep->hiBoundp());
        // Strong s_always[m:n]: mark every in-window registered vertex so an
        // attempt still mid-window at end-of-simulation is reported as a liveness
        // failure (IEEE strong: the n+1 ticks must exist). An attempt that has
        // completed earlier in the trace has already cleared its state, so it is
        // not flagged; an attempt whose final tick coincides with $finish is still
        // flagged, matching the strong reference. Weak always[m:n] is not marked.
        VL_RESTORER(m_markStrongPending);
        m_markStrongPending = nodep->isStrong();
        // Check the first in-window tick, then reuse a guarded fixed-delay ring
        // for the remaining ticks instead of creating one state per cycle.
        SvaStateVertex* currentp = addDelayChain(entryVtxp, lo, flp);
        SvaStateVertex* const checkp = scopedCreateVertex();
        SvaTransEdge* const linkp
            = guardedLink(currentp, checkp, sampled(propp->cloneTreePure(false)), flp);
        if (isTopLevelStep) linkp->m_rejectOnFail = true;
        currentp = checkp;
        m_temporalGuardStack.push_back(propp);
        currentp = addDelayChain(currentp, hi - lo, flp);
        if (nodep->isStrong() && currentp->m_delayRingSize) currentp->m_strongPendingRing = true;
        m_temporalGuardStack.pop_back();
        return {currentp, propp, {}};
    }

    // nexttime[n] / s_nexttime[n] (IEEE 1800-2023 16.12.10). The outer operator
    // only controls whether the n alignment ticks must exist. Once tick n exists,
    // the nested property keeps its own weak/strong semantics.
    BuildResult buildPropNexttime(AstPropNexttime* nodep, SvaStateVertex* entryVtxp,
                                  bool isTopLevelStep = false) {
        const unsigned ticks = getConstUInt(nodep->ticksp());
        if (ticks == 0) return buildExpr(nodep->propp(), entryVtxp, isTopLevelStep);
        if (exceedsAssertUnrollLimit(nodep, ticks)) return BuildResult::failWithError();

        const bool inheritedStrong = m_markStrongPending;
        const bool inheritedNexttimeStrong = m_markStrongNexttimePending;
        VL_RESTORER(m_markStrongPending);
        VL_RESTORER(m_markStrongNexttimePending);
        m_markStrongPending = inheritedStrong || nodep->isStrong();
        m_markStrongNexttimePending = nodep->isStrong();
        SvaStateVertex* const alignedp = addDelayChain(entryVtxp, ticks, nodep->fileline());
        if (m_markStrongPending && alignedp->m_delayRingSize) {
            alignedp->m_strongPendingRing = true;
        }
        m_markStrongPending = inheritedStrong;
        m_markStrongNexttimePending = inheritedNexttimeStrong;
        return buildExpr(nodep->propp(), alignedp, isTopLevelStep);
    }

    // A finite eventually window is the existential counterpart of a ranged
    // sequence delay: the nested property may start at any offset in [lo, hi].
    // Keep it in the static NFA so it composes with implication and other NFA
    // operators. Unbounded eventually stays on the process path, which retains
    // one identity per overlapping live attempt at end of simulation.
    BuildResult buildEventually(AstSEventually* nodep, SvaStateVertex* entryVtxp,
                                bool /*isTopLevelStep*/ = false) {
        if (VN_IS(nodep->hiBoundp(), Unbounded) || nodep->exprp()->isMultiCycleSva()) {
            return BuildResult::fail();
        }

        const unsigned lo = getConstUInt(nodep->loBoundp());
        const unsigned hi = getConstUInt(nodep->hiBoundp());
        FileLine* const flp = nodep->fileline();

        AstDelay* const delayp = new AstDelay{flp, new AstConst{flp, lo}, true};
        delayp->rhsp(new AstConst{flp, hi});
        SvaStateVertex* currentp = entryVtxp;
        std::vector<SvaStateVertex*> midSources;
        bool errorEmitted = false;
        {
            VL_RESTORER(m_markStrongPending);
            m_markStrongPending = m_markStrongPending || nodep->isStrong();
            if (!applyRangeDelay(delayp, nodep->exprp(), currentp, midSources, flp,
                                 errorEmitted)) {
                VL_DO_DANGLING(delayp->deleteTree(), delayp);
                return BuildResult::fail(errorEmitted);
            }
        }
        VL_DO_DANGLING(delayp->deleteTree(), delayp);

        return {currentp, nodep->exprp(), std::move(midSources)};
    }

    BuildResult buildGotoRep(AstSGotoRep* repp, SvaStateVertex* entryVtxp) {
        FileLine* const flp = repp->fileline();
        AstNodeExpr* const exprp = repp->exprp();
        const unsigned minN = getConstUInt(repp->countp());
        if (minN == 0) return BuildResult::fail();
        const bool unboundedMax = VN_IS(repp->maxCountp(), Unbounded);
        const bool hasMax = repp->maxCountp() && !unboundedMax;
        const unsigned maxN = hasMax ? getConstUInt(repp->maxCountp()) : minN;
        if (exceedsAssertUnrollLimit(repp, maxN)) return BuildResult::failWithError();

        if (enumerateAllEndpoints() && !m_isSeqEvent) {
            // Several matches may wait across false cycles, but the NFA stores only one bit for
            // them, so a cover sequence action block could run too few times.  V3AssertPre's
            // per-attempt endpoint process retains exact, finite-ranged, and unbounded-ranged
            // multiplicity and also owns cancellation of indefinitely live attempts.
            return BuildResult::fail();
        }

        // A sequence event is level-insensitive within one time slot: firing the synthesized
        // event more than once before waiters resume has the same observable result as firing it
        // once.  Unlike a user cover-sequence action, it can therefore use the set-valued NFA;
        // retain one source per distinct endpoint state so later-cycle matches keep firing.
        std::vector<SvaStateVertex*> eventEndpoints;

        // Wait + match per iter -> 2 sites per iteration; range form needs
        // sites for every iteration in [0..maxN). NOT($sampled(x)) matches
        // $sampled(NOT(x)) at the value level (IEEE 1800-2023 16.9.9);
        // purity is enforced uniformly via cloneTreePure inside sampledRefOrClone.
        AstVar* const hoistVarp = tryHoistSampled(exprp, flp, 2U * maxN);
        SvaStateVertex* currentp = entryVtxp;
        // Build minN match-wait chains to reach the first accept point.
        for (unsigned i = 0; i < minN; ++i) {
            SvaStateVertex* const waitVtxp = scopedCreateVertex();
            // Edge (not Link) for all iterations: IEEE expansion ##1 before each
            // match. A Link at i==0 was wrong -- it allowed same-cycle matching
            // and was discarded by Phase 2 (waitNode has a self-loop Edge).
            guardedEdge(currentp, waitVtxp, flp);
            AstNodeExpr* const waitCondp
                = new AstLogNot{flp, sampledRefOrClone(hoistVarp, exprp, flp)};
            guardedEdge(waitVtxp, waitVtxp, waitCondp, flp);
            SvaStateVertex* const matchVtxp = scopedCreateVertex();
            guardedLink(waitVtxp, matchVtxp, sampledRefOrClone(hoistVarp, exprp, flp), flp);
            currentp = matchVtxp;
        }
        if (!repp->maxCountp()) {
            currentp->m_isUnbounded = true;  // [->N] waits unboundedly
            m_inUnboundedScope = true;
            return {currentp, nullptr, {}};
        }
        if (unboundedMax) {
            // Every occurrence at or above the lower bound is an endpoint. Feed each endpoint
            // into the shared terminal while a parallel wait loop remains live for later
            // occurrences (IEEE 1800-2023 16.9.2, finite but unbounded maximum).
            SvaStateVertex* const mergeVtxp = scopedCreateVertex();
            guardedLink(currentp, mergeVtxp, flp);
            if (m_isSeqEvent) eventEndpoints.push_back(currentp);
            SvaStateVertex* const waitVtxp = scopedCreateVertex();
            guardedEdge(currentp, waitVtxp, flp);
            guardedEdge(waitVtxp, waitVtxp,
                        new AstLogNot{flp, sampledRefOrClone(hoistVarp, exprp, flp)}, flp);
            SvaStateVertex* const matchVtxp = scopedCreateVertex();
            guardedLink(waitVtxp, matchVtxp, sampledRefOrClone(hoistVarp, exprp, flp), flp);
            guardedLink(matchVtxp, mergeVtxp, flp);
            guardedEdge(matchVtxp, waitVtxp, flp);
            if (m_isSeqEvent) eventEndpoints.push_back(matchVtxp);
            mergeVtxp->m_isUnbounded = true;
            m_inUnboundedScope = true;
            BuildResult result{mergeVtxp, nullptr, std::move(eventEndpoints)};
            result.termIsMidMerge = m_isSeqEvent;
            return result;
        }
        // [->M:N]: every match in [M..N] feeds a shared merge vertex so the
        // property can accept at any count in that range. Mirrors
        // buildConsRep's range fan-out.
        SvaStateVertex* const mergeVtxp = scopedCreateVertex();
        guardedLink(currentp, mergeVtxp, flp);  // accept at match_M
        if (m_isSeqEvent) eventEndpoints.push_back(currentp);
        for (unsigned i = minN; i < maxN; ++i) {
            SvaStateVertex* const waitVtxp = scopedCreateVertex();
            guardedEdge(currentp, waitVtxp, flp);
            AstNodeExpr* const waitCondp
                = new AstLogNot{flp, sampledRefOrClone(hoistVarp, exprp, flp)};
            guardedEdge(waitVtxp, waitVtxp, waitCondp, flp);
            SvaStateVertex* const matchVtxp = scopedCreateVertex();
            guardedLink(waitVtxp, matchVtxp, sampledRefOrClone(hoistVarp, exprp, flp), flp);
            guardedLink(matchVtxp, mergeVtxp, flp);  // accept at match_(i+1)
            if (m_isSeqEvent) eventEndpoints.push_back(matchVtxp);
            currentp = matchVtxp;
        }
        mergeVtxp->m_isUnbounded = true;  // [->M:N] still has unbounded waits between matches
        m_inUnboundedScope = true;
        BuildResult result{mergeVtxp, nullptr, std::move(eventEndpoints)};
        result.termIsMidMerge = m_isSeqEvent;
        return result;
    }

    BuildResult buildNonConsRep(AstSNonConsRep* repp, SvaStateVertex* entryVtxp) {
        // A nonconsecutive cover sequence has one endpoint at the accepted occurrence and at
        // every following !expr tick until the next occurrence. The static merge below retains
        // only set membership, so defer this all-endpoint consumer to the per-attempt process
        // lowering. Ordinary cover properties still use the first-success NFA path.
        if (enumerateAllEndpoints()) return BuildResult::fail();
        // Keep the existing process lowering for the exact-count form. Besides preserving its
        // action-count behavior, that path retains one coroutine per overlapping attempt; the
        // static NFA below is currently used only for range endpoint enumeration.
        if (!repp->maxCountp()) return BuildResult::fail();
        FileLine* const flp = repp->fileline();
        AstNodeExpr* const exprp = repp->exprp();
        const unsigned minN = getConstUInt(repp->countp());
        if (minN == 0) return BuildResult::fail();
        const bool unboundedMax = VN_IS(repp->maxCountp(), Unbounded);
        const unsigned maxN
            = repp->maxCountp() && !unboundedMax ? getConstUInt(repp->maxCountp()) : minN;
        if (exceedsAssertUnrollLimit(repp, maxN)) return BuildResult::failWithError();

        AstVar* const hoistVarp = tryHoistSampled(exprp, flp, 4U * maxN + 2U);
        const auto sampledExpr = [&]() { return sampledRefOrClone(hoistVarp, exprp, flp); };
        const auto sampledNotExpr
            = [&]() -> AstNodeExpr* { return new AstLogNot{flp, sampledExpr()}; };

        // Reach the lower-bound-th occurrence, exactly as goto repetition does.
        SvaStateVertex* currentp = entryVtxp;
        for (unsigned i = 0; i < minN; ++i) {
            SvaStateVertex* const waitVtxp = scopedCreateVertex();
            guardedEdge(currentp, waitVtxp, flp);
            guardedEdge(waitVtxp, waitVtxp, sampledNotExpr(), flp);
            SvaStateVertex* const matchVtxp = scopedCreateVertex();
            guardedLink(waitVtxp, matchVtxp, sampledExpr(), flp);
            currentp = matchVtxp;
        }

        // After each accepted occurrence count, every following !expr tick is also an endpoint.
        // A later expr closes that trailing window and, when permitted by the upper bound, opens
        // the window for the next occurrence count (IEEE 1800-2023 16.9.2).
        SvaStateVertex* const mergeVtxp = scopedCreateVertex();
        const unsigned lastFinite = unboundedMax ? minN : maxN;
        for (unsigned count = minN;; ++count) {
            guardedLink(currentp, mergeVtxp, flp);
            SvaStateVertex* const tailVtxp = scopedCreateVertex();
            guardedEdge(currentp, tailVtxp, flp);
            guardedEdge(tailVtxp, tailVtxp, sampledNotExpr(), flp);
            guardedLink(tailVtxp, mergeVtxp, sampledNotExpr(), flp);

            if (unboundedMax) {
                SvaStateVertex* const nextMatchp = scopedCreateVertex();
                guardedLink(tailVtxp, nextMatchp, sampledExpr(), flp);
                guardedLink(nextMatchp, mergeVtxp, flp);
                guardedEdge(nextMatchp, tailVtxp, flp);
                break;
            }
            if (count == lastFinite) break;
            SvaStateVertex* const nextMatchp = scopedCreateVertex();
            guardedLink(tailVtxp, nextMatchp, sampledExpr(), flp);
            currentp = nextMatchp;
        }
        mergeVtxp->m_isUnbounded = true;
        m_inUnboundedScope = true;
        return {mergeVtxp, nullptr, {}};
    }

    // Free a dropped sub-result condition that is not linked into the AST
    // (abort folds synthesize unparented finalCondp trees).
    static void freeUnlinkedCondp(AstNodeExpr* condp) {
        if (condp && !condp->backp()) VL_DO_DANGLING(condp->deleteTree(), condp);
    }

    // Build merge vertex for SOr / LogOr: both branches feed into one vertex.
    BuildResult buildOrMerge(AstNodeExpr* lhsp, AstNodeExpr* rhsp, SvaStateVertex* entryVtxp,
                             FileLine* flp) {
        const BuildResult lhs = buildExpr(lhsp, entryVtxp);
        const BuildResult rhs = buildExpr(rhsp, entryVtxp);
        if (!lhs.valid() || !rhs.valid()) {  // LCOV_EXCL_START -- sub-build fail bail
            freeUnlinkedCondp(lhs.finalCondp);
            freeUnlinkedCondp(rhs.finalCondp);
            return BuildResult::fail(lhs.errorEmitted || rhs.errorEmitted);
        }  // LCOV_EXCL_STOP
        SvaStateVertex* const mergeVtxp = scopedCreateVertex();
        if (lhs.finalCondp) {
            guardedLink(lhs.termVertexp, mergeVtxp, sampled(lhs.finalCondp->cloneTreePure(false)),
                        flp);
        } else {
            guardedLink(lhs.termVertexp, mergeVtxp, flp);
        }
        if (rhs.finalCondp) {
            guardedLink(rhs.termVertexp, mergeVtxp, sampled(rhs.finalCondp->cloneTreePure(false)),
                        flp);
        } else {
            guardedLink(rhs.termVertexp, mergeVtxp, flp);
        }
        if (!enumerateAllEndpoints()) {
            freeUnlinkedCondp(lhs.finalCondp);
            freeUnlinkedCondp(rhs.finalCondp);
            return {mergeVtxp, nullptr, {}};
        }

        // A cover sequence executes once for every end-of-match, including two branches of
        // `or` that end on the same tick. Keep conditioned branch endpoints separate instead
        // of exposing only the set-valued merge bit. Nested range/repetition builders already
        // enumerate their end positions in midSources; termIsMidMerge says the terminal is only
        // their OR-reduction and must not be counted again.
        std::vector<SvaStateVertex*> endpoints;
        const auto appendEndpoints = [&](const BuildResult& result) {
            const auto appendOne = [&](SvaStateVertex* sourcep) {
                SvaStateVertex* const endpointp = scopedCreateVertex();
                if (result.finalCondp) {
                    guardedLink(sourcep, endpointp,
                                sampled(result.finalCondp->cloneTreePure(false)), flp);
                } else {
                    guardedLink(sourcep, endpointp, flp);
                }
                endpoints.push_back(endpointp);
            };
            for (SvaStateVertex* const sourcep : result.midSources) appendOne(sourcep);
            if (!result.termIsMidMerge) appendOne(result.termVertexp);
        };
        appendEndpoints(lhs);
        appendEndpoints(rhs);
        freeUnlinkedCondp(lhs.finalCondp);
        freeUnlinkedCondp(rhs.finalCondp);
        BuildResult result{mergeVtxp, nullptr, std::move(endpoints)};
        result.termIsMidMerge = true;
        return result;
    }

    // Build done-latch combiner for SAnd/SIntersect (IEEE 1800-2023 16.9.5).
    BuildResult buildAndCombiner(AstNodeExpr* lhsExprp, AstNodeExpr* rhsExprp,
                                 SvaStateVertex* entryVtxp, FileLine* flp) {
        // Snapshot-restore scope so LHS liveness does not leak into RHS.
        const bool savedScope = m_inUnboundedScope;
        const BuildResult lhs = buildExpr(lhsExprp, entryVtxp);
        const bool lhsScope = m_inUnboundedScope;
        m_inUnboundedScope = savedScope;
        const BuildResult rhs = buildExpr(rhsExprp, entryVtxp);
        const bool rhsScope = m_inUnboundedScope;
        m_inUnboundedScope = savedScope || lhsScope || rhsScope;
        if (!lhs.valid() || !rhs.valid()) {  // LCOV_EXCL_START -- sub-build fail bail
            freeUnlinkedCondp(lhs.finalCondp);
            freeUnlinkedCondp(rhs.finalCondp);
            return BuildResult::fail(lhs.errorEmitted || rhs.errorEmitted);
        }  // LCOV_EXCL_STOP

        // Single-cycle operands: use boolean AND (done-latch would fire across cycles).
        // If both operands stayed at entry, they must be boolean leaves which
        // buildExpr returns with finalCondp=nodep (non-null).
        if (lhs.termVertexp == entryVtxp && rhs.termVertexp == entryVtxp) {
            UASSERT_OBJ(lhs.finalCondp && rhs.finalCondp, lhsExprp,
                        "Single-cycle SAnd operands must have finalCondp");
            AstNodeExpr* const condp = new AstLogAnd{flp, lhs.finalCondp->cloneTreePure(false),
                                                     rhs.finalCondp->cloneTreePure(false)};
            freeUnlinkedCondp(lhs.finalCondp);
            freeUnlinkedCondp(rhs.finalCondp);
            return {entryVtxp, condp, {}};
        }
        SvaStateVertex* const combVtxp = scopedCreateVertex();
        combVtxp->m_isAndCombiner = true;
        combVtxp->m_andLhsTermp = lhs.termVertexp;
        combVtxp->m_andRhsTermp = rhs.termVertexp;
        combVtxp->m_andLhsMidSources = lhs.midSources;
        combVtxp->m_andRhsMidSources = rhs.midSources;
        if (lhs.finalCondp) combVtxp->m_andLhsCondp = lhs.finalCondp->cloneTreePure(false);
        if (rhs.finalCondp) combVtxp->m_andRhsCondp = rhs.finalCondp->cloneTreePure(false);
        if (lhs.termVertexp->m_isUnbounded || rhs.termVertexp->m_isUnbounded) {
            combVtxp->m_isUnbounded = true;
        }
        // Wire terminal-boolean rejects to a dedicated sink so each side can fail
        // the AND independently. Skip for liveness or single-cycle operands
        // (single-cycle termVertexp == entryVtxp would fire every cycle).
        if (!combVtxp->m_isUnbounded) {
            bool needSink = false;
            const bool lhsMultiCycle = (lhs.termVertexp != entryVtxp);
            const bool rhsMultiCycle = (rhs.termVertexp != entryVtxp);
            if (lhs.finalCondp && lhsMultiCycle && !lhs.termVertexp->m_isUnbounded) {
                needSink = true;
            }
            if (rhs.finalCondp && rhsMultiCycle && !rhs.termVertexp->m_isUnbounded) {
                needSink = true;
            }
            if (needSink) {
                SvaStateVertex* const sinkVtxp = m_graph.createStateVertex();
                sinkVtxp->m_isRejectSink = true;
                if (lhs.finalCondp && lhsMultiCycle && !lhs.termVertexp->m_isUnbounded) {
                    SvaTransEdge* const ep = m_graph.addLink(
                        lhs.termVertexp, sinkVtxp, sampled(lhs.finalCondp->cloneTreePure(false)));
                    ep->m_rejectOnFail = true;
                }
                if (rhs.finalCondp && rhsMultiCycle && !rhs.termVertexp->m_isUnbounded) {
                    SvaTransEdge* const ep = m_graph.addLink(
                        rhs.termVertexp, sinkVtxp, sampled(rhs.finalCondp->cloneTreePure(false)));
                    ep->m_rejectOnFail = true;
                }
            }
        }
        freeUnlinkedCondp(lhs.finalCondp);
        freeUnlinkedCondp(rhs.finalCondp);
        return {combVtxp, nullptr, {}};
    }

    // Lower `seq1 within seq2` (IEEE 1800-2023 16.9.10) as:
    //   (OR_{i in 0..slack} 1 ##i seq1 ##(slack-i) 1) intersect seq2
    // Both operands must have fixed length (no ranged cycle delays).
    // The OR lives inside a single SIntersect so one AndCombiner done-latch
    // serves all offsets; lifting it out would double-count matches where
    // multiple offsets accept on the same seq2 end cycle.
    BuildResult buildSWithin(AstSWithin* nodep, SvaStateVertex* entryVtxp,
                             bool isTopLevelStep = false) {
        const int innerLen = fixedLength(nodep->lhsp());
        const int outerLen = fixedLength(nodep->rhsp());
        if (innerLen < 0 || outerLen < 0) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: within with ranged cycle-delay operand");
            return BuildResult::failWithError();
        }
        if (innerLen > outerLen) {
            return buildNeverMatchIntersect(
                nodep, entryVtxp, isTopLevelStep,
                "the inner sequence is longer than the outer sequence");
        }
        FileLine* const flp = nodep->fileline();
        const int slack = outerLen - innerLen;
        AstNodeExpr* innerOrp = nullptr;
        for (int i = 0; i <= slack; ++i) {
            const int postPad = slack - i;
            AstNodeExpr* branchp = nodep->lhsp()->cloneTreePure(false);
            if (i > 0) {
                AstConst* const prePadp = new AstConst{flp, AstConst::BitTrue{}};
                AstDelay* const delayp
                    = new AstDelay{flp, new AstConst{flp, static_cast<uint32_t>(i)}, true};
                AstSExpr* const wrapped = new AstSExpr{flp, prePadp, delayp, branchp};
                wrapped->dtypeSetBit();
                branchp = wrapped;
            }
            if (postPad > 0) {
                AstConst* const postTruep = new AstConst{flp, AstConst::BitTrue{}};
                AstDelay* const delayp
                    = new AstDelay{flp, new AstConst{flp, static_cast<uint32_t>(postPad)}, true};
                AstSExpr* const wrapped = new AstSExpr{flp, branchp, delayp, postTruep};
                wrapped->dtypeSetBit();
                branchp = wrapped;
            }
            innerOrp = innerOrp ? static_cast<AstNodeExpr*>(new AstSOr{flp, innerOrp, branchp})
                                : branchp;
        }
        AstNodeExpr* const outerClonep = nodep->rhsp()->cloneTreePure(false);
        AstNodeExpr* const combinedp = new AstSIntersect{flp, innerOrp, outerClonep};
        BuildResult result = buildExpr(combinedp, entryVtxp, isTopLevelStep);
        VL_DO_DANGLING(combinedp->deleteTree(), combinedp);
        // When both operands are plain booleans, buildAndCombiner returns a
        // freshly-allocated AstAnd as finalCondp with no parent. Callers up
        // the chain clone-and-discard finalCondp, so leave it parent-less and
        // it leaks; anchor it in the graph now via an edge.
        if (result.valid() && result.finalCondp && !result.finalCondp->backp()) {
            SvaStateVertex* const wrapVtxp = scopedCreateVertex();
            guardedLink(result.termVertexp, wrapVtxp, sampled(result.finalCondp), flp);
            result = {wrapVtxp, nullptr, result.midSources};
        }
        return result;
    }

    // Collect the boolean leaf checks of a fixed-length sequence keyed by their
    // clock offset from the start. Returns false for anything other than nested
    // AstSExpr with fixed cycle delays over boolean leaves (e.g. throughout).
    static bool flattenFixedSeq(AstNodeExpr* nodep, int baseOffset,
                                std::map<int, std::vector<AstNodeExpr*>>& out) {
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()) return false;
            const unsigned delayCycles = getConstUInt(delayp->lhsp());
            if (delayp->isRangeDelay() && getConstUInt(delayp->rhsp()) != delayCycles)
                return false;
            int preLen = 0;
            if (AstNodeExpr* const prep = sexprp->preExprp()) {
                if (!flattenFixedSeq(prep, baseOffset, out)) return false;
                preLen = fixedLength(prep);
                if (preLen < 0) return false;
            }
            return flattenFixedSeq(sexprp->exprp(), baseOffset + preLen + delayCycles, out);
        }
        if (nodep->isMultiCycleSva()) return false;
        out[baseOffset].push_back(nodep);
        return true;
    }

    // Conjoin two equal-length fixed sequences into one: at each clock offset
    // AND the boolean checks of both operands (IEEE 1800-2023 16.9.6 -- both
    // operands match the same window). Returns null if either operand is not a
    // plain fixed sequence of boolean leaves.
    static AstNodeExpr* conjoinFixedSeqs(AstNodeExpr* lhsp, AstNodeExpr* rhsp, FileLine* flp) {
        std::map<int, std::vector<AstNodeExpr*>> checks;
        if (!flattenFixedSeq(lhsp, 0, checks) || !flattenFixedSeq(rhsp, 0, checks)) return nullptr;
        if (checks.empty()) return nullptr;
        AstNodeExpr* resultp = nullptr;
        int prevOffset = 0;
        for (const auto& offsetChecks : checks) {
            const int offset = offsetChecks.first;
            AstNodeExpr* condp = nullptr;
            for (AstNodeExpr* const leafp : offsetChecks.second) {
                AstNodeExpr* const clonep = leafp->cloneTreePure(false);
                if (!condp) {
                    condp = clonep;
                } else {
                    condp = new AstLogAnd{flp, condp, clonep};
                    condp->dtypeSetBit();
                }
            }
            if (!resultp) {
                if (offset > 0) {
                    AstDelay* const delayp = new AstDelay{
                        flp, new AstConst{flp, static_cast<uint32_t>(offset)}, /*isCycle=*/true};
                    resultp
                        = new AstSExpr{flp, new AstConst{flp, AstConst::BitTrue{}}, delayp, condp};
                    resultp->dtypeSetBit();
                } else {
                    resultp = condp;
                }
            } else {
                AstDelay* const delayp = new AstDelay{
                    flp, new AstConst{flp, static_cast<uint32_t>(offset - prevOffset)},
                    /*isCycle=*/true};
                resultp = new AstSExpr{flp, resultp, delayp, condp};
                resultp->dtypeSetBit();
            }
            prevOffset = offset;
        }
        return resultp;
    }

    // `seq` is a simple ranged sequence `start ##[m:n] end` (start/end boolean,
    // start may be absent). Used to collapse a both-variable intersect to one
    // ranged delay.
    struct SimpleRanged final {
        bool ok = false;
        AstNodeExpr* startp = nullptr;  // may be null (absent start)
        AstNodeExpr* endp = nullptr;
    };
    static SimpleRanged asSimpleRanged(AstNodeExpr* nodep) {
        AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        if (!sexprp) return {};
        AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay() || delayp->isUnbounded())
            return {};
        if (getConstUInt(delayp->lhsp()) == getConstUInt(delayp->rhsp())) return {};
        AstNodeExpr* const prep = sexprp->preExprp();
        if (prep && fixedLength(prep) != 0) return {};
        if (fixedLength(sexprp->exprp()) != 0) return {};
        return {true, prep, sexprp->exprp()};
    }

    // Build the NFA for a synthesized intersect lowering tree, then free it.
    // buildExpr returns the terminal condition (finalCondp) by reference into the
    // tree; detach a clone so the tree can be freed here. The graph already holds
    // clones/hoists of every edge condition, so nothing else dangles.
    BuildResult buildFromLoweringTree(AstNodeExpr* treep, SvaStateVertex* entryVtxp,
                                      bool isTopLevelStep) {
        BuildResult result = buildExpr(treep, entryVtxp, isTopLevelStep);
        if (result.valid() && result.finalCondp) {
            result.finalCondp = result.finalCondp->cloneTreePure(false);
        }
        VL_DO_DANGLING(treep->deleteTree(), treep);
        return result;
    }

    // Empty common-length intersection -- unequal fixed lengths, or disjoint
    // ranged lengths. IEEE 1800-2023 16.9.6 requires both operands to match
    // over a window of the same length, so with no common length the intersect
    // simply never matches. This is legal (matching nothing), not an error, so
    // lower to a constant false rather than rejecting legal code.
    BuildResult buildNeverMatchIntersect(AstNodeExpr* nodep, SvaStateVertex* entryVtxp,
                                         bool isTopLevelStep, const char* reason) {
        nodep->v3warn(NEVERMATCH, "Sequence can never match because " << reason << ".");
        AstNodeExpr* const falsep = new AstConst{nodep->fileline(), AstConst::BitFalse{}};
        return buildFromLoweringTree(falsep, entryVtxp, isTopLevelStep);
    }

    // Lower `seq1 intersect seq2` when an operand's match length varies
    // (IEEE 1800-2023 16.9.6: both match over one window, equal start and end).
    // The common length range is [lo,hi] = intersection of the two operands'
    // achievable lengths. The equal-length combiner is avoided -- it mis-handles
    // operands with an internal boolean check -- by lowering to plain sequences:
    //  - lo == hi (one shared length, e.g. one fixed + one ranged operand):
    //    pin each operand to that length and conjoin them cycle-by-cycle into a
    //    single fixed sequence.
    //  - lo < hi with simple `bool ##[m:n] bool` operands: collapse to one
    //    ranged delay `(start1 & start2) ##[lo:hi] (end1 & end2)`. (An OR of
    //    per-length branches cannot reject correctly -- a single missed length
    //    would fail the whole intersect, cf. Lesson 48.)
    //  - otherwise unsupported (clean error, not the legacy fall-through crash).
    BuildResult buildVarLenIntersect(AstSIntersect* nodep, SvaStateVertex* entryVtxp,
                                     bool isTopLevelStep) {
        const std::pair<int, int> lhsRange = lengthRange(nodep->lhsp());
        const std::pair<int, int> rhsRange = lengthRange(nodep->rhsp());
        if (lhsRange.first < 0 || rhsRange.first < 0) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: intersect with this variable-length operand");
            return BuildResult::failWithError();
        }
        const int lo = std::max(lhsRange.first, rhsRange.first);
        const int hi = std::min(lhsRange.second, rhsRange.second);
        if (lo > hi) {
            // Disjoint length ranges share no common length -> never matches.
            return buildNeverMatchIntersect(nodep, entryVtxp, isTopLevelStep,
                                            "intersect operands have no common length");
        }
        FileLine* const flp = nodep->fileline();
        if (lo == hi) {
            AstNodeExpr* const lp = realizeAtLength(nodep->lhsp(), lo, lhsRange.first);
            AstNodeExpr* const rp = realizeAtLength(nodep->rhsp(), lo, rhsRange.first);
            AstNodeExpr* const conjp = conjoinFixedSeqs(lp, rp, flp);
            VL_DO_DANGLING(lp->deleteTree(), lp);
            VL_DO_DANGLING(rp->deleteTree(), rp);
            if (!conjp) {
                nodep->v3warn(E_UNSUPPORTED,
                              "Unsupported: intersect operand is not a plain boolean sequence");
                return BuildResult::failWithError();
            }
            return buildFromLoweringTree(conjp, entryVtxp, isTopLevelStep);
        }
        const SimpleRanged sl = asSimpleRanged(nodep->lhsp());
        const SimpleRanged sr = asSimpleRanged(nodep->rhsp());
        if (!sl.ok || !sr.ok) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: intersect of two sequences that each vary in length over a"
                          " range with internal structure");
            return BuildResult::failWithError();
        }
        const auto andBool = [&](AstNodeExpr* ap, AstNodeExpr* bp) -> AstNodeExpr* {
            AstNodeExpr* const aClonep
                = ap ? ap->cloneTreePure(false) : new AstConst{flp, AstConst::BitTrue{}};
            AstNodeExpr* const bClonep
                = bp ? bp->cloneTreePure(false) : new AstConst{flp, AstConst::BitTrue{}};
            AstLogAnd* const andp = new AstLogAnd{flp, aClonep, bClonep};
            andp->dtypeSetBit();
            return andp;
        };
        AstDelay* const delayp = new AstDelay{flp, new AstConst{flp, static_cast<uint32_t>(lo)},
                                              /*isCycle=*/true};
        delayp->rhsp(new AstConst{flp, static_cast<uint32_t>(hi)});
        AstSExpr* const reducedp
            = new AstSExpr{flp, andBool(sl.startp, sr.startp), delayp, andBool(sl.endp, sr.endp)};
        reducedp->dtypeSetBit();
        return buildFromLoweringTree(reducedp, entryVtxp, isTopLevelStep);
    }

    BuildResult buildThroughout(AstSThroughout* nodep, SvaStateVertex* entryVtxp,
                                bool isTopLevelStep = false) {
        // Mark entryVtxp so "cond false at tick 0" is detected as throughout-drop.
        entryVtxp->m_throughoutConds.push_back(nodep->lhsp()->cloneTreePure(false));
        m_temporalGuardStack.push_back(nodep->lhsp());
        const BuildResult result = buildExpr(nodep->rhsp(), entryVtxp, isTopLevelStep);
        m_temporalGuardStack.pop_back();
        return result;
    }

    // until / until_with per IEEE 1800-2023 16.12.12.
    // Topology: combinational wait vertex with self-feeding state register.
    //   entry  --link[T]--> waitC
    //   waitR  --link[T]--> waitC                          (back-loop)
    //   waitC  --edge[##1, sampled(p) && !sampled(q)]--> waitR  (continue)
    //   waitC  --link[REQUIRE, rejectOnFail]--> sink            (per-cycle fail)
    //   waitC  --link[T]--> match  (added by wireMatchAndMidSources;
    //                               accept condition rides via finalCondp)
    // waitC is m_isUnbounded so the terminal-match link contributes only to
    // terminalActive, not to rejectBase (which would otherwise spuriously fire
    // every cycle q is false). Per-cycle reject comes from the explicit
    // rejectOnFail link to the sink vertex.
    //
    // Weak non-overlapping (p until q):
    //   REQUIRE = sampled(p) || sampled(q)   accept = sampled(q)
    // Weak overlapping (p until_with q):
    //   REQUIRE = sampled(p)                 accept = sampled(p) && sampled(q)
    BuildResult buildUntil(AstUntil* nodep, SvaStateVertex* entryVtxp, bool isTopLevelStep) {
        FileLine* const flp = nodep->fileline();
        if (!isTopLevelStep) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: '" << nodep->verilogKwd()
                                                          << "' in complex property expression");
            return BuildResult::failWithError();
        }
        AstNodeExpr* const lhsp = nodep->lhsp();
        AstNodeExpr* const rhsp = nodep->rhsp();
        const auto hasSeq = [](const AstNodeExpr* ep) {
            return ep->exists([](const AstNodeExpr* np) { return np->isMultiCycleSva(); });
        };
        if (hasSeq(lhsp) || hasSeq(rhsp)) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: '" << nodep->verilogKwd()
                                                          << "' in complex property expression");
            return BuildResult::failWithError();
        }

        const bool ov = nodep->isOverlapping();
        AstNodeExpr* const lhsBitp = nodep->lhsp();
        AstNodeExpr* const rhsBitp = nodep->rhsp();
        // p hoist count: continue, require (ov: 1 use; nov: 1 use). At least 2 uses.
        AstVar* const pHoistp = tryHoistSampled(lhsBitp, flp, 2);
        // q hoist count: continue (1) + require nov (1) = 2; ov: continue only (1).
        AstVar* const qHoistp = ov ? nullptr : tryHoistSampled(rhsBitp, flp, 2);

        SvaStateVertex* const waitCp = scopedCreateVertex();
        SvaStateVertex* const waitRp = scopedCreateVertex();
        waitCp->m_isUnbounded = true;
        // Strong forms additionally require q to occur eventually: if an
        // attempt is still waiting at end of simulation, fire a liveness
        // failure (same machinery as strong s_always, IEEE 1800-2023
        // 16.12.12).  The per-cycle reject condition is unchanged.
        if (nodep->isStrong()) waitRp->m_strongPending = true;

        // Entry and back-loop Links carry no condition; throughout-folding still applies.
        guardedLink(entryVtxp, waitCp, flp);
        guardedLink(waitRp, waitCp, flp);

        // Continue clocked edge: p && !q advances to next-cycle wait.
        AstNodeExpr* const contCondp
            = new AstLogAnd{flp, sampledRefOrClone(pHoistp, lhsBitp, flp),
                            new AstLogNot{flp, sampledRefOrClone(qHoistp, rhsBitp, flp)}};
        guardedEdge(waitCp, waitRp, contCondp, flp);

        // Reject sink: fires when require-condition is false.
        SvaStateVertex* const sinkVtxp = m_graph.createStateVertex();
        sinkVtxp->m_isRejectSink = true;
        AstNodeExpr* requireCondp;
        if (ov) {
            requireCondp = sampledRefOrClone(pHoistp, lhsBitp, flp);
        } else {
            requireCondp = new AstLogOr{flp, sampledRefOrClone(pHoistp, lhsBitp, flp),
                                        sampledRefOrClone(qHoistp, rhsBitp, flp)};
        }
        SvaTransEdge* const rejEdgep = m_graph.addLink(waitCp, sinkVtxp, requireCondp);
        rejEdgep->m_rejectOnFail = true;

        // Accept condition rides via finalCondp; assembleResult $sampled-wraps it.
        AstNodeExpr* acceptCondp;
        if (ov) {
            acceptCondp
                = new AstLogAnd{flp, lhsBitp->cloneTreePure(false), rhsBitp->cloneTreePure(false)};
        } else {
            acceptCondp = rhsBitp->cloneTreePure(false);
        }
        return {waitCp, acceptCondp, {}};
    }

    // IEEE 1800-2023 16.12.14 property abort operators. Sync and async share
    // the same NFA encoding: AstSampled already gives matured values at every
    // maturing clocking event, and async firing "between clocks" is not
    // observable in a cycle-based model. VAbortKind selects accept vs reject
    // verdict (sync vs async only changes the user-visible spelling).

    // Build `condp && !outer_1 && !outer_2 ...` (unsampled).
    AstNodeExpr* abortFireExpr(AstNodeExpr* condp, FileLine* flp) {
        AstNodeExpr* resultp = condp->cloneTreePure(false);
        for (AstNodeExpr* const op : m_outerAbortStack)
            resultp = new AstLogAnd{flp, resultp, new AstLogNot{flp, op->cloneTreePure(false)}};
        return resultp;
    }

    // True when a same-tick Link chain already accounts the attempt: a
    // required-step Link covers both outcomes; followed-by pairs both edges.
    static bool chainAccountsSource(const SvaStateVertex* srcp,
                                    const std::unordered_set<const V3GraphEdge*>& preEdges) {
        bool plainNonSink = false;
        bool markedSink = false;
        for (const V3GraphEdge& edger : srcp->outEdges()) {
            if (preEdges.count(&edger)) continue;
            const SvaTransEdge& tedger = static_cast<const SvaTransEdge&>(edger);
            if (tedger.m_consumesCycle) continue;
            const bool sink = static_cast<const SvaStateVertex*>(tedger.toVtxp())->m_isRejectSink;
            if (tedger.m_rejectOnFail) {
                if (!sink) return true;
                markedSink = true;
            } else if (!sink) {
                plainNonSink = true;
            }
        }
        return plainNonSink && markedSink;
    }

    // Reject edge: fires when the source is live and the abort samples true.
    void addAbortRejectEdge(SvaStateVertex* srcp, SvaStateVertex* sinkp, AstNodeExpr* condp,
                            FileLine* flp) {
        AstNodeExpr* const notFirep = new AstLogNot{flp, sampled(abortFireExpr(condp, flp))};
        m_graph.addLink(srcp, sinkp, notFirep)->m_rejectOnFail = true;
        return;
    }

    // On the fire tick: kill body threads; accept kinds also forgive step misses.
    void gateBodyEdgesOnAbort(const std::unordered_set<const V3GraphEdge*>& preEdges,
                              AstNodeExpr* condp, VAbortKind kind, FileLine* flp) {
        for (V3GraphVertex& vtxr : m_graph.m_graph.vertices()) {
            for (V3GraphEdge& edger : vtxr.outEdges()) {
                if (preEdges.count(&edger)) continue;
                SvaTransEdge* const tedgep = static_cast<SvaTransEdge*>(&edger);
                if (tedgep->m_rejectOnFail) {
                    if (!kind.isAccept()) continue;
                    AstNodeExpr* const firep = sampled(abortFireExpr(condp, flp));
                    tedgep->m_condp
                        = tedgep->m_condp ? new AstLogOr{flp, tedgep->m_condp, firep} : firep;
                } else if (tedgep->m_consumesCycle) {
                    AstNodeExpr* const notFirep
                        = new AstLogNot{flp, sampled(abortFireExpr(condp, flp))};
                    tedgep->m_condp = tedgep->m_condp
                                          ? new AstLogAnd{flp, tedgep->m_condp, notFirep}
                                          : notFirep;
                }
            }
        }
    }

    BuildResult buildAbortOn(AstNodeExpr* condp, AstNodeExpr* bodyp, SvaStateVertex* entryVtxp,
                             VAbortKind kind, FileLine* flp, bool isTopLevelStep) {
        // Snapshot pre-body vertices/edges so post-build diff yields the body's sub-NFA.
        std::unordered_set<const V3GraphVertex*> preExisting;
        std::unordered_set<const V3GraphEdge*> preEdges;
        for (V3GraphVertex& vtxr : m_graph.m_graph.vertices()) {
            preExisting.insert(&vtxr);
            for (V3GraphEdge& edger : vtxr.outEdges()) preEdges.insert(&edger);
        }

        m_outerAbortStack.push_back(condp);
        const BuildResult bodyResult = buildExpr(bodyp, entryVtxp, isTopLevelStep);
        m_outerAbortStack.pop_back();
        if (!bodyResult.valid()) return bodyResult;

        gateBodyEdgesOnAbort(preEdges, condp, kind, flp);

        // Live-thread sources for the abort edge: entry + new body vertices,
        // minus reject sinks (they carry reject fuel, not live-thread fuel).
        std::vector<SvaStateVertex*> abortSources;
        abortSources.push_back(entryVtxp);
        for (V3GraphVertex& vtxr : m_graph.m_graph.vertices()) {
            if (preExisting.count(&vtxr)) continue;
            auto* const sp = static_cast<SvaStateVertex*>(&vtxr);
            AstNodeExpr* const firep = abortFireExpr(condp, flp);
            sp->m_abortClearp
                = sp->m_abortClearp ? new AstLogOr{flp, sp->m_abortClearp, firep} : firep;
            if (sp->m_isRejectSink) continue;
            abortSources.push_back(sp);
        }

        auto sampledAbortFire = [&]() -> AstNodeExpr* {
            AstNodeExpr* const expr = abortFireExpr(condp, flp);
            return sampled(expr);
        };

        if (kind.isAccept()) {
            // Match-only sink fed by $sampled(abort-fire) from every live source;
            // registered as midSource so it never contributes a reject.
            SvaStateVertex* const acceptSinkp = scopedCreateVertex();
            for (SvaStateVertex* const srcp : abortSources)
                guardedLink(srcp, acceptSinkp, sampledAbortFire(), flp);
            std::vector<SvaStateVertex*> midSources = bodyResult.midSources;
            midSources.push_back(acceptSinkp);
            AstNodeExpr* finalCondp = bodyResult.finalCondp;
            if (finalCondp) {
                if (finalCondp->backp()) finalCondp = finalCondp->cloneTreePure(false);
                finalCondp = new AstLogOr{flp, finalCondp, abortFireExpr(condp, flp)};
            }
            return {bodyResult.termVertexp, finalCondp, std::move(midSources)};
        }

        // rejectOnFail treats m_condp as the success condition and fires on
        // !condp, so the edge carries !sampledAbortFire().
        SvaStateVertex* const rejectSinkp = m_graph.createStateVertex();
        rejectSinkp->m_isRejectSink = true;
        for (SvaStateVertex* const srcp : abortSources)
            if (!chainAccountsSource(srcp, preEdges))
                addAbortRejectEdge(srcp, rejectSinkp, condp, flp);
        AstNodeExpr* finalCondp = bodyResult.finalCondp;
        if (finalCondp) {
            if (finalCondp->backp()) finalCondp = finalCondp->cloneTreePure(false);
            finalCondp
                = new AstLogAnd{flp, finalCondp, new AstLogNot{flp, abortFireExpr(condp, flp)}};
        }
        return {bodyResult.termVertexp, finalCondp, bodyResult.midSources};
    }

public:
    SvaNfaBuilder(SvaGraph& graph, AstNodeModule* modp, V3UniqueNames& propTempNames,
                  bool isCoverSeq = false, bool isSeqEvent = false, bool strongProperty = false)
        : m_graph{graph}
        , m_modp{modp}
        , m_propTempNames{propTempNames}
        , m_markStrongPending{strongProperty}
        , m_isCoverSeq{isCoverSeq}
        , m_isSeqEvent{isSeqEvent} {}

    // Reset scope between antecedent and consequent: liveness must not leak.
    // m_outerAbortStack survives: an abort wrapping the implication covers the
    // consequent too (IEEE 1800-2023 16.12.14).
    void resetScope() {
        m_inUnboundedScope = false;
        m_temporalGuardStack.clear();
    }

    BuildResult buildExpr(AstNodeExpr* nodep, SvaStateVertex* entryVtxp,
                          bool isTopLevelStep = false) {
        if (AstSFirstMatch* const firstp = VN_CAST(nodep, SFirstMatch)) {
            const bool wasInFirstMatch = m_inFirstMatch;
            m_inFirstMatch = true;
            const BuildResult result = buildExpr(firstp->lhsp(), entryVtxp, isTopLevelStep);
            m_inFirstMatch = wasInFirstMatch;
            return result;
        }
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            return buildSExpr(sexprp, entryVtxp, isTopLevelStep);
        }
        if (AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            return buildConsRep(repp, entryVtxp, isTopLevelStep);
        }
        if (AstPropAlways* const alwaysp = VN_CAST(nodep, PropAlways)) {
            return buildPropAlways(alwaysp, entryVtxp, isTopLevelStep);
        }
        if (AstPropNexttime* const nextp = VN_CAST(nodep, PropNexttime)) {
            return buildPropNexttime(nextp, entryVtxp, isTopLevelStep);
        }
        if (AstSEventually* const eventuallyp = VN_CAST(nodep, SEventually)) {
            return buildEventually(eventuallyp, entryVtxp, isTopLevelStep);
        }
        if (AstSGotoRep* const repp = VN_CAST(nodep, SGotoRep)) {
            return buildGotoRep(repp, entryVtxp);
        }
        if (AstSNonConsRep* const repp = VN_CAST(nodep, SNonConsRep)) {
            return buildNonConsRep(repp, entryVtxp);
        }
        if (AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            return buildThroughout(throughoutp, entryVtxp, isTopLevelStep);
        }
        if (AstSOr* const orp = VN_CAST(nodep, SOr)) {
            return buildOrMerge(orp->lhsp(), orp->rhsp(), entryVtxp, orp->fileline());
        }
        if (AstLogOr* const orp = VN_CAST(nodep, LogOr)) {
            return buildOrMerge(orp->lhsp(), orp->rhsp(), entryVtxp, orp->fileline());
        }
        if (AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            return buildAndCombiner(andp->lhsp(), andp->rhsp(), entryVtxp, andp->fileline());
        }
        if (AstSIntersect* const intp = VN_CAST(nodep, SIntersect)) {
            // IEEE 1800-2023 16.9.6: both operands match over one window with
            // equal start and end (equal length). Lower to a single sequence
            // that conjoins both operands' per-cycle checks -- correct under
            // concurrent attempts, where the done-latch combiner conflates the
            // two operands' start times and over-accepts. The combiner remains
            // only as a fallback for operands that do not flatten.
            const int lhsLen = fixedLength(intp->lhsp());
            const int rhsLen = fixedLength(intp->rhsp());
            if (lhsLen >= 0 && rhsLen >= 0) {
                if (lhsLen != rhsLen) {
                    // Unequal fixed lengths share no common length -> never matches.
                    return buildNeverMatchIntersect(intp, entryVtxp, isTopLevelStep,
                                                    "intersect operands have no common length");
                }
                if (AstNodeExpr* const conjp
                    = conjoinFixedSeqs(intp->lhsp(), intp->rhsp(), intp->fileline())) {
                    return buildFromLoweringTree(conjp, entryVtxp, isTopLevelStep);
                }
                return buildAndCombiner(intp->lhsp(), intp->rhsp(), entryVtxp, intp->fileline());
            }
            return buildVarLenIntersect(intp, entryVtxp, isTopLevelStep);
        }
        if (AstSWithin* const withinp = VN_CAST(nodep, SWithin)) {
            return buildSWithin(withinp, entryVtxp, isTopLevelStep);
        }
        if (AstAbortOn* const ap = VN_CAST(nodep, AbortOn)) {
            return buildAbortOn(ap->condp(), ap->propp(), entryVtxp, ap->kind(), ap->fileline(),
                                isTopLevelStep);
        }
        if (AstImplication* const implp = VN_CAST(nodep, Implication)) {
            return buildImplicationEdges(implp->lhsp(), implp->rhsp(), entryVtxp,
                                         implp->isOverlapped(), implp->isFollowedBy(),
                                         implp->lhsp(), implp->fileline());
        }
        if (AstUntil* const untilp = VN_CAST(nodep, Until)) {
            return buildUntil(untilp, entryVtxp, isTopLevelStep);
        }
        // Boolean leaf (including LogAnd): return as finalCond
        return {entryVtxp, nodep, {}};
    }

    // Wire an implication / followed-by from `entryVtxp`: builds the antecedent,
    // emits the match-link (and for followed-by the reject-sink edge), inserts a
    // delay vertex for non-overlapped forms, and builds the body. Used both for
    // nested AstImplication in pexpr position and for the top-level assertion
    // antecedent -- `errorNodep` anchors the "unsupported sequence antecedent"
    // error, which differs between the two call sites.
    BuildResult buildImplicationEdges(AstNodeExpr* antExprp, AstNodeExpr* bodyExprp,
                                      SvaStateVertex* entryVtxp, bool isOverlapped,
                                      bool isFollowedBy, AstNode* errorNodep, FileLine* flp) {
        // A fixed-length sequence antecedent has one definitive endpoint.  Mark its required
        // steps as rejecting so followed-by retains its non-vacuous failure semantics when any
        // antecedent element misses.  Variable-length antecedents need one independent
        // consequent/failure outcome per endpoint, which the set-valued NFA cannot preserve.
        if (isFollowedBy && !isSingleEndpointFixedSequence(antExprp)) {
            errorNodep->v3warn(
                E_UNSUPPORTED,
                "Unsupported: variable-length or multi-endpoint sequence expression as "
                "antecedent of followed-by"
                " (#-# / #=#) (IEEE 1800-2023 16.12.9)");
            return BuildResult::failWithError();
        }
        const BuildResult antResult = buildExpr(antExprp, entryVtxp, isFollowedBy);
        if (!antResult.valid()) return antResult;

        // Use raw createStateVertex() so trigVtxp starts without liveness --
        // reaching the antecedent terminal is a definitive event.
        SvaStateVertex* const trigVtxp = m_graph.createStateVertex();
        if (antResult.finalCondp) {
            m_graph.addLink(antResult.termVertexp, trigVtxp,
                            sampled(antResult.finalCondp->cloneTreePure(false)));
            // Followed-by non-vacuous fail: rejectOnFail fires when the attempt
            // is live (termVtx reachable) and sampled(antecedent) is false.
            if (isFollowedBy) {
                SvaStateVertex* const sinkVtxp = m_graph.createStateVertex();
                sinkVtxp->m_isRejectSink = true;
                SvaTransEdge* const ep
                    = m_graph.addLink(antResult.termVertexp, sinkVtxp,
                                      sampled(antResult.finalCondp->cloneTreePure(false)));
                ep->m_rejectOnFail = true;
            }
            // finalCondp is cloned into the Sampled nodes; if the original is
            // not parented anywhere in the AST anymore it must be freed here
            // or ASan flags it as a leak (e.g. t_sequence_bool_ops).
            if (!antResult.finalCondp->backp()) {
                VL_DO_DANGLING(antResult.finalCondp->deleteTree(), antResult.finalCondp);
            }
        } else {
            m_graph.addLink(antResult.termVertexp, trigVtxp);
        }
        resetScope();

        SvaStateVertex* bodyEntryp = trigVtxp;
        // Non-overlapped implication is equivalent to appending ##1 before the consequent.
        // For an empty-only antecedent, IEEE 1800-2023 16.9.2.1 reduces that concatenation by
        // one tick, so the consequent starts at the current assertion clock tick.
        if (!isOverlapped && !isExactEmptySequence(antExprp)) {
            SvaStateVertex* const delayVtxp = m_graph.createStateVertex();
            m_graph.addClockedEdge(trigVtxp, delayVtxp);
            bodyEntryp = delayVtxp;
        }
        BuildResult bodyResult = buildExpr(bodyExprp, bodyEntryp, /*isTopLevelStep=*/true);
        return bodyResult;
    }

    BuildResult build(AstNodeExpr* exprp) {
        m_graph.m_startVertexp = scopedCreateVertex();
        return buildExpr(exprp, m_graph.m_startVertexp, /*isTopLevelStep=*/true);
    }
};

//######################################################################
// NFA Lowering (converts NFA graph to synthesizable AstAlways blocks)

class SvaNfaLowering final {
    AstNodeModule* const m_modp;  // Module to add state vars and always blocks to
    AstNodeDType* const m_u32DTypep;  // Shared unsigned counter dtype
    V3UniqueNames m_names{"__Vnfa"};
    size_t m_statDelayRingEdgeVisits = 0;  // Delay-ring incoming edges visited

    // Per-lowering shared context (passed to phase sub-functions)
    // Per-vertex lowering state is stored in SvaVertexData and accessed via
    // V3GraphVertex::userp() (see vtx[i]->datap()).
    struct LowerCtx final {
        FileLine* flp;  // Source location for generated AST
        int N;  // Number of vertices
        std::vector<SvaStateVertex*> vtx;  // Color-indexed vertex lookup
        std::vector<const SvaTransEdge*> edges;  // All edges (flat)
        int startIdx;  // Start vertex color index
        int matchIdx;  // Match vertex color index (-1 if none)
        AstSenTree* senTreep;  // Clock sensitivity tree
        AstNodeExpr* disableExprp;  // disable iff expression (may be nullptr)
        AstNodeExpr* matchCondp;  // Final boolean match condition (may be nullptr)
        AstVar* disableCntVarp;  // disable counter var (may be nullptr)
        AstVar* snapshotVarp;  // disable snapshot var (may be nullptr)
        VAssertType assertType;  // Assertion type for control tasks
        VAssertDirectiveType directiveType;  // Directive type for control tasks
        AstVar* assertStateVarp;  // Per-instance assertion control state
        AstVar* killVarp;  // Last observed kill generation
        SvaGraph& graph;  // NFA graph
    };

    // Build a match-now expression: stateSig[i] && $sampled(condp)
    static AstNodeExpr* buildMatchNow(FileLine* flp, AstNodeExpr* stateExprp, AstNodeExpr* condp) {
        AstNodeExpr* const statep = stateExprp->cloneTreePure(false);
        if (!condp) return statep;
        return new AstLogAnd{flp, statep, sampled(condp->cloneTreePure(false))};
    }
    static AstNodeExpr* andCond(FileLine* flp, AstNodeExpr* exprp, AstNodeExpr* condp) {
        if (!condp) return exprp;
        return new AstLogAnd{flp, exprp, condp->cloneTreePure(false)};
    }
    // bp is always non-null; only ap can be null (serving as accumulator).
    static AstNodeExpr* orExprs(FileLine* flp, AstNodeExpr* ap, AstNodeExpr* bp) {
        if (!ap) return bp;
        return new AstLogOr{flp, ap, bp};
    }
    static AstNodeExpr* buildAndOperandMatchNow(FileLine* const flp, SvaStateVertex* const termp,
                                                const std::vector<SvaStateVertex*>& midSources,
                                                AstNodeExpr* const condp) {
        UASSERT_OBJ(termp->datap()->stateSigp, termp, "AndCombiner terminal missing stateSigp");
        AstNodeExpr* resultp = buildMatchNow(flp, termp->datap()->stateSigp, condp);
        for (SvaStateVertex* const sourcep : midSources) {
            UASSERT_OBJ(sourcep->datap()->stateSigp, sourcep,
                        "AndCombiner ranged endpoint missing stateSigp");
            resultp
                = orExprs(flp, resultp, buildMatchNow(flp, sourcep->datap()->stateSigp, condp));
        }
        return resultp;
    }
    static AstNodeExpr* addThreadFailCountp(FileLine* const flp,
                                            AstNodeExpr* const totalThreadFailCountp,
                                            AstNodeExpr* const contributionp,
                                            AstNodeExpr* const enablep = nullptr) {
        // contribution = enable ? contribution : 0;
        AstNodeExpr* const enabledContributionp
            = enablep ? new AstCond{flp, enablep, contributionp,
                                    newTypedConstp(flp, contributionp->dtypep(), 0)}
                      : contributionp;
        if (!totalThreadFailCountp) return enabledContributionp;
        return new AstAdd{flp, totalThreadFailCountp, enabledContributionp};
    }
    static AstNodeExpr* killActive(LowerCtx& c) {
        return new AstNeq{c.flp, new AstVarRef{c.flp, c.killVarp, VAccess::READ},
                          assertKillGet(c.flp, c.assertType, c.directiveType, c.assertStateVarp)};
    }
    static AstNodeExpr* notKillActive(LowerCtx& c) { return new AstLogNot{c.flp, killActive(c)}; }
    static AstNodeExpr* gateNotKill(LowerCtx& c, AstNodeExpr* exprp) {
        if (!exprp) return nullptr;
        return new AstLogAnd{c.flp, exprp, notKillActive(c)};
    }
    static AstNodeExpr* nextRingIndex(FileLine* flp, AstVar* idxp, uint32_t size) {
        const auto u32Const = [flp](uint32_t value) {
            return new AstConst{flp, AstConst::WidthedValue{}, 32, value};
        };
        UASSERT(size > 1, "Delay ring index needs at least two slots");
        // idx == size - 1 ? 0 : idx + 1
        AstAdd* const addp = new AstAdd{flp, new AstVarRef{flp, idxp, VAccess::READ}, u32Const(1)};
        addp->dtypeFrom(idxp);
        AstCond* const condp = new AstCond{
            flp, new AstEq{flp, new AstVarRef{flp, idxp, VAccess::READ}, u32Const(size - 1)},
            u32Const(0), addp};
        condp->dtypeFrom(idxp);
        return condp;
    }
    static AstNodeExpr* delayRingBit(FileLine* flp, AstVar* ringp, AstNodeExpr* idxExprp,
                                     VAccess access = VAccess::READ) {
        // ring[idx]
        return new AstSel{flp, new AstVarRef{flp, ringp, access}, idxExprp, 1};
    }
    static AstNodeExpr* delayRingAtLastIndex(FileLine* const flp, AstVar* const idxp,
                                             const uint32_t size) {
        return new AstEq{flp, new AstVarRef{flp, idxp, VAccess::READ},
                         new AstConst{flp, AstConst::WidthedValue{}, 32, size - 1}};
    }
    static AstNodeExpr* delayRingOutput(FileLine* const flp, SvaStateVertex* const vtxp) {
        AstVar* const idxp = vtxp->datap()->delayRingIdxVarp;
        const uint32_t size = vtxp->m_delayRingSize;
        AstNodeExpr* const outgoingIdxp = vtxp->m_isFixedDelayRing
                                              ? new AstVarRef{flp, idxp, VAccess::READ}
                                              : nextRingIndex(flp, idxp, size);
        AstNodeExpr* outgoingValidp
            = new AstVarRef{flp, vtxp->datap()->delayRingWrappedVarp, VAccess::READ};
        if (!vtxp->m_isFixedDelayRing) {
            outgoingValidp
                = new AstLogOr{flp, outgoingValidp, delayRingAtLastIndex(flp, idxp, size)};
        }
        return new AstLogAnd{flp, outgoingValidp,
                             delayRingBit(flp, vtxp->datap()->delayRingVarp, outgoingIdxp)};
    }
    static AstNodeExpr* delayRingHasLiveBitsp(FileLine* const flp, AstVar* const liveCountVarp) {
        // active = live_count != 0;
        return new AstNeq{flp, new AstVarRef{flp, liveCountVarp, VAccess::READ},
                          newTypedConstp(flp, liveCountVarp->dtypep(), 0)};
    }

    // Phase 3 output signals
    struct SignalSet final {
        AstNodeExpr* terminalActivep = nullptr;  // OR of all successful terminal matches
        AstNodeExpr* rejectBasep = nullptr;  // Reject when a terminal match fails
        AstNodeExpr* requiredStepRejectp = nullptr;  // Per-source reject from rejectOnFail Links
        AstNodeExpr* throughoutRejectp = nullptr;  // Reject when a throughout guard drops
        AstNodeExpr* threadFailCountp = nullptr;  // Number of threads rejected on this tick
    };

    // Phase 2/2b/2c: Emit NBA state-update always blocks for registered vertices,
    // delay rings, and SAnd combiner done-latches.
    // Phase 2: State register NBA always block. Each clocked-edge target
    // latches the OR of its incoming contributions.
    void emitStateRegisterNba(LowerCtx& c) {
        AstNode* bodyp = nullptr;
        for (int i = 0; i < c.N; ++i) {
            if (!c.vtx[i]->datap()->stateVarp) continue;

            AstNodeExpr* nextStatep = nullptr;
            for (const V3GraphEdge& edger : c.vtx[i]->inEdges()) {
                const SvaTransEdge& tedger = static_cast<const SvaTransEdge&>(edger);
                if (!tedger.m_consumesCycle) continue;
                const int fromIdx = tedger.fromVtxp()->color();
                UASSERT_OBJ(c.vtx[fromIdx]->datap()->stateSigp, tedger.fromVtxp(),
                            "Clocked-edge source missing stateSig");

                AstNodeExpr* srcSigp = c.vtx[fromIdx]->datap()->stateSigp->cloneTreePure(false);
                srcSigp = andCond(c.flp, srcSigp, tedger.m_condp);

                if (c.disableExprp) {
                    AstNodeExpr* const notDisp
                        = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                    srcSigp = new AstLogAnd{c.flp, srcSigp, notDisp};
                }
                nextStatep = orExprs(c.flp, nextStatep, srcSigp);
            }

            UASSERT_OBJ(nextStatep, c.vtx[i],
                        "Registered vertex has no clocked incoming contribution");
            nextStatep = gateNotKill(c, nextStatep);

            AstAssignDly* const assignp = new AstAssignDly{
                c.flp, new AstVarRef{c.flp, c.vtx[i]->datap()->stateVarp, VAccess::WRITE},
                nextStatep};
            bodyp = AstNode::addNextNull(bodyp, assignp);
        }

        // Capture disableCnt in Phase-2 NBA before any reactive re-evaluation.
        // Emitted even for stateless graphs; snapshotOk gates rejects there too.
        if (c.snapshotVarp) {
            UASSERT_OBJ(c.disableCntVarp, c.senTreep, "snapshotVarp set without disableCntVarp");
            // disable_snapshot <= disable_count;
            AstAssignDly* const snapshotp
                = new AstAssignDly{c.flp, new AstVarRef{c.flp, c.snapshotVarp, VAccess::WRITE},
                                   new AstVarRef{c.flp, c.disableCntVarp, VAccess::READ}};
            bodyp = AstNode::addNextNull(bodyp, snapshotp);
        }
        if (!bodyp) return;
        m_modp->addStmtsp(
            new AstAlways{c.flp, VAlwaysKwd::ALWAYS, c.senTreep->cloneTree(false), bodyp});
    }

    // Phase 2b: Bitset ring-buffer delay always block.
    void emitDelayRingNba(LowerCtx& c) {
        for (int ri = 0; ri < c.N; ++ri) {
            SvaStateVertex* const vtxp = c.vtx[ri];
            if (!vtxp->datap()->delayRingVarp) continue;
            AstVar* const ringp = vtxp->datap()->delayRingVarp;
            AstVar* const idxp = vtxp->datap()->delayRingIdxVarp;
            AstVar* const liveCountVarp = vtxp->datap()->delayRingLiveCountVarp;
            AstVar* const wrappedp = vtxp->datap()->delayRingWrappedVarp;
            const uint32_t size = static_cast<uint32_t>(vtxp->m_delayRingSize);

            AstNodeExpr* incomingp = nullptr;
            for (const V3GraphEdge& edger : vtxp->inEdges()) {
                ++m_statDelayRingEdgeVisits;
                const SvaTransEdge& tedger = static_cast<const SvaTransEdge&>(edger);
                UASSERT_OBJ(tedger.m_consumesCycle == vtxp->m_isFixedDelayRing, vtxp,
                            "Delay-ring incoming edge kind mismatch");
                const int fi = tedger.fromVtxp()->color();
                UASSERT_OBJ(c.vtx[fi]->datap()->stateSigp, c.vtx[fi],
                            "Delay-ring incoming source missing stateSig");
                AstNodeExpr* contribp = c.vtx[fi]->datap()->stateSigp->cloneTreePure(false);
                contribp = andCond(c.flp, contribp, tedger.m_condp);
                if (c.disableExprp) {
                    AstNodeExpr* const notDisp
                        = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                    contribp = new AstLogAnd{c.flp, contribp, notDisp};
                }
                incomingp = orExprs(c.flp, incomingp, contribp);
            }
            UASSERT_OBJ(incomingp, vtxp, "Delay ring has no incoming edge");
            // ring[idx] <= incoming;
            AstAssignDly* const writeIncomingp = new AstAssignDly{
                c.flp,
                delayRingBit(c.flp, ringp, new AstVarRef{c.flp, idxp, VAccess::READ},
                             VAccess::WRITE),
                incomingp};
            AstNode* updateBodyp = writeIncomingp;
            // live_count <= live_count + incoming_bit - outgoing_bit;
            const int liveCountWidth = liveCountVarp->dtypep()->width();
            AstNodeExpr* const incomingIncrementp
                = new AstExtend{c.flp, incomingp->cloneTreePure(false), liveCountWidth};
            AstNodeExpr* const outgoingp = delayRingOutput(c.flp, vtxp);
            AstSub* const nextLiveCountp
                = new AstSub{c.flp,
                             new AstAdd{c.flp, new AstVarRef{c.flp, liveCountVarp, VAccess::READ},
                                        incomingIncrementp},
                             new AstExtend{c.flp, outgoingp, liveCountWidth}};
            updateBodyp->addNext(new AstAssignDly{
                c.flp, new AstVarRef{c.flp, liveCountVarp, VAccess::WRITE}, nextLiveCountp});
            // wrapped <= wrapped || idx == size - 1;
            updateBodyp->addNext(
                new AstAssignDly{c.flp, new AstVarRef{c.flp, wrappedp, VAccess::WRITE},
                                 new AstLogOr{c.flp, new AstVarRef{c.flp, wrappedp, VAccess::READ},
                                              delayRingAtLastIndex(c.flp, idxp, size)}});
            // idx <= next_idx;
            updateBodyp->addNext(new AstAssignDly{c.flp,
                                                  new AstVarRef{c.flp, idxp, VAccess::WRITE},
                                                  nextRingIndex(c.flp, idxp, size)});

            AstNodeExpr* clearCondp = killActive(c);
            if (vtxp->m_delayRingClearCondp) {
                clearCondp = orExprs(c.flp, clearCondp,
                                     sampled(vtxp->m_delayRingClearCondp->cloneTreePure(false)));
            }
            if (vtxp->m_abortClearp) {
                clearCondp = orExprs(c.flp, clearCondp,
                                     sampled(vtxp->m_abortClearp->cloneTreePure(false)));
            }
            if (c.disableExprp) {
                clearCondp = orExprs(c.flp, clearCondp, c.disableExprp->cloneTreePure(false));
            }
            AstNodeExpr* guardp = nullptr;
            for (AstNodeExpr* const cp : vtxp->m_throughoutConds) {
                AstNodeExpr* const sampledp = sampled(cp->cloneTreePure(false));
                guardp = guardp ? static_cast<AstNodeExpr*>(new AstLogAnd{c.flp, guardp, sampledp})
                                : sampledp;
            }
            if (guardp) clearCondp = orExprs(c.flp, clearCondp, new AstLogNot{c.flp, guardp});
            // Logically clear the ring without touching its wide storage.
            AstAssignDly* const clearCountp
                = new AstAssignDly{c.flp, new AstVarRef{c.flp, liveCountVarp, VAccess::WRITE},
                                   newTypedConstp(c.flp, liveCountVarp->dtypep(), 0)};
            clearCountp->addNext(new AstAssignDly{c.flp,
                                                  new AstVarRef{c.flp, wrappedp, VAccess::WRITE},
                                                  new AstConst{c.flp, AstConst::BitFalse{}}});
            clearCountp->addNext(new AstAssignDly{c.flp,
                                                  new AstVarRef{c.flp, idxp, VAccess::WRITE},
                                                  newTypedConstp(c.flp, idxp->dtypep(), 0)});
            updateBodyp = new AstIf{c.flp, clearCondp, clearCountp, updateBodyp};

            m_modp->addStmtsp(new AstAlways{c.flp, VAlwaysKwd::ALWAYS,
                                            c.senTreep->cloneTree(false), updateBodyp});
        }
    }

    // Phase 2c: SAnd combiner done-latch always block.
    // NBA semantics ensure doneL/doneR read pre-update values (IEEE 16.9.5).
    void emitAndCombinerDoneLatchNba(LowerCtx& c) {
        for (int ai = 0; ai < c.N; ++ai) {
            if (!c.vtx[ai]->datap()->doneLVarp) continue;
            // doneLVars is non-null only for AndCombiner vertices, which always
            // have both m_andLhsTermp and m_andRhsTermp set at build time.
            const SvaStateVertex* const avp = c.vtx[ai];
            UASSERT_OBJ(avp->m_andLhsTermp && avp->m_andRhsTermp, avp,
                        "AndCombiner vertex missing LHS/RHS terminal");
            const int l = avp->m_andLhsTermp->color();
            const int r = avp->m_andRhsTermp->color();
            // resolveLinks' 2*N+2 fixed-point pass is guaranteed to populate
            // stateSigp on every AndCombiner and its LHS/RHS terminals.
            UASSERT_OBJ(c.vtx[l]->datap()->stateSigp && c.vtx[r]->datap()->stateSigp
                            && c.vtx[ai]->datap()->stateSigp,
                        avp, "AndCombiner stateSigp chain unresolved after resolveLinks");

            AstAssignDly* const clearLp = new AstAssignDly{
                c.flp, new AstVarRef{c.flp, c.vtx[ai]->datap()->doneLVarp, VAccess::WRITE},
                new AstConst{c.flp, AstConst::BitFalse{}}};
            AstAssignDly* const clearRp = new AstAssignDly{
                c.flp, new AstVarRef{c.flp, c.vtx[ai]->datap()->doneRVarp, VAccess::WRITE},
                new AstConst{c.flp, AstConst::BitFalse{}}};
            clearLp->addNext(clearRp);

            AstNodeExpr* const matchLNowp = buildAndOperandMatchNow(
                c.flp, c.vtx[l], avp->m_andLhsMidSources, avp->m_andLhsCondp);
            AstNodeExpr* const matchRNowp = buildAndOperandMatchNow(
                c.flp, c.vtx[r], avp->m_andRhsMidSources, avp->m_andRhsCondp);
            AstNodeExpr* gateLp = matchLNowp;
            AstNodeExpr* gateRp = matchRNowp;
            if (c.disableExprp) {
                AstNodeExpr* const notDisLp
                    = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                gateLp = new AstLogAnd{c.flp, gateLp, notDisLp};
                AstNodeExpr* const notDisRp
                    = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                gateRp = new AstLogAnd{c.flp, gateRp, notDisRp};
            }
            AstAssignDly* const setLp = new AstAssignDly{
                c.flp, new AstVarRef{c.flp, c.vtx[ai]->datap()->doneLVarp, VAccess::WRITE},
                new AstConst{c.flp, AstConst::BitTrue{}}};
            AstIf* const setLIfp = new AstIf{c.flp, gateLp, setLp, nullptr};
            AstAssignDly* const setRp = new AstAssignDly{
                c.flp, new AstVarRef{c.flp, c.vtx[ai]->datap()->doneRVarp, VAccess::WRITE},
                new AstConst{c.flp, AstConst::BitTrue{}}};
            AstIf* const setRIfp = new AstIf{c.flp, gateRp, setRp, nullptr};
            setLIfp->addNext(setRIfp);

            AstNodeExpr* const clearCondp = new AstLogOr{
                c.flp, killActive(c), c.vtx[ai]->datap()->stateSigp->cloneTreePure(false)};
            AstIf* const topp = new AstIf{c.flp, clearCondp, clearLp, setLIfp};
            m_modp->addStmtsp(
                new AstAlways{c.flp, VAlwaysKwd::ALWAYS, c.senTreep->cloneTree(false), topp});
        }
    }

    void emitKillAckNba(LowerCtx& c) {
        AstAssignDly* const ackp = new AstAssignDly{
            c.flp, new AstVarRef{c.flp, c.killVarp, VAccess::WRITE},
            assertKillGet(c.flp, c.assertType, c.directiveType, c.assertStateVarp)};
        m_modp->addStmtsp(
            new AstAlways{c.flp, VAlwaysKwd::ALWAYS, c.senTreep->cloneTree(false), ackp});
    }

    // Phase 3/3a/3b: Compute terminal match/reject signals, required-step reject,
    // throughout-drop reject; clean up intermediate state signals.
    // Phase 3: terminalActive and rejectBase from Links to matchVertex.
    // Builder only adds Links (non-clocked) to matchVertex via addLink in
    // wireMatchAndMidSources. When outPerMidSrcsp is non-null, also collect
    // the per-edge match signal (IEEE 1800-2023 16.14.3 cover sequence: each
    // end-of-match fires the action independently, no OR-fold).
    void computeTerminalMatchAndReject(LowerCtx& c, AstNodeExpr* snapshotOkp, SignalSet& sigs,
                                       std::vector<AstNodeExpr*>* outPerMidSrcsp = nullptr) {
        for (const SvaTransEdge* const tedgep : c.edges) {
            if (tedgep->toVtxp() != c.graph.m_matchVertexp) continue;
            const int fi = tedgep->fromVtxp()->color();
            UASSERT_OBJ(c.vtx[fi]->datap()->stateSigp, tedgep->fromVtxp(),
                        "Terminal-link source missing stateSig");

            AstNodeExpr* srcSigp = c.vtx[fi]->datap()->stateSigp->cloneTreePure(false);
            srcSigp = andCond(c.flp, srcSigp, tedgep->m_condp);
            if (snapshotOkp) {
                srcSigp = new AstLogAnd{c.flp, srcSigp, snapshotOkp->cloneTreePure(false)};
            }
            if (outPerMidSrcsp) {
                // Per-mid signal must also AND in matchCondp (the final boolean
                // check, e.g. sampled(b) for `a ##[1:3] b`). assembleResult does
                // this for the OR-collapsed terminalActivep; we replicate it
                // per-edge here so each end-of-match is gated identically.
                AstNodeExpr* perMidp = srcSigp->cloneTreePure(false);
                if (c.matchCondp) {
                    perMidp = new AstLogAnd{c.flp, perMidp,
                                            sampled(c.matchCondp->cloneTreePure(false))};
                }
                outPerMidSrcsp->push_back(perMidp);
            }

            if (tedgep->fromVtxp()->m_delayRingSize && !tedgep->fromVtxp()->m_isFixedDelayRing) {
                sigs.terminalActivep
                    = orExprs(c.flp, sigs.terminalActivep, srcSigp->cloneTreePure(false));
                // reject |= ring[next_idx] && final_condition;
                AstNodeExpr* expireContribp = delayRingOutput(c.flp, tedgep->fromVtxp());
                expireContribp = andCond(c.flp, expireContribp, tedgep->m_condp);
                if (snapshotOkp) {
                    expireContribp
                        = new AstLogAnd{c.flp, expireContribp, snapshotOkp->cloneTreePure(false)};
                }
                sigs.rejectBasep = orExprs(c.flp, sigs.rejectBasep, expireContribp);
                VL_DO_DANGLING(srcSigp->deleteTree(), srcSigp);
            } else if (tedgep->fromVtxp()->m_isUnbounded || tedgep->fromVtxp()->m_isAndCombiner) {
                sigs.terminalActivep = orExprs(c.flp, sigs.terminalActivep, srcSigp);
            } else {
                sigs.terminalActivep
                    = orExprs(c.flp, sigs.terminalActivep, srcSigp->cloneTreePure(false));
                sigs.rejectBasep = orExprs(c.flp, sigs.rejectBasep, srcSigp);
            }
        }
        // wireMatchAndMidSources always adds a Link from result.termVertexp
        // to m_matchVertexp, so the loop above always sets terminalActivep.
        UASSERT_OBJ(sigs.terminalActivep, c.graph.m_matchVertexp,
                    "No terminal edge to match vertex");
    }

    AstNodeExpr* newThroughoutThreadFailCountp(LowerCtx& c, AstVar* const delayRingLiveCountVarp,
                                               AstNodeExpr* const stateExprp,
                                               AstNodeExpr* const notGuardp) {
        AstNodeExpr* const activeThreadCountp
            = delayRingLiveCountVarp
                  ? static_cast<AstNodeExpr*>(
                        new AstVarRef{c.flp, delayRingLiveCountVarp, VAccess::READ})
                  : new AstExtend{c.flp, stateExprp->cloneTreePure(false), m_u32DTypep->width()};
        return addThreadFailCountp(c.flp, nullptr, activeThreadCountp,
                                   notGuardp->cloneTreePure(false));
    }

    // Phase 3b: Throughout-drop rejection (IEEE 16.9.9).
    void computeThroughoutReject(LowerCtx& c, SignalSet& sigs, const bool needThreadFailCount) {
        for (int i = 0; i < c.N; ++i) {
            const auto& conds = c.vtx[i]->m_throughoutConds;
            if (conds.empty()) continue;
            if (c.vtx[i]->m_isAndCombiner) continue;
            AstNodeExpr* stateExprp = nullptr;
            if (c.vtx[i]->datap()->stateVarp) {
                stateExprp = new AstVarRef{c.flp, c.vtx[i]->datap()->stateVarp, VAccess::READ};
            } else if (c.vtx[i]->datap()->delayRingVarp && c.vtx[i]->m_isFixedDelayRing) {
                stateExprp
                    = delayRingHasLiveBitsp(c.flp, c.vtx[i]->datap()->delayRingLiveCountVarp);
            } else {
                UASSERT_OBJ(c.vtx[i]->datap()->stateSigp, c.vtx[i],
                            "Throughout-conds vertex missing state representation");
                stateExprp = c.vtx[i]->datap()->stateSigp->cloneTreePure(false);
            }
            AstNodeExpr* guardp = nullptr;
            for (AstNodeExpr* const cp : conds) {
                AstNodeExpr* const sp = sampled(cp->cloneTreePure(false));
                guardp = guardp ? static_cast<AstNodeExpr*>(new AstLogAnd{c.flp, guardp, sp}) : sp;
            }
            AstNodeExpr* const notGuardp = new AstLogNot{c.flp, guardp};
            if (needThreadFailCount) {
                AstNodeExpr* const contributionp = newThroughoutThreadFailCountp(
                    c, c.vtx[i]->datap()->delayRingLiveCountVarp, stateExprp, notGuardp);
                sigs.threadFailCountp
                    = addThreadFailCountp(c.flp, sigs.threadFailCountp, contributionp);
            }
            sigs.throughoutRejectp = orExprs(c.flp, sigs.throughoutRejectp,
                                             new AstLogAnd{c.flp, stateExprp, notGuardp});
        }
    }

    SignalSet computeSignals(LowerCtx& c, const bool snapshotGatesNfa,
                             const bool needThreadFailCount,
                             const bool needThroughoutThreadFailCount,
                             std::vector<AstNodeExpr*>* outPerMidSrcsp = nullptr) {
        SignalSet sigs;

        // Snapshot comparison expression for disable-iff counter.
        // snapshotVarp and disableCntVarp are allocated together.
        AstNodeExpr* snapshotOkp = nullptr;
        if (c.snapshotVarp) {
            UASSERT_OBJ(c.disableCntVarp, c.senTreep, "snapshotVarp set without disableCntVarp");
            snapshotOkp = new AstEq{c.flp, new AstVarRef{c.flp, c.snapshotVarp, VAccess::READ},
                                    new AstVarRef{c.flp, c.disableCntVarp, VAccess::READ}};
        }

        computeTerminalMatchAndReject(c, snapshotGatesNfa ? snapshotOkp : nullptr, sigs,
                                      outPerMidSrcsp);

        // Phase 3a: required-step rejection.
        // Builder only sets m_rejectOnFail on non-clocked Links with m_condp
        // or m_condVtxp, and the source always has a resolved stateSig.
        for (const SvaTransEdge* const tedgep : c.edges) {
            if (!tedgep->m_rejectOnFail) continue;
            const int fi = tedgep->fromVtxp()->color();
            UASSERT_OBJ(c.vtx[fi]->datap()->stateSigp && (tedgep->m_condp || tedgep->m_condVtxp),
                        tedgep->fromVtxp(),
                        "rejectOnFail Link must have condp/condVtxp and source stateSig");
            AstNodeExpr* const srcSigp = c.vtx[fi]->datap()->stateSigp->cloneTreePure(false);
            AstNodeExpr* condp = nullptr;
            if (tedgep->m_condVtxp) {
                const int ci = tedgep->m_condVtxp->color();
                UASSERT_OBJ(c.vtx[ci]->datap()->stateSigp, tedgep->m_condVtxp,
                            "rejectOnFail condVtxp missing stateSig");
                condp = c.vtx[ci]->datap()->stateSigp->cloneTreePure(false);
                if (tedgep->m_condp) {
                    condp = new AstLogOr{c.flp, condp, tedgep->m_condp->cloneTreePure(false)};
                }
            } else {
                condp = tedgep->m_condp->cloneTreePure(false);
            }
            AstNodeExpr* const notCondp = new AstLogNot{c.flp, condp};
            AstNodeExpr* const rawFailp = new AstLogAnd{c.flp, srcSigp, notCondp};
            if (needThreadFailCount) {
                // thread_fail_count += fail;
                sigs.threadFailCountp = addThreadFailCountp(
                    c.flp, sigs.threadFailCountp,
                    new AstExtend{c.flp, rawFailp->cloneTreePure(false), m_u32DTypep->width()});
            }
            AstNodeExpr* const failp = gateNotKill(c, rawFailp);
            sigs.requiredStepRejectp = orExprs(c.flp, sigs.requiredStepRejectp, failp);
        }

        computeThroughoutReject(c, sigs, needThroughoutThreadFailCount);
        if (sigs.threadFailCountp) {
            sigs.threadFailCountp
                = addThreadFailCountp(c.flp, nullptr, sigs.threadFailCountp, notKillActive(c));
            // A disabled assertion cancels every pending attempt without executing its action
            // block. Apply both the current disable level and the captured generation check to
            // the multiplicity counter, just as the Boolean terminal/reject signals below do.
            // Without this gate the primary AstAssert is suppressed while the replay Always
            // still emits fail actions for the canceled attempts.
            if (c.disableExprp) {
                sigs.threadFailCountp = addThreadFailCountp(
                    c.flp, nullptr, sigs.threadFailCountp,
                    new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)});
            }
            if (snapshotOkp) {
                sigs.threadFailCountp = addThreadFailCountp(c.flp, nullptr, sigs.threadFailCountp,
                                                            snapshotOkp->cloneTreePure(false));
            }
        }
        sigs.terminalActivep = gateNotKill(c, sigs.terminalActivep);
        sigs.rejectBasep = gateNotKill(c, sigs.rejectBasep);
        sigs.throughoutRejectp = gateNotKill(c, sigs.throughoutRejectp);

        // Clean up intermediate state signals. These are orphan subtrees
        // (never linked into the enclosing AST); deleteTree() is immediate
        // which is what we want since stateSigp lifetime ends with this scope.
        for (int i = 0; i < c.N; ++i) {
            AstNodeExpr*& sigp = c.vtx[i]->datap()->stateSigp;
            if (sigp) VL_DO_DANGLING(sigp->deleteTree(), sigp);
        }
        // Disable iff gating (IEEE 1800-2023 16.12). The edge counter misses a
        // continuously-true disable, so gate on the current level value too.
        if (c.disableExprp) {
            // terminalActivep is always set, so gate it unconditionally.
            AstNodeExpr* const notTermp
                = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
            sigs.terminalActivep = new AstLogAnd{c.flp, sigs.terminalActivep, notTermp};
            if (sigs.rejectBasep) {
                AstNodeExpr* const notDisp
                    = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                sigs.rejectBasep = new AstLogAnd{c.flp, sigs.rejectBasep, notDisp};
            }
            if (sigs.throughoutRejectp) {
                AstNodeExpr* const notDisp
                    = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                sigs.throughoutRejectp = new AstLogAnd{c.flp, sigs.throughoutRejectp, notDisp};
            }
            if (sigs.requiredStepRejectp) {
                AstNodeExpr* const notDisp
                    = new AstLogNot{c.flp, c.disableExprp->cloneTreePure(false)};
                sigs.requiredStepRejectp = new AstLogAnd{c.flp, sigs.requiredStepRejectp, notDisp};
            }
        }

        if (snapshotOkp) {
            VL_DO_DANGLING(snapshotOkp->deleteTree(), snapshotOkp);
            snapshotOkp = nullptr;
        }

        return sigs;
    }

    // Phase 1: Resolve combinational Links via fixed-point propagation.
    void resolveLinks(LowerCtx& c, AstNodeExpr* triggerExprp) {
        // datap() was freshly allocated in lower() -- all stateSigp start null.
        c.vtx[c.startIdx]->datap()->stateSigp = triggerExprp->cloneTreePure(false);
        for (int i = 0; i < c.N; ++i) {
            if (c.vtx[i]->datap()->stateVarp) {
                c.vtx[i]->datap()->stateSigp
                    = new AstVarRef{c.flp, c.vtx[i]->datap()->stateVarp, VAccess::READ};
            } else if (c.vtx[i]->datap()->delayRingVarp) {
                if (c.vtx[i]->m_isFixedDelayRing) {
                    // state = ring[idx];
                    c.vtx[i]->datap()->stateSigp = delayRingOutput(c.flp, c.vtx[i]);
                } else {
                    c.vtx[i]->datap()->stateSigp
                        = delayRingHasLiveBitsp(c.flp, c.vtx[i]->datap()->delayRingLiveCountVarp);
                }
            }
        }
        // Fixed-point propagation along zero-delay (Link) edges.
        // Worst case: longest chain is N hops; SAnd seeding adds one extra round;
        // factor-of-2 covers reverse-order dependencies.
        for (int pass = 0; pass < 2 * c.N + 2; ++pass) {
            bool changed = false;
            // Seed SAnd combiners (sub-NFA termVertices may only be available
            // after a propagation pass).
            for (int i = 0; i < c.N; ++i) {
                if (!c.vtx[i]->m_isAndCombiner) continue;
                if (c.vtx[i]->datap()->stateSigp) continue;
                // AndCombiner vertices always have both terminal pointers set.
                UASSERT_OBJ(c.vtx[i]->m_andLhsTermp && c.vtx[i]->m_andRhsTermp, c.vtx[i],
                            "AndCombiner vertex missing LHS/RHS terminal");
                const int l = c.vtx[i]->m_andLhsTermp->color();
                const int r = c.vtx[i]->m_andRhsTermp->color();
                const auto sourcesResolved = [](SvaStateVertex* const termp,
                                                const std::vector<SvaStateVertex*>& sources) {
                    if (!termp->datap()->stateSigp) return false;
                    for (SvaStateVertex* const sourcep : sources) {
                        if (!sourcep->datap()->stateSigp) return false;
                    }
                    return true;
                };
                if (!sourcesResolved(c.vtx[l], c.vtx[i]->m_andLhsMidSources)
                    || !sourcesResolved(c.vtx[r], c.vtx[i]->m_andRhsMidSources)) {
                    continue;
                }
                AstNodeExpr* const matchLp = buildAndOperandMatchNow(
                    c.flp, c.vtx[l], c.vtx[i]->m_andLhsMidSources, c.vtx[i]->m_andLhsCondp);
                AstNodeExpr* const matchRp = buildAndOperandMatchNow(
                    c.flp, c.vtx[r], c.vtx[i]->m_andRhsMidSources, c.vtx[i]->m_andRhsCondp);
                AstNodeExpr* const doneLOrp = new AstLogOr{
                    c.flp, new AstVarRef{c.flp, c.vtx[i]->datap()->doneLVarp, VAccess::READ},
                    matchLp};
                AstNodeExpr* const doneROrp = new AstLogOr{
                    c.flp, new AstVarRef{c.flp, c.vtx[i]->datap()->doneRVarp, VAccess::READ},
                    matchRp};
                AstNodeExpr* const bothp = new AstLogAnd{c.flp, doneLOrp, doneROrp};
                AstNodeExpr* const oneNowp = new AstLogOr{c.flp, matchLp->cloneTreePure(false),
                                                          matchRp->cloneTreePure(false)};
                c.vtx[i]->datap()->stateSigp = new AstLogAnd{c.flp, bothp, oneNowp};
                changed = true;
            }
            // Propagate Link edges
            for (int fi = 0; fi < c.N; ++fi) {
                if (!c.vtx[fi]->datap()->stateSigp) continue;
                for (const V3GraphEdge& edger : c.vtx[fi]->outEdges()) {
                    const SvaTransEdge& tedger = static_cast<const SvaTransEdge&>(edger);
                    if (tedger.m_consumesCycle) continue;
                    const int ti = tedger.toVtxp()->color();
                    if (tedger.toVtxp()->m_isMatch || tedger.toVtxp()->m_isRejectSink) continue;
                    AstNodeExpr* const contributionp
                        = andCond(c.flp, c.vtx[fi]->datap()->stateSigp->cloneTreePure(false),
                                  tedger.m_condp);
                    if (!c.vtx[ti]->datap()->stateSigp) {
                        c.vtx[ti]->datap()->stateSigp = contributionp;
                        changed = true;
                    } else if (!c.vtx[ti]->datap()->needsReg) {
                        c.vtx[ti]->datap()->stateSigp
                            = orExprs(c.flp, c.vtx[ti]->datap()->stateSigp, contributionp);
                        changed = true;
                    } else {
                        VL_DO_DANGLING(contributionp->deleteTree(), contributionp);
                    }
                }
            }
            if (!changed) break;
        }
    }

public:
    // Combine terminal/reject signals into final output expression.
    static AstNodeExpr* assembleResult(AstNodeCoverOrAssert* const assertp, const bool negated,
                                       AstNodeExpr* const matchCondp, const SignalSet& sigs,
                                       AstNodeExpr** const outMatchpp) {
        FileLine* const flp = assertp->fileline();
        const bool isCover = VN_IS(assertp, Cover);
        AstNodeExpr* const terminalActivep = sigs.terminalActivep;
        AstNodeExpr* const rejectBasep = sigs.rejectBasep;
        AstNodeExpr* const throughoutRejectp = sigs.throughoutRejectp;
        AstNodeExpr* const requiredStepRejectp = sigs.requiredStepRejectp;
        // Property negation (IEEE 1800-2023 16.12.1 `not`): invert match/reject.
        if (negated) {
            if (isCover) {
                if (terminalActivep)
                    VL_DO_DANGLING(terminalActivep->deleteTree(), terminalActivep);
                AstNodeExpr* negRejectp = nullptr;
                if (matchCondp && rejectBasep) {
                    AstNodeExpr* const sampledCondp = sampled(matchCondp->cloneTreePure(false));
                    AstNodeExpr* const notCondp = new AstLogNot{flp, sampledCondp};
                    negRejectp = new AstLogAnd{flp, rejectBasep, notCondp};
                } else if (rejectBasep) {
                    VL_DO_DANGLING(rejectBasep->deleteTree(), rejectBasep);
                }
                if (throughoutRejectp) negRejectp = orExprs(flp, negRejectp, throughoutRejectp);
                if (requiredStepRejectp)
                    negRejectp = orExprs(flp, negRejectp, requiredStepRejectp);
                return negRejectp ? negRejectp : new AstConst{flp, AstConst::BitFalse{}};
            }
            // Negated assert/assume: output = !match.
            AstNodeExpr* matchp = terminalActivep;
            if (matchCondp) {
                AstNodeExpr* const sampledCondp = sampled(matchCondp->cloneTreePure(false));
                matchp = new AstLogAnd{flp, matchp, sampledCondp};
            }
            if (outMatchpp) {
                AstNodeExpr* notPMatchp = nullptr;
                if (matchCondp && rejectBasep) {
                    AstNodeExpr* const sampledCondp = sampled(matchCondp->cloneTreePure(false));
                    notPMatchp = new AstLogAnd{flp, rejectBasep->cloneTreePure(false),
                                               new AstLogNot{flp, sampledCondp}};
                } else if (rejectBasep) {
                    notPMatchp = rejectBasep->cloneTreePure(false);
                }
                if (throughoutRejectp)
                    notPMatchp = orExprs(flp, notPMatchp, throughoutRejectp->cloneTreePure(false));
                if (requiredStepRejectp)
                    notPMatchp
                        = orExprs(flp, notPMatchp, requiredStepRejectp->cloneTreePure(false));
                *outMatchpp = notPMatchp;
            }
            if (throughoutRejectp)
                VL_DO_DANGLING(throughoutRejectp->deleteTree(), throughoutRejectp);
            if (rejectBasep) VL_DO_DANGLING(rejectBasep->deleteTree(), rejectBasep);
            if (requiredStepRejectp)
                VL_DO_DANGLING(requiredStepRejectp->deleteTree(), requiredStepRejectp);
            AstNodeExpr* const resultExprp = new AstLogNot{flp, matchp};
            return resultExprp;
        }
        if (isCover) {
            if (throughoutRejectp)
                VL_DO_DANGLING(throughoutRejectp->deleteTree(), throughoutRejectp);
            if (rejectBasep) VL_DO_DANGLING(rejectBasep->deleteTree(), rejectBasep);
            if (requiredStepRejectp)
                VL_DO_DANGLING(requiredStepRejectp->deleteTree(), requiredStepRejectp);
            if (matchCondp) {
                AstNodeExpr* const sampledCondp = sampled(matchCondp->cloneTreePure(false));
                return new AstLogAnd{flp, terminalActivep, sampledCondp};
            }
            return terminalActivep;
        }
        // Assert/assume: output = !reject
        AstNodeExpr* rejectp = nullptr;
        if (matchCondp && rejectBasep) {
            AstNodeExpr* const sampledCondp = sampled(matchCondp->cloneTreePure(false));
            rejectp = new AstLogAnd{flp, rejectBasep, new AstLogNot{flp, sampledCondp}};
        } else if (rejectBasep) {
            VL_DO_DANGLING(rejectBasep->deleteTree(), rejectBasep);
        }
        if (outMatchpp) {
            AstNodeExpr* matchExprp = terminalActivep->cloneTreePure(false);
            if (matchCondp) {
                AstNodeExpr* const sp = sampled(matchCondp->cloneTreePure(false));
                matchExprp = new AstLogAnd{flp, matchExprp, sp};
            }
            *outMatchpp = matchExprp;
        }
        if (terminalActivep) VL_DO_DANGLING(terminalActivep->deleteTree(), terminalActivep);
        if (throughoutRejectp) rejectp = orExprs(flp, rejectp, throughoutRejectp);
        if (requiredStepRejectp) rejectp = orExprs(flp, rejectp, requiredStepRejectp);
        if (!rejectp) return new AstConst{flp, AstConst::BitTrue{}};
        AstNodeExpr* const resultExprp = new AstLogNot{flp, rejectp};
        return resultExprp;
    }

    explicit SvaNfaLowering(AstNodeModule* modp)
        : m_modp{modp}
        , m_u32DTypep{modp->findBasicDType(VBasicDTypeKwd::UINT32)} {}
    ~SvaNfaLowering() {
        V3Stats::addStatSum("Assertions, NFA delay ring edge visits", m_statDelayRingEdgeVisits);
    }

    // Lower NFA graph to synthesizable AstAlways blocks and raw result signals.
    // Links are combinational; Edges are registered (NBA).
    SignalSet lower(AstNodeCoverOrAssert* const assertp, SvaGraph& graph,
                    AstSenTree* const senTreep, AstNodeExpr* const matchCondp,
                    AstNodeExpr* const disableExprp, AstVar* const disableCntVarp,
                    AstVar* const snapshotVarp, const bool snapshotGatesNfa,
                    AstNodeExpr* const strongStartCondp, AstNode* const strongFailsp,
                    const bool negated, const bool needThreadFailCount,
                    const bool needThroughoutThreadFailCount,
                    std::vector<AstNodeExpr*>* const outPerMidSrcsp) {
        FileLine* const flp = assertp->fileline();
        AstCover* const coverp = VN_CAST(assertp, Cover);
        const bool isSeqEvent = coverp && coverp->isSeqEvent();
        const VAssertType assertType
            = isSeqEvent ? VAssertType{VAssertType::INTERNAL} : assertp->userType();
        const VAssertDirectiveType directiveType
            = isSeqEvent ? VAssertDirectiveType{VAssertDirectiveType::INTERNAL}
                         : assertp->directive();
        const std::string baseName = m_names.get("");

        // Number vertices with sequential colors for array indexing.
        int N = 0;
        for (V3GraphVertex& vtxr : graph.m_graph.vertices()) { vtxr.color(N++); }
        std::vector<SvaStateVertex*> vtx(N, nullptr);
        for (V3GraphVertex& vtxr : graph.m_graph.vertices()) {
            vtx[vtxr.color()] = static_cast<SvaStateVertex*>(&vtxr);
        }
        const int startIdx = graph.m_startVertexp->color();
        const int matchIdx = graph.m_matchVertexp ? graph.m_matchVertexp->color() : -1;
        const std::vector<const SvaTransEdge*> edges = graph.allEdges();

        // Allocate per-vertex lowering data (stored via V3GraphVertex::userp()).
        std::vector<std::unique_ptr<SvaVertexData>> vertexData(N);
        for (int i = 0; i < N; ++i) {
            vertexData[i] = std::make_unique<SvaVertexData>();
            vtx[i]->userp(vertexData[i].get());
        }

        // Identify registered vertices (targets of clocked edges).
        for (int i = 0; i < N; ++i) {
            for (const V3GraphEdge& edger : vtx[i]->outEdges()) {
                const SvaTransEdge& tedger = static_cast<const SvaTransEdge&>(edger);
                const int toIdx = tedger.toVtxp()->color();
                if (tedger.m_consumesCycle && toIdx != matchIdx
                    && !tedger.toVtxp()->m_isRejectSink) {
                    vtx[toIdx]->datap()->needsReg = true;
                }
            }
        }

        AstVar* const killVarp
            = new AstVar{flp, VVarType::MODULETEMP, baseName + "__kill", m_u32DTypep};
        killVarp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(killVarp);
        for (int i = 0; i < N; ++i) {
            if (vtx[i]->m_isAndCombiner) {
                const std::string base = baseName + "__a" + std::to_string(i);
                AstVar* const lp = new AstVar{flp, VVarType::MODULETEMP, base + "_doneL",
                                              m_modp->findBitDType()};
                lp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(lp);
                vtx[i]->datap()->doneLVarp = lp;
                AstVar* const rp = new AstVar{flp, VVarType::MODULETEMP, base + "_doneR",
                                              m_modp->findBitDType()};
                rp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(rp);
                vtx[i]->datap()->doneRVarp = rp;
                continue;
            }
            if (vtx[i]->m_delayRingSize) {
                const std::string base = baseName + "__d" + std::to_string(i);
                // bit [size-1:0] ring;
                AstNodeDType* const ringDTypep = m_modp->findBitDType(
                    vtx[i]->m_delayRingSize, vtx[i]->m_delayRingSize, VSigning::UNSIGNED);
                AstVar* const ringp
                    = new AstVar{flp, VVarType::MODULETEMP, base + "_ring", ringDTypep};
                ringp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(ringp);
                vtx[i]->datap()->delayRingVarp = ringp;
                // int unsigned idx;
                AstVar* const idxp
                    = new AstVar{flp, VVarType::MODULETEMP, base + "_idx", m_u32DTypep};
                idxp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(idxp);
                vtx[i]->datap()->delayRingIdxVarp = idxp;
                // int unsigned live_count;
                AstVar* const liveCountVarp
                    = new AstVar{flp, VVarType::MODULETEMP, base + "_liveCount", m_u32DTypep};
                liveCountVarp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(liveCountVarp);
                vtx[i]->datap()->delayRingLiveCountVarp = liveCountVarp;
                AstVar* const wrappedp = new AstVar{flp, VVarType::MODULETEMP, base + "_wrapped",
                                                    m_modp->findBitDType()};
                wrappedp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(wrappedp);
                vtx[i]->datap()->delayRingWrappedVarp = wrappedp;
                continue;
            }
            if (!vtx[i]->datap()->needsReg) continue;
            if (i == startIdx || vtx[i]->m_isMatch) continue;
            const std::string varName = baseName + "__s" + std::to_string(i);
            AstVar* const varp
                = new AstVar{flp, VVarType::MODULETEMP, varName, m_modp->findBitDType()};
            varp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(varp);
            vtx[i]->datap()->stateVarp = varp;
        }

        // Build lowering context for phase sub-functions.
        LowerCtx c{flp,           N,
                   vtx,           edges,
                   startIdx,      matchIdx,
                   senTreep,      disableExprp,
                   matchCondp,    disableCntVarp,
                   snapshotVarp,  assertType,
                   directiveType, isSeqEvent ? nullptr : assertp->assertStateVarp(),
                   killVarp,      graph};

        // Phase 1: Resolve combinational Links via fixed-point propagation.
        AstNodeExpr* const triggerExprp
            = isSeqEvent ? new AstConst{flp, AstConst::BitTrue{}}
                         : assertOnCond(flp, assertp->userType(), assertp->directive(),
                                        assertp->assertStateVarp());
        bool hasStrongAlwaysPending = false;
        for (int i = 0; i < N; ++i) {
            if (vtx[i]->m_strongPending && !vtx[i]->m_strongNexttimePending) {
                hasStrongAlwaysPending = true;
                break;
            }
        }
        AstAssert* const assertNodep = VN_CAST(assertp, Assert);
        AstNodeExpr* const startStrongAttemptp
            = hasStrongAlwaysPending && assertNodep && !negated && strongStartCondp
                  ? new AstLogAnd{flp, triggerExprp->cloneTreePure(false), strongStartCondp}
                  : nullptr;
        if (!startStrongAttemptp && strongStartCondp)
            VL_DO_DANGLING(strongStartCondp->deleteTree(), strongStartCondp);
        resolveLinks(c, triggerExprp);
        VL_DO_DANGLING(triggerExprp->deleteTree(), triggerExprp);

        // Phase 2/2b/2c: Emit NBA state-update, delay-ring, and SAnd done-latch logic.
        emitStateRegisterNba(c);
        emitDelayRingNba(c);
        emitAndCombinerDoneLatchNba(c);
        emitKillAckNba(c);

        // Phase 3/3a/3b: Compute terminal match/reject signals (cleans up stateSig).
        SignalSet sigs = computeSignals(c, snapshotGatesNfa, needThreadFailCount,
                                        needThroughoutThreadFailCount, outPerMidSrcsp);
        // A required-step reject and a terminal-condition reject necessarily originate at
        // different sequence positions, hence from distinct attempts when they coincide on one
        // clock tick. Preserve both outcomes. Do not add the terminal reject when a throughout
        // guard is present: that guard is attached to every active sequence position, including
        // the terminal one, so its thread count can already contain this same attempt. Likewise,
        // an abort-reject edge resolves the whole attempt and can overlap the terminal edge it
        // clears. The ordinary AstAssert result handles the first failure; the action handler
        // below replays count-1 additional evaluations.
        if (needThreadFailCount && !negated && sigs.requiredStepRejectp && !sigs.throughoutRejectp
            && sigs.rejectBasep && matchCondp
            && !assertp->propp()->exists([](const AstAbortOn*) { return true; })) {
            AstNodeExpr* const terminalRejectp
                = new AstLogAnd{flp, sigs.rejectBasep->cloneTreePure(false),
                                new AstLogNot{flp, sampled(matchCondp->cloneTreePure(false))}};
            sigs.threadFailCountp
                = addThreadFailCountp(flp, sigs.threadFailCountp,
                                      new AstExtend{flp, terminalRejectp, m_u32DTypep->width()});
        }

        // Bounded s_always end-of-simulation liveness needs assertion-attempt multiplicity,
        // not an OR of NFA states. Track starts and completed/rejected attempts once at the
        // property boundary; this also deduplicates parallel NFA branches belonging to the same
        // attempt. At EOS, execute the user's failure action once for every unfinished attempt.
        if (startStrongAttemptp) {
            AstVar* const activeCountp
                = new AstVar{flp, VVarType::MODULETEMP, baseName + "__strongActive", m_u32DTypep};
            activeCountp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(activeCountp);

            AstNodeExpr* startp = startStrongAttemptp;
            if (disableExprp) {
                startp = new AstLogAnd{flp, startp,
                                       new AstLogNot{flp, disableExprp->cloneTreePure(false)}};
            }
            // One successful terminal and one rejected older attempt can occur on the same
            // tick.  Preserve that multiplicity when the failure-count machinery is present;
            // OR-folding the two outcomes would leave a phantom pending attempt at EOS.
            AstNodeExpr* matchedp = sigs.terminalActivep->cloneTreePure(false);
            if (matchCondp) {
                matchedp = new AstLogAnd{flp, matchedp, sampled(matchCondp->cloneTreePure(false))};
            }
            AstNodeExpr* resolvedCountp = new AstExtend{flp, matchedp, m_u32DTypep->width()};
            if (sigs.rejectBasep && matchCondp) {
                AstNodeExpr* const terminalRejectp
                    = new AstLogAnd{flp, sigs.rejectBasep->cloneTreePure(false),
                                    new AstLogNot{flp, sampled(matchCondp->cloneTreePure(false))}};
                resolvedCountp
                    = new AstAdd{flp, resolvedCountp,
                                 new AstExtend{flp, terminalRejectp, m_u32DTypep->width()}};
            }
            if (sigs.threadFailCountp) {
                resolvedCountp
                    = new AstAdd{flp, resolvedCountp, sigs.threadFailCountp->cloneTreePure(false)};
            } else {
                AstNodeExpr* rejectedp = nullptr;
                if (sigs.requiredStepRejectp) {
                    rejectedp = sigs.requiredStepRejectp->cloneTreePure(false);
                }
                if (sigs.throughoutRejectp) {
                    rejectedp
                        = orExprs(flp, rejectedp, sigs.throughoutRejectp->cloneTreePure(false));
                }
                if (rejectedp) {
                    resolvedCountp = new AstAdd{
                        flp, resolvedCountp, new AstExtend{flp, rejectedp, m_u32DTypep->width()}};
                }
            }
            // A terminal NFA signal is a set-valued indication, not an attempt count.  In
            // particular, an unbounded-property terminal can remain asserted after the one
            // attempt it resolved has already been removed.  Saturate the count at zero so
            // such a persistent signal cannot wrap the unsigned counter and make the EOS
            // action loop effectively infinite.
            AstNodeExpr* const sump
                = new AstAdd{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                             new AstExtend{flp, startp, m_u32DTypep->width()}};
            AstNodeExpr* const nextCountp = new AstCond{
                flp,
                new AstGte{flp, sump->cloneTreePure(false), resolvedCountp->cloneTreePure(false)},
                new AstSub{flp, sump, resolvedCountp},
                newTypedConstp(flp, activeCountp->dtypep(), 0)};
            AstNode* updatep = new AstAssignDly{
                flp, new AstVarRef{flp, activeCountp, VAccess::WRITE}, nextCountp};
            AstNodeExpr* clearp = killActive(c);
            if (disableExprp) clearp = orExprs(flp, clearp, disableExprp->cloneTreePure(false));
            AstNodeExpr* abortClearp = nullptr;
            for (int i = 0; i < N; ++i) {
                if (!vtx[i]->m_strongPending || !vtx[i]->m_abortClearp) continue;
                abortClearp = orExprs(flp, abortClearp,
                                      sampled(vtx[i]->m_abortClearp->cloneTreePure(false)));
            }
            if (abortClearp) clearp = orExprs(flp, clearp, abortClearp->cloneTreePure(false));
            updatep
                = new AstIf{flp, clearp,
                            new AstAssignDly{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                                             newTypedConstp(flp, activeCountp->dtypep(), 0)},
                            updatep};
            m_modp->addStmtsp(
                new AstAlways{flp, VAlwaysKwd::ALWAYS, senTreep->cloneTree(false), updatep});

            AstNode* firep = nullptr;
            if (strongFailsp) {
                firep = strongFailsp;
            } else {
                AstDisplay* const dispp
                    = new AstDisplay{flp, VDisplayType::DT_ERROR, "", nullptr, nullptr};
                dispp->fmtp()->timeunit(m_modp->timeunit());
                firep = dispp;
                if (v3Global.opt.stopFail()) firep->addNext(new AstStop{flp, false});
            }
            AstVar* const finalCountp = new AstVar{flp, VVarType::MODULETEMP,
                                                   baseName + "__strongFinalCount", m_u32DTypep};
            finalCountp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(finalCountp);
            AstLoop* const loopp = new AstLoop{flp};
            loopp->addStmtsp(
                new AstLoopTest{flp, loopp,
                                new AstNeq{flp, new AstVarRef{flp, finalCountp, VAccess::READ},
                                           newTypedConstp(flp, finalCountp->dtypep(), 0)}});
            loopp->addStmtsp(newIfAssertFailOn(firep, assertp->directive(), assertp->userType(),
                                               assertp->assertStateVarp()));
            loopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, finalCountp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, finalCountp, VAccess::READ},
                                         newTypedConstp(flp, finalCountp->dtypep(), 1)}});
            AstNodeExpr* finalEnabledp = notKillActive(c);
            if (disableExprp) {
                finalEnabledp = new AstLogAnd{
                    flp, finalEnabledp, new AstLogNot{flp, disableExprp->cloneTreePure(false)}};
            }
            if (abortClearp) {
                finalEnabledp = new AstLogAnd{flp, finalEnabledp, new AstLogNot{flp, abortClearp}};
            }
            AstAssign* const snapshotFinalp
                = new AstAssign{flp, new AstVarRef{flp, finalCountp, VAccess::WRITE},
                                new AstVarRef{flp, activeCountp, VAccess::READ}};
            AstNode* const finalBodyp = AstNode::addNext<AstNode, AstNode>(
                snapshotFinalp, new AstIf{flp, finalEnabledp, loopp});
            m_modp->addStmtsp(new AstFinal{flp, finalBodyp});
        } else if (strongFailsp) {
            VL_DO_DANGLING(strongFailsp->deleteTree(), strongFailsp);
        }

        // s_nexttime requires a future alignment tick. If simulation ends first,
        // execute this assertion's failure action (IEEE 1800-2023 16.12.10), rather
        // than substituting the generic default action. Weak nexttime vertices are
        // deliberately not marked and therefore succeed weakly at end-of-simulation.
        AstNodeExpr* nexttimePendingp = nullptr;
        for (int i = 0; i < N; ++i) {
            if (!vtx[i]->m_strongNexttimePending) continue;
            AstNodeExpr* pendingExprp = nullptr;
            if (vtx[i]->datap()->stateVarp) {
                pendingExprp = new AstVarRef{flp, vtx[i]->datap()->stateVarp, VAccess::READ};
            } else if (vtx[i]->m_strongPendingRing) {
                pendingExprp = delayRingHasLiveBitsp(flp, vtx[i]->datap()->delayRingLiveCountVarp);
            } else {
                continue;
            }
            if (nexttimePendingp) {
                nexttimePendingp = new AstLogOr{flp, nexttimePendingp, pendingExprp};
            } else {
                nexttimePendingp = pendingExprp;
            }
        }
        if (nexttimePendingp && assertNodep) {
            AstNode* firep = nullptr;
            if (assertNodep->failsp()) {
                firep = assertNodep->failsp()->cloneTree(true);
            } else {
                AstDisplay* const dispp
                    = new AstDisplay{flp, VDisplayType::DT_ERROR, "", nullptr, nullptr};
                dispp->fmtp()->timeunit(m_modp->timeunit());
                firep = dispp;
                if (v3Global.opt.stopFail()) firep->addNext(new AstStop{flp, false});
            }
            AstNodeStmt* const controlledp = newIfAssertFailOn(
                firep, assertp->directive(), assertp->userType(), assertp->assertStateVarp());
            m_modp->addStmtsp(new AstFinal{flp, new AstIf{flp, nexttimePendingp, controlledp}});
        } else if (nexttimePendingp) {
            VL_DO_DANGLING(nexttimePendingp->deleteTree(), nexttimePendingp);
        }

        // Clear userp on every vertex before vertexData unique_ptrs are destroyed.
        for (int i = 0; i < N; ++i) vtx[i]->userp(nullptr);
        return sigs;
    }
};

}  // namespace

//######################################################################
// Top-level visitor

// Remove a nested sequence clock when it repeats the clock inherited from its context.
class SameClockNormalizer final : public VNVisitor {
    AstSenItem* m_clockp = nullptr;

    void visit(AstSClocked* nodep) override {
        if (m_clockp && m_clockp->sameTree(nodep->sensesp())) {
            AstNodeExpr* const bodyp = nodep->exprp()->unlinkFrBack();
            nodep->replaceWith(bodyp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            iterate(bodyp);
            return;
        }
        VL_RESTORER(m_clockp);
        m_clockp = nodep->sensesp();
        iterate(nodep->exprp());
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    SameClockNormalizer(AstNodeExpr* nodep, AstSenItem* clockp)
        : m_clockp{clockp} {
        iterate(nodep);
    }
};

class AssertNfaVisitor final : public VNVisitor {
    // STATE
    AstNodeModule* m_modp = nullptr;  // Current module being processed
    AstNodeFTask* m_ftaskp = nullptr;  // Current function or task
    AstNodeProcedure* m_procedurep = nullptr;  // Current initial/always procedure
    AstClocking* m_defaultClockingp = nullptr;  // Default clocking
    AstDefaultDisable* m_defaultDisablep = nullptr;  // Default disable iff
    SvaNfaLowering* m_loweringp = nullptr;  // NFA-to-hardware lowering engine
    AstSenTree* m_sampledValueClockp = nullptr;  // Inherited clock during scoped attachment
    V3UniqueNames m_propVarNames{"__Vpropvar"};  // Property-local variable names
    V3UniqueNames m_disableCntNames{"__VnfaDis"};  // Disable-iff counter names
    V3UniqueNames m_propTempNames{"__VnfaSampled"};  // Hoisted $sampled(propp) temps
    std::set<const AstProperty*> m_inliningProps;  // Recursion guard for inlineNamedProperty

    template <typename T_Node>
    void visitSampledValue(T_Node* const nodep) {
        if (m_sampledValueClockp && !nodep->sentreep()) {
            nodep->sentreep(m_sampledValueClockp->cloneTree(true));
        }
        iterateChildren(nodep);
    }

    // Wire match vertex and mid-window sources for a successful NFA build.
    static void wireMatchAndMidSources(SvaGraph& graph, const BuildResult& result, FileLine* flp) {
        graph.createMatchVertex();
        // Skip the main term Link when midSources already cover every
        // end-of-match (cover_sequence path); otherwise the per-mid extraction
        // double-counts via the merge vertex.
        if (!result.termIsMidMerge) { graph.addLink(result.termVertexp, graph.m_matchVertexp); }
        for (SvaStateVertex* srcVtxp : result.midSources) {
            AstNodeExpr* condp = nullptr;
            for (AstNodeExpr* const tc : srcVtxp->m_throughoutConds) {
                AstNodeExpr* const tcClone = tc->cloneTreePure(false);
                condp = condp ? new AstLogAnd{flp, condp, tcClone} : tcClone;
            }
            graph.addLink(srcVtxp, graph.m_matchVertexp, condp);
            srcVtxp->m_isUnbounded = true;
        }
    }

    static AstNodeExpr* getSequenceBodyExprp(const AstSequence* seqp) {
        if (seqp->untypedBodyp()) return VN_AS(seqp->untypedBodyp(), NodeExpr);
        AstNode* bodyp = seqp->stmtsp();
        while (bodyp
               && (VN_IS(bodyp, Var) || VN_IS(bodyp, InitialStaticStmt)
                   || VN_IS(bodyp, InitialAutomaticStmt))) {
            bodyp = bodyp->nextp();
        }
        return VN_CAST(bodyp, NodeExpr);
    }

    static bool sequenceNeedsDynamicAttempt(const AstSequence* seqp,
                                            std::set<const AstSequence*>& visiting) {
        if (!visiting.emplace(seqp).second) return false;
        for (AstNode* stmtp = seqp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (const AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (!varp->isIO() || varp->svaLocalFormal()) {
                    visiting.erase(seqp);
                    return true;
                }
            }
        }
        const AstNodeExpr* const bodyp = getSequenceBodyExprp(seqp);
        bool dynamic = bodyp && bodyp->exists([](const AstExprStmt*) { return true; });
        if (!dynamic && bodyp) {
            bodyp->foreach([&](const AstFuncRef* funcrefp) {
                if (dynamic) return;
                if (const AstSequence* const nestedp = VN_CAST(funcrefp->taskp(), Sequence)) {
                    dynamic = sequenceNeedsDynamicAttempt(nestedp, visiting);
                }
            });
        }
        visiting.erase(seqp);
        return dynamic;
    }

    static AstPropSpec* getPropertySpecp(const AstProperty* propp) {
        if (propp->untypedBodyp()) return VN_AS(propp->untypedBodyp(), PropSpec);
        AstNode* stmtp = propp->stmtsp();
        // V3LinkParse emits InitialStaticStmt for property-local variable
        // initialisers; the InitialAutomaticStmt variant only appears for
        // task/function-scope automatic lifetime, not properties.
        while (stmtp
               && (VN_IS(stmtp, Var) || VN_IS(stmtp, InitialStaticStmt)
                   || VN_IS(stmtp, InitialAutomaticStmt))) {  // LCOV_EXCL_LINE
            stmtp = stmtp->nextp();
        }
        return VN_CAST(stmtp, PropSpec);
    }

    static bool isFixedLinearSequence(const AstNodeExpr* nodep) {
        // Property operators are outcomes, not Boolean sequence endpoints.  They must be
        // lowered by their property-specific path before a surrounding fixed sequence is
        // constructed.
        if (VN_IS(nodep, SEventually)) return false;
        if (const AstSGotoRep* const gotop = VN_CAST(nodep, SGotoRep)) {
            return !gotop->maxCountp() && VN_IS(gotop->countp(), Const)
                   && !gotop->exprp()->isMultiCycleSva()
                   && !gotop->exprp()->exists([](const AstExprStmt*) { return true; });
        }
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return isFixedLinearSequence(exprStmtp->resultp());
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isRangeDelay()
                || delayp->isUnbounded() || !VN_IS(delayp->lhsp(), Const)) {
                return false;
            }
            return (!sexprp->preExprp() || isFixedLinearSequence(sexprp->preExprp()))
                   && isFixedLinearSequence(sexprp->exprp());
        }
        if (nodep->exists([](const AstExprStmt*) { return true; })) return false;
        return !nodep->isMultiCycleSva();
    }

    static bool isFixedPropertySequenceOperand(const AstNodeExpr* nodep) {
        if (!isFixedLinearSequence(nodep) || nodep->exists([](const AstExprStmt*) { return true; })
            || nodep->exists([](const AstSClocked*) { return true; })
            || nodep->exists([](const AstImplication*) { return true; })
            || nodep->exists([](const AstSEventually*) { return true; })
            || nodep->exists([](const AstUntil*) { return true; })
            || nodep->exists([](const AstPropAlways*) { return true; })
            || nodep->exists([](const AstPropNexttime*) { return true; })
            || nodep->exists([](const AstAbortOn*) { return true; })) {
            return false;
        }
        return true;
    }

    static bool propertyBinaryParts(const AstNodeExpr* nodep, const AstNodeExpr*& lhsp,
                                    const AstNodeExpr*& rhsp) {
        if (const AstLogOr* const orp = VN_CAST(nodep, LogOr)) {
            const AstLogNot* const notp = VN_CAST(orp->lhsp(), LogNot);
            if (!orp->fromPropertyImplies() || !notp || !notp->fromProperty()) return false;
            lhsp = notp->lhsp();
            rhsp = orp->rhsp();
            return true;
        }
        if (const AstLogEq* const eqp = VN_CAST(nodep, LogEq)) {
            if (!eqp->fromPropertyIff()) return false;
            lhsp = eqp->lhsp();
            rhsp = eqp->rhsp();
            return true;
        }
        return false;
    }

    static bool isSingleOutcomeLinearImplication(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return isFixedPropertySequenceOperand(nodep);
        return isFixedPropertySequenceOperand(implp->lhsp())
               && isSingleOutcomeLinearImplication(implp->rhsp());
    }

    static bool isProcessBoundedAlwaysConsequentSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
            || implp->lhsp()->exists([](const AstSExpr*) { return true; })
            || implp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        const AstPropAlways* const alwaysp = VN_CAST(implp->rhsp(), PropAlways);
        if (!alwaysp || !VN_IS(alwaysp->loBoundp(), Const)
            || !VN_IS(alwaysp->hiBoundp(), Const)) {
            return false;
        }
        if (isImmediatePropertyOutcomeOperand(alwaysp->propp())) return true;
        if (isFiniteSequenceDisjunctionOutcomeOperand(alwaysp->propp())
            || hasProcessLinearPropertyDisjunction(alwaysp->propp())) {
            return true;
        }
        if (finiteBoundedAlwaysAndOperand(alwaysp->propp())
            || finiteBoundedAlwaysIntersectOperand(alwaysp->propp())
            || finiteBoundedAlwaysWithinOperand(alwaysp->propp())) {
            return true;
        }
        if (isFiniteMaterializedSequenceOutcomeOperand(alwaysp->propp())) return true;
        if (!isLivenessPropertyOperand(alwaysp->propp())) return false;
        const AstNodeExpr* operandp = alwaysp->propp();
        bool negated = false;
        while (const AstLogNot* const notp = VN_CAST(operandp, LogNot)) {
            if (!notp->fromProperty()) break;
            negated = !negated;
            operandp = notp->lhsp();
        }
        bool operandEosPass = false;
        if (const AstSEventually* const eventuallyp = VN_CAST(operandp, SEventually)) {
            operandEosPass = !eventuallyp->isStrong();
        } else if (const AstUntil* const untilp = VN_CAST(operandp, Until)) {
            operandEosPass = !untilp->isStrong();
        } else {
            operandEosPass = !VN_AS(operandp, PropNexttime)->isStrong();
        }
        if (negated) operandEosPass = !operandEosPass;
        return alwaysp->isStrong() || operandEosPass;
    }

    static bool isProcessTemporalBoundedAlwaysConsequentSpec(const AstPropSpec* specp) {
        if (!isProcessBoundedAlwaysConsequentSpec(specp)) return false;
        const AstImplication* const implp = VN_AS(specp->propp(), Implication);
        const AstPropAlways* const alwaysp = VN_AS(implp->rhsp(), PropAlways);
        return !isImmediatePropertyOutcomeOperand(alwaysp->propp());
    }

    static bool isProcessNexttimeConsequentSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
            || implp->lhsp()->exists([](const AstSExpr*) { return true; })
            || implp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        const AstPropNexttime* const nextp = VN_CAST(implp->rhsp(), PropNexttime);
        return nextp && VN_IS(nextp->ticksp(), Const)
               && isImmediatePropertyOutcomeOperand(nextp->propp());
    }

    static bool isSingleOutcomePropertyOperand(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        const AstNodeExpr* lhsp = nullptr;
        const AstNodeExpr* rhsp = nullptr;
        if (propertyBinaryParts(nodep, lhsp, rhsp)) {
            return isSingleOutcomePropertyOperand(lhsp) && isSingleOutcomePropertyOperand(rhsp);
        }
        return isSingleOutcomeLinearImplication(nodep);
    }

    static bool isProcessFixedPropertyBinary(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        while (const AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
            if (!notp->fromProperty()) break;
            propertyp = notp->lhsp();
        }
        const AstNodeExpr* lhsp = nullptr;
        const AstNodeExpr* rhsp = nullptr;
        if (!propertyBinaryParts(propertyp, lhsp, rhsp)) return false;
        const bool temporal = lhsp->isMultiCycleSva() || rhsp->isMultiCycleSva()
                              || lhsp->exists([](const AstSExpr*) { return true; })
                              || rhsp->exists([](const AstSExpr*) { return true; })
                              || lhsp->exists([](const AstSGotoRep*) { return true; })
                              || rhsp->exists([](const AstSGotoRep*) { return true; })
                              || lhsp->exists([](const AstImplication*) { return true; })
                              || rhsp->exists([](const AstImplication*) { return true; });
        return temporal && isSingleOutcomePropertyOperand(lhsp)
               && isSingleOutcomePropertyOperand(rhsp);
    }

    static bool isImmediatePropertyOutcomeOperand(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        return isFixedPropertySequenceOperand(nodep) && !nodep->isMultiCycleSva()
               && !nodep->exists([](const AstSExpr*) { return true; });
    }

    static bool isLivenessPropertyOperand(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        if (const AstSEventually* const eventuallyp = VN_CAST(nodep, SEventually)) {
            return eventuallyp->exprp()->isPure()
                   && !eventuallyp->exprp()->exists([](const AstExprStmt*) { return true; })
                   && !eventuallyp->exprp()->exists([](const AstSEventually*) { return true; })
                   && !eventuallyp->exprp()->exists([](const AstUntil*) { return true; });
        }
        if (const AstUntil* const untilp = VN_CAST(nodep, Until)) {
            return !untilp->lhsp()->isMultiCycleSva() && !untilp->rhsp()->isMultiCycleSva()
                   && untilp->lhsp()->isPure() && untilp->rhsp()->isPure()
                   && !untilp->exists([](const AstExprStmt*) { return true; })
                   && !untilp->exists([](const AstSEventually*) { return true; });
        }
        if (const AstPropNexttime* const nextp = VN_CAST(nodep, PropNexttime)) {
            return VN_IS(nextp->ticksp(), Const)
                   && isImmediatePropertyOutcomeOperand(nextp->propp());
        }
        return false;
    }

    static bool livenessPropertyBinaryParts(const AstNodeExpr* nodep, const AstNodeExpr*& lhsp,
                                            const AstNodeExpr*& rhsp) {
        if (propertyBinaryParts(nodep, lhsp, rhsp)) return true;
        if (const AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (andp->propertyControl()) return false;
            lhsp = andp->lhsp();
            rhsp = andp->rhsp();
            return true;
        }
        if (const AstSOr* const orp = VN_CAST(nodep, SOr)) {
            lhsp = orp->lhsp();
            rhsp = orp->rhsp();
            return true;
        }
        return false;
    }

    static bool isLivenessPropertyTreeOperand(const AstNodeExpr* nodep, bool& hasLiveness) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        if (isLivenessPropertyOperand(nodep)) {
            hasLiveness = true;
            return true;
        }
        if (isImmediatePropertyOutcomeOperand(nodep)) return true;
        const AstNodeExpr* lhsp = nullptr;
        const AstNodeExpr* rhsp = nullptr;
        if (!livenessPropertyBinaryParts(nodep, lhsp, rhsp)) return false;
        return isLivenessPropertyTreeOperand(lhsp, hasLiveness)
               && isLivenessPropertyTreeOperand(rhsp, hasLiveness);
    }

    static bool isProcessLivenessPropertyBinary(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        while (const AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
            if (!notp->fromProperty()) break;
            propertyp = notp->lhsp();
        }
        const AstNodeExpr* lhsp = nullptr;
        const AstNodeExpr* rhsp = nullptr;
        if (!livenessPropertyBinaryParts(propertyp, lhsp, rhsp)) return false;
        bool hasLiveness = false;
        return isLivenessPropertyTreeOperand(propertyp, hasLiveness) && hasLiveness;
    }

    static bool isProcessLivenessPropertyBinaryConsequent(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
            || implp->lhsp()->exists([](const AstSExpr*) { return true; })
            || implp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        const AstNodeExpr* propertyp = implp->rhsp();
        while (const AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
            if (!notp->fromProperty()) break;
            propertyp = notp->lhsp();
        }
        const AstNodeExpr* lhsp = nullptr;
        const AstNodeExpr* rhsp = nullptr;
        if (!livenessPropertyBinaryParts(propertyp, lhsp, rhsp)) return false;
        bool hasLiveness = false;
        return isLivenessPropertyTreeOperand(propertyp, hasLiveness) && hasLiveness;
    }

    // Mirror V3AssertPre's bounded endpoint-path count closely enough to decide ownership before
    // the static NFA mutates the assertion.  A finite top-level sequence with more than one path
    // needs one process attempt with an existential outcome, not an OR-reduced set of NFA reject
    // states.  The process pass performs the actual expansion and limit diagnostic.
    static bool finiteSequenceExpansionCount(const AstNodeExpr* nodep, size_t limit,
                                             size_t& count) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return finiteSequenceExpansionCount(exprStmtp->resultp(), limit, count);
        }
        if (const AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            return !throughoutp->lhsp()->isMultiCycleSva()
                   && !throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })
                   && finiteSequenceExpansionCount(throughoutp->rhsp(), limit, count);
        }
        if (VN_IS(nodep, SClocked) || VN_IS(nodep, SGotoRep)) return false;
        if (const AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            if (repp->unbounded() || !VN_IS(repp->countp(), Const)
                || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
                return false;
            }
            const uint64_t minCount = VN_AS(repp->countp(), Const)->toUQuad();
            const uint64_t maxCount
                = repp->maxCountp() ? VN_AS(repp->maxCountp(), Const)->toUQuad() : minCount;
            if (!minCount || maxCount < minCount || maxCount > limit) return false;
            size_t operandCount = 0;
            if (!finiteSequenceExpansionCount(repp->exprp(), limit, operandCount)) return false;
            size_t pathsAtCount = 1;
            size_t total = 0;
            size_t expandedSites = 0;
            for (uint64_t repetition = 1; repetition <= maxCount; ++repetition) {
                if (pathsAtCount > limit / operandCount) return false;
                pathsAtCount *= operandCount;
                if (repetition >= minCount) {
                    if (total > limit - pathsAtCount) return false;
                    total += pathsAtCount;
                    if (pathsAtCount > limit / repetition
                        || expandedSites
                               > limit - pathsAtCount * static_cast<size_t>(repetition)) {
                        return false;
                    }
                    expandedSites += pathsAtCount * static_cast<size_t>(repetition);
                }
            }
            count = total;
            return true;
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
                || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
                return false;
            }
            size_t preCount = 1;
            size_t endpointCount = 1;
            if (sexprp->preExprp()
                && !finiteSequenceExpansionCount(sexprp->preExprp(), limit, preCount)) {
                return false;
            }
            if (!finiteSequenceExpansionCount(sexprp->exprp(), limit, endpointCount)) {
                return false;
            }
            const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t hi
                = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad() : lo;
            if (hi < lo || hi > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
                return false;
            }
            const uint64_t width = hi - lo + 1;
            if (preCount > limit || endpointCount > limit || width > limit
                || preCount > limit / endpointCount || preCount * endpointCount > limit / width) {
                return false;
            }
            count = preCount * endpointCount * static_cast<size_t>(width);
            return true;
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        count = 1;
        return true;
    }

    // Mirror V3AssertPre's recursive endpoint-plan count so the NFA yields an entire finite
    // and/intersect tree before it promotes locals or merges endpoint multiplicity.
    static bool finiteParallelExpansionCount(const AstNodeExpr* nodep, size_t limit,
                                             size_t& count) {
        const AstNodeExpr* leftp = nullptr;
        const AstNodeExpr* rightp = nullptr;
        if (const AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (andp->propertyControl()) return false;
            leftp = andp->lhsp();
            rightp = andp->rhsp();
        } else if (const AstSIntersect* const intersectp = VN_CAST(nodep, SIntersect)) {
            leftp = intersectp->lhsp();
            rightp = intersectp->rhsp();
        } else {
            return finiteSequenceExpansionCount(nodep, limit, count);
        }
        size_t leftCount = 0;
        size_t rightCount = 0;
        if (!finiteParallelExpansionCount(leftp, limit, leftCount)
            || !finiteParallelExpansionCount(rightp, limit, rightCount) || !rightCount
            || leftCount > limit / rightCount) {
            return false;
        }
        count = leftCount * rightCount;
        return true;
    }

    // Mirror the process lowerer's endpoint multiset. Duplicate offsets represent distinct
    // finite-range/repetition paths and must contribute separately to a within expansion.
    static bool finiteSequenceEndOffsets(const AstNodeExpr* nodep, size_t limit,
                                         std::vector<int>& offsets) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return finiteSequenceEndOffsets(exprStmtp->resultp(), limit, offsets);
        }
        if (VN_IS(nodep, SClocked) || VN_IS(nodep, SGotoRep)) return false;
        if (const AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            if (repp->unbounded() || !VN_IS(repp->countp(), Const)
                || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
                return false;
            }
            const uint64_t minCount = VN_AS(repp->countp(), Const)->toUQuad();
            const uint64_t maxCount
                = repp->maxCountp() ? VN_AS(repp->maxCountp(), Const)->toUQuad() : minCount;
            if (!minCount || maxCount < minCount || maxCount > limit) return false;
            std::vector<int> operandOffsets;
            if (!finiteSequenceEndOffsets(repp->exprp(), limit, operandOffsets)) return false;
            std::vector<int> atCount{0};
            for (uint64_t repetition = 1; repetition <= maxCount; ++repetition) {
                std::vector<int> next;
                for (const int prefixOffset : atCount) {
                    for (const int operandOffset : operandOffsets) {
                        const int64_t offset = static_cast<int64_t>(prefixOffset)
                                               + (repetition == 1 ? 0 : 1) + operandOffset;
                        if (offset > std::numeric_limits<int>::max() || next.size() >= limit) {
                            return false;
                        }
                        next.push_back(static_cast<int>(offset));
                    }
                }
                atCount = std::move(next);
                if (repetition >= minCount) {
                    if (offsets.size() > limit - atCount.size()) return false;
                    offsets.insert(offsets.end(), atCount.begin(), atCount.end());
                }
            }
            return true;
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
                || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
                return false;
            }
            std::vector<int> prefixOffsets{0};
            std::vector<int> endpointOffsets;
            if (sexprp->preExprp()) {
                prefixOffsets.clear();
                if (!finiteSequenceEndOffsets(sexprp->preExprp(), limit, prefixOffsets)) {
                    return false;
                }
            }
            if (!finiteSequenceEndOffsets(sexprp->exprp(), limit, endpointOffsets)) return false;
            const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t hi
                = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad() : lo;
            if (hi < lo || hi > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
                return false;
            }
            for (const int prefixOffset : prefixOffsets) {
                for (const int endpointOffset : endpointOffsets) {
                    for (uint64_t delay = lo; delay <= hi; ++delay) {
                        const int64_t offset = static_cast<int64_t>(prefixOffset) + endpointOffset
                                               + static_cast<int64_t>(delay);
                        if (offset > std::numeric_limits<int>::max() || offsets.size() >= limit) {
                            return false;
                        }
                        offsets.push_back(static_cast<int>(offset));
                    }
                }
            }
            return true;
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        if (offsets.size() >= limit) return false;
        offsets.push_back(0);
        return true;
    }

    static void warnProcessNeverMatchIntersects(AstNodeExpr* nodep) {
        const int configuredLimit = v3Global.opt.assertUnrollLimit();
        const size_t limit = configuredLimit < 0 ? std::numeric_limits<size_t>::max()
                                                 : static_cast<size_t>(configuredLimit);
        nodep->foreach([limit](AstSIntersect* intersectp) {
            std::vector<int> leftOffsets;
            std::vector<int> rightOffsets;
            if (!finiteSequenceEndOffsets(intersectp->lhsp(), limit, leftOffsets)
                || !finiteSequenceEndOffsets(intersectp->rhsp(), limit, rightOffsets)) {
                return;
            }
            std::set<int> rightSet{rightOffsets.begin(), rightOffsets.end()};
            for (const int offset : leftOffsets) {
                if (rightSet.count(offset)) return;
            }
            intersectp->v3warn(
                NEVERMATCH,
                "Sequence can never match because intersect operands have no common length.");
        });
    }

    static bool isFiniteExpandedSequenceOutcomeOperand(const AstNodeExpr* const sequencep) {
        if (!sequencep || VN_IS(sequencep, Implication) || VN_IS(sequencep, SOr)) return false;
        size_t count = 0;
        return finiteSequenceExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    static bool isFiniteMaterializedSequenceOutcomeOperand(
        const AstNodeExpr* const sequencep) {
        if (!sequencep || VN_IS(sequencep, Implication) || VN_IS(sequencep, SOr)
            || isFixedPropertySequenceOperand(sequencep)) {
            return false;
        }
        size_t count = 0;
        return finiteSequenceExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count >= 1;
    }

    static bool finiteSequenceDisjunctionExpansionCount(const AstNodeExpr* const sequencep,
                                                        size_t limit, size_t& count) {
        if (const AstSOr* const orp = VN_CAST(sequencep, SOr)) {
            size_t leftCount = 0;
            size_t rightCount = 0;
            if (!finiteSequenceDisjunctionExpansionCount(orp->lhsp(), limit, leftCount)
                || !finiteSequenceDisjunctionExpansionCount(orp->rhsp(), limit, rightCount)
                || leftCount > limit || rightCount > limit - leftCount) {
                return false;
            }
            count = leftCount + rightCount;
            return true;
        }
        return finiteSequenceExpansionCount(sequencep, limit, count);
    }

    static bool isFiniteSequenceDisjunctionOutcomeOperand(const AstNodeExpr* const sequencep) {
        const AstNodeExpr* disjunctionp = sequencep;
        if (const AstImplication* const implp = VN_CAST(sequencep, Implication)) {
            const AstExprStmt* const holderp = VN_CAST(implp->lhsp(), ExprStmt);
            const AstNodeExpr* const antecedentp
                = holderp ? holderp->resultp() : implp->lhsp();
            if (implp->isFollowedBy() || antecedentp->isMultiCycleSva()
                || antecedentp->exists([](const AstExprStmt*) { return true; })
                || antecedentp->exists([](const AstSClocked*) { return true; })) {
                return false;
            }
            disjunctionp = implp->rhsp();
        }
        if (!VN_IS(disjunctionp, SOr)) return false;
        size_t count = 0;
        return finiteSequenceDisjunctionExpansionCount(
                   disjunctionp, std::numeric_limits<size_t>::max(), count)
               && count >= 2;
    }

    static bool isProcessExpandedSequencePropertySpec(const AstPropSpec* specp) {
        const AstNodeExpr* const sequencep = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return isFiniteExpandedSequenceOutcomeOperand(sequencep);
    }

    static bool isDirectRangedLinearSequence(const AstNodeExpr* nodep) {
        if (const AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return isDirectRangedLinearSequence(clockedp->exprp());
        }
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        return delayp && delayp->isCycleDelay() && delayp->isRangeDelay()
               && VN_IS(delayp->lhsp(), Const) && !delayp->isUnbounded()
               && VN_IS(delayp->rhsp(), Const)
               && !nodep->exists([](const AstExprStmt*) { return true; })
               && !sexprp->exists([](const AstSClocked*) { return true; })
               && (!sexprp->preExprp() || !sexprp->preExprp()->isMultiCycleSva())
               && !sexprp->exprp()->isMultiCycleSva();
    }

    static bool isProcessMatchExpandedRangePropertySpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || !VN_IS(implp->lhsp(), ExprStmt)) return false;
        const AstNodeExpr* const consequentp = implp->rhsp();
        if (!consequentp->exists([](const AstDelay* delayp) {
                return delayp->isCycleDelay() && delayp->isRangeDelay();
            })
            || isDirectRangedLinearSequence(consequentp)) {
            return false;
        }
        size_t count = 0;
        return finiteSequenceExpansionCount(
                   consequentp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    static bool isProcessMaterializedThroughoutSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())
            || !implp->rhsp()->exists([](const AstSThroughout*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteSequenceExpansionCount(
                   implp->rhsp(), static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count >= 1;
    }

    // Keep throughout over an exact goto repetition on the process path. Independent roots may
    // wait in the same NFA state for one occurrence; a set-valued state bit would merge them and
    // lose pass/fail action multiplicity.
    static bool isProcessThroughoutGotoSpec(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (implp) {
            if (implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) return false;
            propertyp = implp->rhsp();
        }
        const AstSThroughout* const throughoutp = VN_CAST(propertyp, SThroughout);
        const AstSGotoRep* const gotop
            = throughoutp ? VN_CAST(throughoutp->rhsp(), SGotoRep) : nullptr;
        const AstConst* const countp = gotop ? VN_CAST(gotop->countp(), Const) : nullptr;
        return gotop && !gotop->maxCountp() && countp && !countp->isZero()
               && !throughoutp->lhsp()->isMultiCycleSva()
               && !throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })
               && !gotop->exprp()->isMultiCycleSva()
               && !gotop->exprp()->exists([](const AstSClocked*) { return true; });
    }

    static bool isFiniteMultiCycleRepetition(const AstSConsRep* repp, size_t limit) {
        if (!repp || repp->unbounded() || !VN_IS(repp->countp(), Const)
            || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))
            || !repp->exprp()->isMultiCycleSva()) {
            return false;
        }
        size_t count = 0;
        return finiteSequenceExpansionCount(repp, limit, count) && count >= 1;
    }

    static bool isProcessFiniteMultiCycleRepetitionExpr(const AstNodeExpr* propertyp) {
        if (!propertyp) return false;
        const size_t limit = static_cast<size_t>(v3Global.opt.assertUnrollLimit());
        if (const AstSConsRep* const repp = VN_CAST(propertyp, SConsRep)) {
            return isFiniteMultiCycleRepetition(repp, limit);
        }
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return false;
        if (const AstSConsRep* const repp = VN_CAST(implp->lhsp(), SConsRep)) {
            if (isPlainFixedSequence(implp->rhsp()) && isFiniteMultiCycleRepetition(repp, limit)) {
                return true;
            }
        }
        if (const AstSConsRep* const repp = VN_CAST(implp->rhsp(), SConsRep)) {
            if (!implp->isFollowedBy() && isPlainFixedSequence(implp->lhsp())
                && isFiniteMultiCycleRepetition(repp, limit)) {
                return true;
            }
        }
        // A fixed-linear outer implication may lead to a followed-by whose antecedent repeats a
        // multi-cycle sequence.  The outer guard does not change ownership: the repeated
        // antecedent still needs the process endpoint producer, and the set-valued NFA must not
        // consume it before V3AssertPre sees the complete continuation tree.
        if (!implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())) {
            return isProcessFiniteMultiCycleRepetitionExpr(implp->rhsp());
        }
        return false;
    }

    static bool isProcessFiniteMultiCycleRepetitionSpec(const AstPropSpec* specp) {
        return specp && isProcessFiniteMultiCycleRepetitionExpr(VN_CAST(specp->propp(), NodeExpr));
    }

    // Mirror V3AssertPre's finite expanded followed-by ownership.  Keep the complete tree out
    // of the static NFA so consecutive-repetition suffixes and variable-length throughout
    // antecedents retain endpoint multiplicity and each starts a distinct consequent.
    static bool isProcessFiniteExpandedFollowedByExpr(const AstNodeExpr* propertyp) {
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return false;
        if (implp->isFollowedBy()) {
            if (!isFixedLinearSequence(implp->rhsp()) || VN_IS(implp->lhsp(), SConsRep)) {
                return false;
            }
            size_t count = 0;
            if (!finiteSequenceExpansionCount(implp->lhsp(), std::numeric_limits<size_t>::max(),
                                              count)) {
                return false;
            }
            return implp->lhsp()->exists([](const AstSConsRep*) {
                return true;
            }) || (implp->lhsp()->exists([](const AstSThroughout*) { return true; }) && count > 1);
        }
        return isFixedLinearSequence(implp->lhsp())
               && isProcessFiniteExpandedFollowedByExpr(implp->rhsp());
    }

    static bool isProcessFiniteExpandedFollowedBySpec(const AstPropSpec* specp) {
        return specp && isProcessFiniteExpandedFollowedByExpr(VN_CAST(specp->propp(), NodeExpr));
    }

    static bool isProcessAbortSpec(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        while (const AstLogNot* const notp = VN_CAST(propertyp, LogNot)) propertyp = notp->lhsp();
        const auto processAbortBody = [](const AstNodeExpr* const bodyp) {
            if (!bodyp) return false;
            if (isProcessFiniteMultiCycleRepetitionExpr(bodyp)) return true;
            const AstImplication* const implp = VN_CAST(bodyp, Implication);
            if (implp) {
                return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
                       && isFixedLinearSequence(implp->rhsp());
            }
            return isFixedLinearSequence(bodyp);
        };
        if (const AstAbortOn* const abortp = VN_CAST(propertyp, AbortOn)) {
            return processAbortBody(abortp->propp());
        }
        const AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        const AstAbortOn* const abortp
            = implicationp ? VN_CAST(implicationp->rhsp(), AbortOn) : nullptr;
        return abortp && isFixedLinearSequence(implicationp->lhsp())
               && processAbortBody(abortp->propp());
    }

    // Mirror the process ownership test in V3AssertPre.  The static NFA cannot preserve the
    // identity, payload, or multiplicity of an unbounded stream of multi-cycle endpoints, so
    // leave these assertions untouched for the runtime endpoint producer.
    static bool isUnboundedMultiCycleRepetition(const AstSConsRep* repp) {
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        return repp && repp->unbounded() && !repp->maxCountp() && countp && !countp->isZero()
               && repp->exprp()->isMultiCycleSva() && isFixedLinearSequence(repp->exprp())
               && !repp->exprp()->exists([](const AstSClocked*) { return true; });
    }

    static bool isProcessUnboundedMultiCycleRepetitionSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!propertyp) return false;
        if (const AstSConsRep* const repp = VN_CAST(propertyp, SConsRep)) {
            return isUnboundedMultiCycleRepetition(repp);
        }
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return false;
        if (const AstSConsRep* const repp = VN_CAST(implp->lhsp(), SConsRep)) {
            if (isFixedLinearSequence(implp->rhsp()) && isUnboundedMultiCycleRepetition(repp)) {
                return true;
            }
        }
        if (const AstSConsRep* const repp = VN_CAST(implp->rhsp(), SConsRep)) {
            if (isFixedLinearSequence(implp->lhsp()) && isUnboundedMultiCycleRepetition(repp)) {
                return true;
            }
        }
        return false;
    }

    // Mirror V3AssertPre's queue-backed all-endpoint producer ownership.  A finite
    // variable-endpoint operand repeated with an unbounded upper count creates duplicate live
    // tokens that the set-valued NFA must not merge.
    static bool isUnboundedBranchingMultiCycleRepetition(const AstSConsRep* repp) {
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        if (!repp || !repp->unbounded() || repp->maxCountp() || !countp || countp->isZero()
            || !repp->exprp()->isMultiCycleSva()
            || repp->exprp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteSequenceExpansionCount(
                   repp->exprp(), static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    static bool isBranchingRepetitionConsequence(const AstNodeExpr* consequencep) {
        size_t count = 0;
        return (finiteSequenceExpansionCount(
                    consequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
                && count >= 1)
               || isFiniteAndSequenceWithinLimit(VN_CAST(consequencep, SAnd))
               || isFiniteIntersectSequenceWithinLimit(VN_CAST(consequencep, SIntersect))
               || isFiniteWithinSequenceWithinLimit(VN_CAST(consequencep, SWithin));
    }

    static bool isProcessUnboundedBranchingMultiCycleRepetitionSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!propertyp) return false;
        if (const AstSConsRep* const repp = VN_CAST(propertyp, SConsRep)) {
            return isUnboundedBranchingMultiCycleRepetition(repp);
        }
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return false;
        const AstSConsRep* const repp = VN_CAST(implp->lhsp(), SConsRep);
        return repp && isBranchingRepetitionConsequence(implp->rhsp())
               && isUnboundedBranchingMultiCycleRepetition(repp);
    }

    // Direct properties and ordinary implication consequents consume the earliest endpoint of
    // [*M:$].  When the repeated multi-cycle operand has a finite endpoint range, V3AssertPre
    // expands only the exact-M paths and resolves the existential consumer there.  A cover
    // sequence is excluded by the caller because it must retain all later endpoints.
    static bool isProcessUnboundedRepeatedRangePropertySpec(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        const AstSConsRep* const repp = VN_CAST(implp ? implp->rhsp() : propertyp, SConsRep);
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        if (!repp || !repp->unbounded() || repp->maxCountp() || !countp || countp->isZero()
            || (implp && implp->isFollowedBy()) || (implp && !isFixedLinearSequence(implp->lhsp()))
            || !repp->exprp()->exists([](const AstDelay* delayp) {
                   return delayp->isCycleDelay() && delayp->isRangeDelay()
                          && !delayp->isUnbounded();
               })) {
            return false;
        }
        const size_t limit = static_cast<size_t>(v3Global.opt.assertUnrollLimit());
        size_t operandCount = 0;
        if (!finiteSequenceExpansionCount(repp->exprp(), limit, operandCount)) return false;
        const uint64_t repetitions = countp->toUQuad();
        if (repetitions > limit) return false;
        size_t paths = 1;
        for (uint64_t repetition = 0; repetition < repetitions; ++repetition) {
            if (paths > limit / operandCount) return false;
            paths *= operandCount;
        }
        return paths <= limit / static_cast<size_t>(repetitions);
    }

    static bool finiteMultiCycleRepetitionExceedsLimit(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        const AstSConsRep* repp = VN_CAST(propertyp, SConsRep);
        if (!repp && implp) {
            if (const AstSConsRep* const lhsRepp = VN_CAST(implp->lhsp(), SConsRep)) {
                if (isPlainFixedSequence(implp->rhsp())) repp = lhsRepp;
            }
            if (!repp) {
                if (const AstSConsRep* const rhsRepp = VN_CAST(implp->rhsp(), SConsRep)) {
                    if (!implp->isFollowedBy() && isPlainFixedSequence(implp->lhsp())) {
                        repp = rhsRepp;
                    }
                }
            }
        }
        if (!repp || !repp->exprp()->isMultiCycleSva() || repp->unbounded()
            || !VN_IS(repp->countp(), Const)
            || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
            return false;
        }
        size_t count = 0;
        return finiteSequenceExpansionCount(repp, std::numeric_limits<size_t>::max(), count)
               && !finiteSequenceExpansionCount(
                   repp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count);
    }
    static bool hasSequenceMatchItems(const AstNodeExpr* nodep) {
        return VN_IS(nodep, ExprStmt) || nodep->exists([](const AstExprStmt*) { return true; });
    }

    static bool hasIntersectMatchItems(const AstNode* rootp) {
        bool found = false;
        rootp->foreach([&](const AstSIntersect* intersectp) {
            if (!found && hasSequenceMatchItems(intersectp)) found = true;
        });
        return found;
    }

    static bool hasSequenceAndMatchItems(const AstNode* rootp) {
        bool found = false;
        rootp->foreach([&](const AstSAnd* andp) {
            if (!found && !andp->propertyControl() && hasSequenceMatchItems(andp)
                && !andp->exists([](const AstImplication*) { return true; })) {
                found = true;
            }
        });
        return found;
    }

    static bool isPlainFixedSequence(const AstNodeExpr* nodep) {
        // An implication is a property operator even when AstNode::isMultiCycleSva() does not
        // describe the timing in its consequent.  It must not make a surrounding property
        // `and` look like a fixed sequence conjunction owned by V3AssertPre.
        if (VN_IS(nodep, Implication)) return false;
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            return delayp && delayp->isCycleDelay() && !delayp->isRangeDelay()
                   && !delayp->isUnbounded() && VN_IS(delayp->lhsp(), Const)
                   && (!sexprp->preExprp() || isPlainFixedSequence(sexprp->preExprp()))
                   && isPlainFixedSequence(sexprp->exprp());
        }
        return !nodep->isMultiCycleSva() && !hasSequenceMatchItems(nodep)
               && !nodep->exists([](const AstSClocked*) { return true; });
    }

    static bool isPlainFiniteRangedSequence(const AstNodeExpr* nodep) {
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay() || delayp->isUnbounded()
            || !VN_IS(delayp->lhsp(), Const) || !VN_IS(delayp->rhsp(), Const)
            || hasSequenceMatchItems(nodep)
            || nodep->exists([](const AstSClocked*) { return true; })
            || (sexprp->preExprp() && sexprp->preExprp()->isMultiCycleSva())
            || sexprp->exprp()->isMultiCycleSva()) {
            return false;
        }
        const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
        const unsigned hi = VN_AS(delayp->rhsp(), Const)->toUInt();
        return hi >= lo && hi <= static_cast<unsigned>(std::numeric_limits<int>::max());
    }

    static bool isPlainFixedSequenceOrConjunction(const AstNodeExpr* nodep) {
        const AstSAnd* const andp = VN_CAST(nodep, SAnd);
        return andp && !andp->propertyControl() && isPlainFixedSequence(andp->lhsp())
                       && isPlainFixedSequence(andp->rhsp())
                   ? true
                   : isPlainFixedSequence(nodep);
    }

    static bool isProcessFixedConjunctionTree(const AstNodeExpr* nodep) {
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            return !implp->isFollowedBy() && isPlainFixedSequenceOrConjunction(implp->lhsp())
                   && isProcessFixedConjunctionTree(implp->rhsp());
        }
        return isPlainFixedSequenceOrConjunction(nodep);
    }

    static bool hasProcessFixedConjunction(const AstNode* rootp) {
        const AstPropSpec* const specp = VN_CAST(rootp, PropSpec);
        const AstNodeExpr* const exprp
            = specp ? VN_CAST(specp->propp(), NodeExpr) : VN_CAST(rootp, NodeExpr);
        return exprp && isProcessFixedConjunctionTree(exprp)
               && exprp->exists([](const AstSAnd* andp) {
                      return !andp->propertyControl() && isPlainFixedSequence(andp->lhsp())
                             && isPlainFixedSequence(andp->rhsp());
                  });
    }

    static bool hasProcessLinearPropertyConjunction(const AstNode* rootp) {
        const AstPropSpec* const specp = VN_CAST(rootp, PropSpec);
        const AstNodeExpr* const exprp
            = specp ? VN_CAST(specp->propp(), NodeExpr) : VN_CAST(rootp, NodeExpr);
        const auto isOperand = [](const auto& self, const AstNodeExpr* operandp) -> bool {
            if (const AstSAnd* const andp = VN_CAST(operandp, SAnd)) {
                return !andp->propertyControl() && self(self, andp->lhsp())
                       && self(self, andp->rhsp());
            }
            const AstImplication* const implp = VN_CAST(operandp, Implication);
            return implp && !implp->isFollowedBy() && isPlainFixedSequence(implp->lhsp())
                   && isPlainFixedSequence(implp->rhsp());
        };
        const AstSAnd* const andp = VN_CAST(exprp, SAnd);
        return andp && !andp->propertyControl() && isOperand(isOperand, andp->lhsp())
               && isOperand(isOperand, andp->rhsp());
    }

    static bool isProcessFiniteFirstMatchBranch(const AstNodeExpr* branchp) {
        if (const AstExprStmt* const holderp = VN_CAST(branchp, ExprStmt)) {
            branchp = holderp->resultp();
        }
        const AstSFirstMatch* const firstp = VN_CAST(branchp, SFirstMatch);
        if (!firstp || hasSequenceMatchItems(firstp->lhsp())
            || firstp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        return isFixedLinearSequence(firstp->lhsp())
               || isPlainFiniteRangedSequence(firstp->lhsp());
    }

    static bool hasProcessLinearPropertyDisjunction(const AstNode* rootp) {
        const AstPropSpec* const specp = VN_CAST(rootp, PropSpec);
        const AstNodeExpr* const exprp
            = specp ? VN_CAST(specp->propp(), NodeExpr) : VN_CAST(rootp, NodeExpr);
        const AstImplication* const implp = VN_CAST(exprp, Implication);
        if (implp) {
            const AstExprStmt* const antecedentItemp = VN_CAST(implp->lhsp(), ExprStmt);
            const AstNodeExpr* const antecedentCondp
                = antecedentItemp ? antecedentItemp->resultp() : implp->lhsp();
            if (implp->isFollowedBy() || !isPlainFixedSequence(antecedentCondp)) return false;
        }
        const auto isBranch = [](const auto& self, const AstNodeExpr* branchp) -> bool {
            if (const AstSOr* const orp = VN_CAST(branchp, SOr)) {
                return self(self, orp->lhsp()) && self(self, orp->rhsp());
            }
            if (isProcessFiniteFirstMatchBranch(branchp)) return true;
            return isPlainFixedSequence(branchp) || isPlainFiniteRangedSequence(branchp)
                   || (isFixedLinearSequence(branchp)
                       && !branchp->exists([](const AstSClocked*) { return true; }));
        };
        const AstSOr* const orp = VN_CAST(implp ? implp->rhsp() : exprp, SOr);
        return orp && isBranch(isBranch, orp->lhsp()) && isBranch(isBranch, orp->rhsp());
    }
    // A linear implication with sequence match items needs an executable attempt frame:
    // assignments are per-attempt payload, while subroutine calls are ordered side effects.
    // Leave these shapes for the process-based lowering in V3AssertPre. Assertions without
    // match items remain on the payload-free static NFA fast path.
    static bool isProcessMatchSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp) return false;
        if ((hasSequenceMatchItems(implp->lhsp()) || hasSequenceMatchItems(implp->rhsp()))
            && isFixedLinearSequence(implp->lhsp()) && isFixedLinearSequence(implp->rhsp())) {
            return true;
        }
        if (!VN_IS(implp->lhsp(), ExprStmt)) return false;
        if (!implp->rhsp()->isMultiCycleSva()) return true;
        const AstSExpr* const sexprp = VN_CAST(implp->rhsp(), SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
            || !VN_IS(delayp->lhsp(), Const)
            || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
            return false;
        }
        if (sexprp->preExprp() && sexprp->preExprp()->isMultiCycleSva()) return false;
        return !sexprp->exprp()->isMultiCycleSva();
    }

    static bool isProcessMatchProperty(const AstProperty* propyp) {
        return isProcessMatchSpec(getPropertySpecp(propyp));
    }

    // first_match with sequence match items needs one executable frame per attempt. The
    // match items execute only at the selected earliest endpoint, which cannot be represented
    // by a side effect inside the static, set-valued NFA.
    static bool isProcessFirstMatchSpec(const AstPropSpec* specp) {
        const AstExprStmt* const exprStmtp = specp ? VN_CAST(specp->propp(), ExprStmt) : nullptr;
        return exprStmtp && VN_IS(exprStmtp->resultp(), SFirstMatch);
    }

    static bool isProcessFirstMatchConsequentSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        const AstExprStmt* const consequentp = implp ? VN_CAST(implp->rhsp(), ExprStmt) : nullptr;
        return consequentp && VN_IS(consequentp->resultp(), SFirstMatch)
               && isFixedLinearSequence(implp->lhsp());
    }

    static bool isFiniteRangedConsequenceSequence(const AstNodeExpr* nodep) {
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        const AstExprStmt* const prefixStmtp
            = sexprp ? VN_CAST(sexprp->preExprp(), ExprStmt) : nullptr;
        const AstNodeExpr* const prefixp = prefixStmtp ? prefixStmtp->resultp()
                                                      : (sexprp ? sexprp->preExprp() : nullptr);
        const AstExprStmt* const endpointStmtp
            = sexprp ? VN_CAST(sexprp->exprp(), ExprStmt) : nullptr;
        const AstNodeExpr* const endpointp
            = endpointStmtp ? endpointStmtp->resultp() : (sexprp ? sexprp->exprp() : nullptr);
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay()
            || delayp->isUnbounded() || !VN_IS(delayp->lhsp(), Const)
            || !VN_IS(delayp->rhsp(), Const) || (prefixp && prefixp->isMultiCycleSva())
            || !endpointp || endpointp->isMultiCycleSva()
            || sexprp->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        return VN_AS(delayp->rhsp(), Const)->toUQuad()
               >= VN_AS(delayp->lhsp(), Const)->toUQuad();
    }

    static bool isProcessFirstMatchAntecedentSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        const AstExprStmt* const antecedentp = implp ? VN_CAST(implp->lhsp(), ExprStmt) : nullptr;
        const AstNodeExpr* const resultp
            = antecedentp ? antecedentp->resultp() : (implp ? implp->lhsp() : nullptr);
        return implp && !implp->isFollowedBy() && VN_IS(resultp, SFirstMatch)
               && (antecedentp || isFiniteRangedConsequenceSequence(implp->rhsp()))
               && (isFixedLinearSequence(implp->rhsp())
                   || isFiniteRangedConsequenceSequence(implp->rhsp()));
    }

    static bool isProcessFirstMatchProperty(const AstProperty* propyp) {
        return isProcessFirstMatchSpec(getPropertySpecp(propyp));
    }

    static bool isProcessFirstMatchConsequentProperty(const AstProperty* propyp) {
        return isProcessFirstMatchConsequentSpec(getPropertySpecp(propyp));
    }

    static bool isProcessFirstMatchAntecedentProperty(const AstProperty* propyp) {
        return isProcessFirstMatchAntecedentSpec(getPropertySpecp(propyp));
    }

    static std::pair<int, int> processWithinLengthRange(const AstNodeExpr* nodep) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return processWithinLengthRange(exprStmtp->resultp());
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !delayp->isUnbounded()
                    && !VN_IS(delayp->rhsp(), Const))) {
                return {-1, -1};
            }
            const bool unbounded = delayp->isUnbounded();
            const uint64_t delayLoValue = VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t delayHiValue
                = unbounded ? static_cast<uint64_t>(std::numeric_limits<int>::max())
                            : (delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad()
                                                      : delayLoValue);
            if (delayLoValue > static_cast<uint64_t>(std::numeric_limits<int>::max())
                || delayHiValue > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
                return {-1, -1};
            }
            const int delayLo = static_cast<int>(delayLoValue);
            const int delayHi = static_cast<int>(delayHiValue);
            if (delayHi < delayLo) return {-1, -1};
            std::pair<int, int> preRange{0, 0};
            if (sexprp->preExprp()) {
                preRange = processWithinLengthRange(sexprp->preExprp());
                if (preRange.first < 0) return {-1, -1};
            }
            const std::pair<int, int> bodyRange = processWithinLengthRange(sexprp->exprp());
            if (bodyRange.first < 0) return {-1, -1};
            const int variableParts = (preRange.first != preRange.second) + (delayLo != delayHi)
                                      + (bodyRange.first != bodyRange.second);
            if (variableParts > 1) return {-1, -1};
            if (unbounded) {
                if (preRange.first > std::numeric_limits<int>::max() - delayLo
                    || bodyRange.first
                           > std::numeric_limits<int>::max() - preRange.first - delayLo) {
                    return {-1, -1};
                }
                return {preRange.first + delayLo + bodyRange.first,
                        std::numeric_limits<int>::max()};
            }
            if (preRange.second > std::numeric_limits<int>::max() - delayHi
                || bodyRange.second
                       > std::numeric_limits<int>::max() - preRange.second - delayHi) {
                return {-1, -1};
            }
            return {preRange.first + delayLo + bodyRange.first,
                    preRange.second + delayHi + bodyRange.second};
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstSClocked*) { return true; })) {
            return {-1, -1};
        }
        return {0, 0};
    }

    static bool isFiniteWithinSequence(const AstSWithin* withinp) {
        if (!withinp || withinp->exists([](const AstSClocked*) { return true; })) return false;
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteSequenceEndOffsets(withinp->lhsp(), std::numeric_limits<size_t>::max(),
                                     innerOffsets)
            && finiteSequenceEndOffsets(withinp->rhsp(), std::numeric_limits<size_t>::max(),
                                        outerOffsets)) {
            return true;
        }
        const std::pair<int, int> innerRange = processWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = processWithinLengthRange(withinp->rhsp());
        return innerRange.first >= 0 && outerRange.first >= 0
               && outerRange.second != std::numeric_limits<int>::max();
    }

    static bool isFiniteWithinSequenceWithinLimit(const AstSWithin* withinp) {
        if (!isFiniteWithinSequence(withinp)) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        if (limit < 0) return true;
        const size_t unsignedLimit = static_cast<size_t>(limit);
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteSequenceEndOffsets(withinp->lhsp(), unsignedLimit, innerOffsets)
            && finiteSequenceEndOffsets(withinp->rhsp(), unsignedLimit, outerOffsets)) {
            size_t count = 0;
            for (const int outerOffset : outerOffsets) {
                for (const int innerOffset : innerOffsets) {
                    if (innerOffset > outerOffset) continue;
                    const size_t placements = static_cast<size_t>(outerOffset - innerOffset + 1);
                    if (placements > unsignedLimit || count > unsignedLimit - placements) {
                        return false;
                    }
                    count += placements;
                }
            }
            return true;
        }
        const std::pair<int, int> innerRange = processWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = processWithinLengthRange(withinp->rhsp());
        uint64_t count = 0;
        const int firstOuterLen = std::max(outerRange.first, innerRange.first);
        if (firstOuterLen > outerRange.second) return true;
        for (int outerLen = firstOuterLen;; ++outerLen) {
            const int lastInnerLen = std::min(innerRange.second, outerLen);
            for (int innerLen = innerRange.first;; ++innerLen) {
                count += static_cast<uint64_t>(outerLen - innerLen + 1);
                if (count > static_cast<uint64_t>(limit)) return false;
                if (innerLen == lastInnerLen) break;
            }
            if (outerLen == outerRange.second) break;
        }
        return true;
    }

    static const AstSWithin* finiteBoundedAlwaysWithinOperand(const AstNodeExpr* nodep) {
        const AstNodeExpr* operandp = nodep;
        if (const AstImplication* const implp = VN_CAST(operandp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            operandp = implp->rhsp();
        }
        const AstSWithin* const withinp = VN_CAST(operandp, SWithin);
        return isFiniteWithinSequence(withinp) ? withinp : nullptr;
    }

    // A finite variable-length `within` is lowered by V3AssertPre as one dynamic branch per
    // outer endpoint. Expanding every inner placement into the static NFA makes its generated
    // state equations grow exponentially and cannot preserve cover-sequence endpoint policy.
    static bool isProcessFiniteWithinSpec(const AstPropSpec* specp) {
        const AstNodeExpr* exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (const AstImplication* const implp = VN_CAST(exprp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return false;
            }
            exprp = implp->rhsp();
        }
        const AstSWithin* const withinp = VN_CAST(exprp, SWithin);
        if (!isFiniteWithinSequence(withinp)) return false;
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteSequenceEndOffsets(withinp->lhsp(), std::numeric_limits<size_t>::max(),
                                     innerOffsets)
            && finiteSequenceEndOffsets(withinp->rhsp(), std::numeric_limits<size_t>::max(),
                                        outerOffsets)) {
            return innerOffsets.size() > 1 || outerOffsets.size() > 1
                   || hasSequenceMatchItems(withinp);
        }
        const std::pair<int, int> innerRange = processWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = processWithinLengthRange(withinp->rhsp());
        return innerRange.first != innerRange.second || outerRange.first != outerRange.second
               || hasSequenceMatchItems(withinp);
    }

    static bool isProcessFiniteWithinAntecedent(const AstImplication* implp) {
        if (!implp || !isFixedLinearSequence(implp->rhsp())) return false;
        const AstSWithin* const withinp = VN_CAST(implp->lhsp(), SWithin);
        if (!withinp || withinp->exists([](const AstSClocked*) { return true; })) { return false; }
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteSequenceEndOffsets(withinp->lhsp(), std::numeric_limits<size_t>::max(),
                                     innerOffsets)
            && finiteSequenceEndOffsets(withinp->rhsp(), std::numeric_limits<size_t>::max(),
                                        outerOffsets)) {
            return innerOffsets.size() > 1 || outerOffsets.size() > 1
                   || hasSequenceMatchItems(withinp);
        }
        const std::pair<int, int> innerRange = processWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = processWithinLengthRange(withinp->rhsp());
        return innerRange.first >= 0 && outerRange.first >= 0
               && outerRange.second != std::numeric_limits<int>::max()
               && (innerRange.first != innerRange.second || outerRange.first != outerRange.second
                   || hasSequenceMatchItems(withinp));
    }

    static bool hasProcessFiniteWithinAntecedent(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (isProcessFiniteWithinAntecedent(implp)) return true;
        return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
               && hasProcessFiniteWithinAntecedent(implp->rhsp());
    }

    static bool isProcessFiniteWithinAntecedentSpec(const AstPropSpec* specp) {
        return specp && hasProcessFiniteWithinAntecedent(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isProcessFiniteWithinProperty(const AstProperty* propyp) {
        const AstPropSpec* const specp = getPropertySpecp(propyp);
        return isProcessFiniteWithinSpec(specp) || isProcessFiniteWithinAntecedentSpec(specp);
    }

    static bool isFiniteAndSequence(const AstSAnd* andp) {
        if (!andp || andp->propertyControl()
            || andp->exists([](const AstSClocked*) { return true; })
            || andp->exists([](const AstImplication*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteParallelExpansionCount(andp, std::numeric_limits<size_t>::max(), count);
    }

    static bool isFiniteAndMatchSequence(const AstSAnd* andp) {
        return isFiniteAndSequence(andp) && hasSequenceMatchItems(andp);
    }

    static bool isFiniteAndProcessSequence(const AstSAnd* andp) {
        if (!isFiniteAndSequence(andp)) return false;
        if (hasSequenceMatchItems(andp)) return true;
        size_t count = 0;
        UASSERT_OBJ(finiteParallelExpansionCount(andp, std::numeric_limits<size_t>::max(), count),
                    andp, "Unexpandable finite sequence conjunction");
        return count > 1;
    }

    static bool isFiniteAndSequenceWithinLimit(const AstSAnd* andp) {
        if (!isFiniteAndSequence(andp)) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        if (limit < 0) return true;
        const size_t unsignedLimit = static_cast<size_t>(limit);
        size_t count = 0;
        return finiteParallelExpansionCount(andp, unsignedLimit, count);
    }

    // Mirror V3AssertPre's bounded-always sequence-and ownership before the static NFA merges
    // the two operand endpoints. The process backend publishes one aggregate outcome for each
    // bounded-window child while retaining independent parallel operand state.
    static const AstSAnd* finiteBoundedAlwaysAndOperand(const AstNodeExpr* nodep) {
        const AstNodeExpr* operandp = nodep;
        if (const AstImplication* const implp = VN_CAST(operandp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            operandp = implp->rhsp();
        }
        const AstSThroughout* const throughoutp = VN_CAST(operandp, SThroughout);
        const AstSAnd* const andp
            = VN_CAST(throughoutp ? throughoutp->rhsp() : operandp, SAnd);
        return isFiniteAndSequence(andp) ? andp : nullptr;
    }

    static bool isProcessFiniteAndSpec(const AstPropSpec* specp) {
        const AstNodeExpr* exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (const AstImplication* const implp = VN_CAST(exprp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return false;
            }
            exprp = implp->rhsp();
        }
        const AstSThroughout* const throughoutp = VN_CAST(exprp, SThroughout);
        const AstSAnd* const andp = VN_CAST(throughoutp ? throughoutp->rhsp() : exprp, SAnd);
        return throughoutp ? isFiniteAndSequence(andp) : isFiniteAndProcessSequence(andp);
    }

    static bool hasProcessFiniteAndAntecedent(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (!implp->isFollowedBy() && isFixedLinearSequence(implp->rhsp())
            && isFiniteAndProcessSequence(VN_CAST(implp->lhsp(), SAnd))) {
            return true;
        }
        return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
               && hasProcessFiniteAndAntecedent(implp->rhsp());
    }

    static bool isProcessFiniteAndAntecedentSpec(const AstPropSpec* specp) {
        return specp && hasProcessFiniteAndAntecedent(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isProcessFiniteAndProperty(const AstProperty* propyp) {
        const AstPropSpec* const specp = getPropertySpecp(propyp);
        return isProcessFiniteAndSpec(specp) || isProcessFiniteAndAntecedentSpec(specp);
    }

    static bool isFiniteIntersectSequence(const AstSIntersect* intersectp) {
        if (!intersectp || intersectp->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteParallelExpansionCount(intersectp, std::numeric_limits<size_t>::max(), count);
    }

    static bool isFiniteIntersectProcessSequence(const AstSIntersect* intersectp) {
        if (!isFiniteIntersectSequence(intersectp)) return false;
        if (hasSequenceMatchItems(intersectp)) return true;
        size_t count = 0;
        UASSERT_OBJ(
            finiteParallelExpansionCount(intersectp, std::numeric_limits<size_t>::max(), count),
            intersectp, "Unexpandable finite sequence intersection");
        return count > 1;
    }

    static bool isFiniteIntersectSequenceWithinLimit(const AstSIntersect* intersectp) {
        if (!isFiniteIntersectSequence(intersectp)) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        if (limit < 0) return true;
        const size_t unsignedLimit = static_cast<size_t>(limit);
        size_t count = 0;
        return finiteParallelExpansionCount(intersectp, unsignedLimit, count);
    }

    static const AstSIntersect* finiteBoundedAlwaysIntersectOperand(const AstNodeExpr* nodep) {
        const AstNodeExpr* operandp = nodep;
        if (const AstImplication* const implp = VN_CAST(operandp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            operandp = implp->rhsp();
        }
        const AstSIntersect* const intersectp = VN_CAST(operandp, SIntersect);
        return isFiniteIntersectSequence(intersectp) ? intersectp : nullptr;
    }

    static bool isProcessFiniteIntersectSpec(const AstPropSpec* specp) {
        const AstNodeExpr* exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (const AstImplication* const implp = VN_CAST(exprp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return false;
            }
            exprp = implp->rhsp();
        }
        const AstSIntersect* const intersectp = VN_CAST(exprp, SIntersect);
        return isFiniteIntersectProcessSequence(intersectp);
    }

    static bool hasProcessFiniteIntersectAntecedent(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (!implp->isFollowedBy() && isFixedLinearSequence(implp->rhsp())) {
            const AstSIntersect* const intersectp = VN_CAST(implp->lhsp(), SIntersect);
            if (isFiniteIntersectProcessSequence(intersectp)) return true;
        }
        return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
               && hasProcessFiniteIntersectAntecedent(implp->rhsp());
    }

    static bool isProcessFiniteIntersectAntecedentSpec(const AstPropSpec* specp) {
        return specp && hasProcessFiniteIntersectAntecedent(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isProcessFiniteIntersectProperty(const AstProperty* propyp) {
        const AstPropSpec* const specp = getPropertySpecp(propyp);
        return isProcessFiniteIntersectSpec(specp)
               || isProcessFiniteIntersectAntecedentSpec(specp);
    }

    // A ranged antecedent may produce several endpoints for one attempt. Each endpoint owns a
    // separate consequent outcome, so an OR-reduced NFA result cannot preserve mixed pass/fail
    // multiplicity. The process path claims finite and unbounded linear forms.
    static bool isProcessMultiEndpointSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || !isFixedLinearSequence(implp->rhsp())) {
            return false;
        }
        const AstSExpr* const antp = VN_CAST(implp->lhsp(), SExpr);
        const AstDelay* const delayp = antp ? VN_CAST(antp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay()
            || !VN_IS(delayp->lhsp(), Const)
            || (!delayp->isUnbounded() && !VN_IS(delayp->rhsp(), Const))) {
            return false;
        }
        if (antp->preExprp() && antp->preExprp()->isMultiCycleSva()) return false;
        return !antp->exprp()->isMultiCycleSva();
    }

    static bool isProcessMultiEndpointProperty(const AstProperty* propyp) {
        return isProcessMultiEndpointSpec(getPropertySpecp(propyp));
    }

    static bool isProcessRangedFollowedBy(const AstImplication* implp) {
        if (!implp || !implp->isFollowedBy() || !isFixedLinearSequence(implp->rhsp())) {
            return false;
        }
        const AstSExpr* const antp = VN_CAST(implp->lhsp(), SExpr);
        const AstDelay* const delayp = antp ? VN_CAST(antp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay()
            || !VN_IS(delayp->lhsp(), Const)
            || (!delayp->isUnbounded() && !VN_IS(delayp->rhsp(), Const))) {
            return false;
        }
        if (antp->preExprp() && antp->preExprp()->isMultiCycleSva()) return false;
        return !antp->exprp()->isMultiCycleSva();
    }

    static bool hasProcessRangedFollowedBy(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (implp->isFollowedBy()) return isProcessRangedFollowedBy(implp);
        return isFixedLinearSequence(implp->lhsp()) && hasProcessRangedFollowedBy(implp->rhsp());
    }

    static bool isProcessRangedFollowedBySpec(const AstPropSpec* specp) {
        return specp && hasProcessRangedFollowedBy(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isProcessRangedFollowedByProperty(const AstProperty* propyp) {
        return isProcessRangedFollowedBySpec(getPropertySpecp(propyp));
    }

    static bool isProcessGotoAntecedent(const AstImplication* implp) {
        const AstSGotoRep* const gotop = implp ? VN_CAST(implp->lhsp(), SGotoRep) : nullptr;
        const AstConst* const countp = gotop ? VN_CAST(gotop->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = gotop && gotop->maxCountp() ? VN_CAST(gotop->maxCountp(), Const) : nullptr;
        const bool unbounded = gotop && VN_IS(gotop->maxCountp(), Unbounded);
        return implp && isFixedLinearSequence(implp->rhsp()) && gotop && countp
               && !countp->isZero()
               && (unbounded || !gotop->maxCountp()
                   || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !gotop->exprp()->isMultiCycleSva();
    }

    static bool isProcessGotoAntecedentSpec(const AstPropSpec* specp) {
        return isProcessGotoAntecedent(specp ? VN_CAST(specp->propp(), Implication) : nullptr);
    }

    static bool isProcessConsAntecedent(const AstImplication* implp) {
        const AstSConsRep* const repp = implp ? VN_CAST(implp->lhsp(), SConsRep) : nullptr;
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = repp && repp->maxCountp() ? VN_CAST(repp->maxCountp(), Const) : nullptr;
        const bool unbounded = repp && repp->unbounded() && !repp->maxCountp();
        return implp && isFixedLinearSequence(implp->rhsp()) && repp && countp && !countp->isZero()
               && (unbounded || !repp->maxCountp()
                   || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !repp->exprp()->isMultiCycleSva();
    }

    static bool isProcessConsAntecedentSpec(const AstPropSpec* specp) {
        return isProcessConsAntecedent(specp ? VN_CAST(specp->propp(), Implication) : nullptr);
    }

    static bool isProcessNonConsAntecedent(const AstImplication* implp) {
        const AstSNonConsRep* const repp = implp ? VN_CAST(implp->lhsp(), SNonConsRep) : nullptr;
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = repp && repp->maxCountp() ? VN_CAST(repp->maxCountp(), Const) : nullptr;
        const bool unbounded = repp && VN_IS(repp->maxCountp(), Unbounded);
        return implp && isFixedLinearSequence(implp->rhsp()) && repp && countp && !countp->isZero()
               && (unbounded || !repp->maxCountp()
                   || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !repp->exprp()->isMultiCycleSva();
    }

    static bool isProcessNonConsAntecedentSpec(const AstPropSpec* specp) {
        return isProcessNonConsAntecedent(specp ? VN_CAST(specp->propp(), Implication) : nullptr);
    }

    static bool hasProcessOccurrenceFollowedBy(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (implp->isFollowedBy()) {
            return isProcessConsAntecedent(implp) || isProcessGotoAntecedent(implp)
                   || isProcessNonConsAntecedent(implp);
        }
        return isFixedLinearSequence(implp->lhsp())
               && hasProcessOccurrenceFollowedBy(implp->rhsp());
    }

    static bool isProcessOccurrenceFollowedBySpec(const AstPropSpec* specp) {
        return specp && hasProcessOccurrenceFollowedBy(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isDirectNonConsRange(const AstNodeExpr* exprp) {
        const AstSNonConsRep* const repp = VN_CAST(exprp, SNonConsRep);
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = repp && repp->maxCountp() ? VN_CAST(repp->maxCountp(), Const) : nullptr;
        const bool unbounded = repp && VN_IS(repp->maxCountp(), Unbounded);
        return repp && countp && !countp->isZero() && repp->maxCountp()
               && (unbounded || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !repp->exprp()->isMultiCycleSva();
    }

    static bool isProcessDirectNonConsRangeSpec(const AstPropSpec* specp) {
        if (!specp) return false;
        if (isDirectNonConsRange(VN_CAST(specp->propp(), NodeExpr))) return true;
        const AstImplication* const implp = VN_CAST(specp->propp(), Implication);
        return implp && !implp->isFollowedBy() && !implp->lhsp()->isMultiCycleSva()
               && isDirectNonConsRange(implp->rhsp());
    }

    static bool isFiniteNonConsSuffix(const AstNodeExpr* exprp) {
        if (const AstSOr* const orp = VN_CAST(exprp, SOr)) {
            return isFiniteNonConsSuffix(orp->lhsp()) && isFiniteNonConsSuffix(orp->rhsp());
        }
        return isFixedLinearSequence(exprp)
               && !exprp->exists([](const AstSGotoRep*) { return true; })
               && !exprp->exists([](const AstSClocked*) { return true; });
    }

    static bool isDirectOccurrenceRangeSuffix(const AstNodeExpr* exprp) {
        const AstSExpr* const sexprp = VN_CAST(exprp, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        const AstNodeExpr* const repp = sexprp ? sexprp->preExprp() : nullptr;
        const AstSNonConsRep* const nonConsp = VN_CAST(repp, SNonConsRep);
        const AstSGotoRep* const gotop = VN_CAST(repp, SGotoRep);
        const AstNodeExpr* const countp
            = nonConsp ? nonConsp->countp() : (gotop ? gotop->countp() : nullptr);
        const AstNodeExpr* const maxCountp
            = nonConsp ? nonConsp->maxCountp() : (gotop ? gotop->maxCountp() : nullptr);
        const AstNodeExpr* const operandp
            = nonConsp ? nonConsp->exprp() : (gotop ? gotop->exprp() : nullptr);
        const AstConst* const countConstp = VN_CAST(countp, Const);
        const AstConst* const maxConstp = VN_CAST(maxCountp, Const);
        const bool validRange
            = countConstp && !countConstp->isZero()
              && (!maxCountp || VN_IS(maxCountp, Unbounded)
                  || (maxConstp && maxConstp->toUInt() >= countConstp->toUInt()));
        return repp && validRange && operandp && !operandp->isMultiCycleSva() && delayp
               && delayp->isCycleDelay() && !delayp->isUnbounded() && VN_IS(delayp->lhsp(), Const)
               && (!delayp->isRangeDelay() || VN_IS(delayp->rhsp(), Const))
               && isFiniteNonConsSuffix(sexprp->exprp());
    }

    static bool isProcessOccurrenceSuffixFollowedBy(const AstImplication* implp) {
        if (!implp) return false;
        if (implp->isFollowedBy()) {
            return isDirectOccurrenceRangeSuffix(implp->lhsp())
                   && isFixedLinearSequence(implp->rhsp());
        }
        return isFixedLinearSequence(implp->lhsp())
               && isProcessOccurrenceSuffixFollowedBy(VN_CAST(implp->rhsp(), Implication));
    }

    static bool isProcessOccurrenceSuffixFollowedBySpec(const AstPropSpec* specp) {
        return isProcessOccurrenceSuffixFollowedBy(specp ? VN_CAST(specp->propp(), Implication)
                                                         : nullptr);
    }

    static bool isProcessDirectOccurrenceRangeSuffixSpec(const AstPropSpec* specp) {
        if (!specp) return false;
        if (isDirectOccurrenceRangeSuffix(VN_CAST(specp->propp(), NodeExpr))) return true;
        const AstImplication* const implp = VN_CAST(specp->propp(), Implication);
        return implp && !implp->isFollowedBy() && !implp->lhsp()->isMultiCycleSva()
               && isDirectOccurrenceRangeSuffix(implp->rhsp());
    }

    static bool isProcessLinearOrImplication(const AstImplication* implp) {
        const AstSOr* const orp = implp ? VN_CAST(implp->lhsp(), SOr) : nullptr;
        return orp && isFixedLinearSequence(orp->lhsp()) && isFixedLinearSequence(orp->rhsp())
               && isFixedLinearSequence(implp->rhsp());
    }

    static bool hasProcessLinearOrImplication(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (isProcessLinearOrImplication(implp)) return true;
        return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
               && hasProcessLinearOrImplication(implp->rhsp());
    }

    static bool isProcessLinearOrSpec(const AstPropSpec* specp) {
        return specp && hasProcessLinearOrImplication(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isProcessLinearOrProperty(const AstProperty* propyp) {
        return isProcessLinearOrSpec(getPropertySpecp(propyp));
    }

    static bool propertyHasLocalMatchPayload(const AstProperty* propp) {
        bool hasLocal = false;
        for (AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (const AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (!varp->isIO()) hasLocal = true;
            }
        }
        const AstPropSpec* const specp = getPropertySpecp(propp);
        return hasLocal && hasSequenceMatchItems(VN_AS(specp->propp(), NodeExpr));
    }

    static bool propertyHasLocalStorage(const AstProperty* propp) {
        for (const AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            const AstVar* const varp = VN_CAST(stmtp, Var);
            if (varp && !varp->isIO()) return true;
        }
        return false;
    }

    static bool propertyHasLocalFormal(const AstProperty* propp) {
        for (const AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            const AstVar* const varp = VN_CAST(stmtp, Var);
            if (varp && varp->svaLocalFormal()) return true;
        }
        return false;
    }

    static bool assertionRefNeedsDynamicAttempt(const AstNode* rootp,
                                                std::set<const AstProperty*>& visitingProps,
                                                std::set<const AstSequence*>& visitingSeqs) {
        bool dynamic = false;
        rootp->foreach([&](const AstFuncRef* funcrefp) {
            if (dynamic) return;
            if (const AstSequence* const seqp = VN_CAST(funcrefp->taskp(), Sequence)) {
                dynamic = sequenceNeedsDynamicAttempt(seqp, visitingSeqs);
                return;
            }
            const AstProperty* const propp = VN_CAST(funcrefp->taskp(), Property);
            if (!propp || !visitingProps.emplace(propp).second) return;
            const AstPropSpec* const specp = getPropertySpecp(propp);
            dynamic
                = (specp && specp->disablep()) || propertyHasLocalFormal(propp)
                  || propertyHasLocalMatchPayload(propp)
                  || isProcessMatchSpec(specp) || isProcessFirstMatchSpec(specp)
                  || isProcessFirstMatchConsequentSpec(specp)
                  || isProcessFirstMatchAntecedentSpec(specp) || isProcessFiniteWithinSpec(specp)
                  || isProcessFiniteWithinAntecedentSpec(specp) || isProcessFiniteAndSpec(specp)
                  || isProcessFiniteAndAntecedentSpec(specp) || isProcessFiniteIntersectSpec(specp)
                  || isProcessFiniteIntersectAntecedentSpec(specp)
                  || isProcessRangedFollowedBySpec(specp)
                  || isProcessOccurrenceFollowedBySpec(specp)
                  || isProcessOccurrenceSuffixFollowedBySpec(specp)
                  || isProcessFiniteExpandedFollowedBySpec(specp)
                  || isProcessThroughoutGotoSpec(specp)
                  || (propertyHasLocalStorage(propp) && isProcessMaterializedThroughoutSpec(specp))
                  || (propertyHasLocalStorage(propp)
                      && isProcessBoundedAlwaysConsequentSpec(specp))
                  || (propertyHasLocalStorage(propp) && isProcessNexttimeConsequentSpec(specp))
                  || (propertyHasLocalStorage(propp)
                      && isProcessLivenessPropertyBinaryConsequent(specp))
                  || isProcessMultiEndpointSpec(specp) || isProcessConsAntecedentSpec(specp)
                  || isProcessGotoAntecedentSpec(specp) || isProcessNonConsAntecedentSpec(specp)
                  || isProcessDirectNonConsRangeSpec(specp)
                  || isProcessDirectOccurrenceRangeSuffixSpec(specp)
                  || isProcessLinearOrSpec(specp) || isProcessAbortSpec(specp)
                  || isProcessFiniteMultiCycleRepetitionSpec(specp)
                  || isProcessUnboundedMultiCycleRepetitionSpec(specp)
                  || isProcessUnboundedBranchingMultiCycleRepetitionSpec(specp)
                  || isProcessUnboundedRepeatedRangePropertySpec(specp)
                  || finiteMultiCycleRepetitionExceedsLimit(specp)
                  || hasProcessFixedConjunction(specp)
                  || hasProcessLinearPropertyDisjunction(specp)
                  || assertionRefNeedsDynamicAttempt(specp, visitingProps, visitingSeqs);
            visitingProps.erase(propp);
        });
        return dynamic;
    }

    static bool hasDynamicAssertionRef(const AstNode* rootp) {
        std::set<const AstProperty*> visitingProps;
        std::set<const AstSequence*> visitingSeqs;
        return assertionRefNeedsDynamicAttempt(rootp, visitingProps, visitingSeqs);
    }

    void inlineNamedProperty(AstPropSpec* outerSpecp, AstFuncRef* funcrefp,
                             const AstProperty* propyp) {
        // Generic inlining guard. Legal recursive properties are expanded by the bounded
        // recursive-property path before this routine; this catches a cycle that is not owned by
        // that path.
        if (m_inliningProps.count(propyp)) {
            funcrefp->v3error("Illegal recursive property reference");  // LCOV_EXCL_LINE
            return;  // LCOV_EXCL_LINE
        }
        m_inliningProps.insert(propyp);
        struct Guard final {
            std::set<const AstProperty*>& setr;
            const AstProperty* keyp;
            ~Guard() { setr.erase(keyp); }
        } guard{m_inliningProps, propyp};
        AstPropSpec* propSpecp = getPropertySpecp(propyp);
        UASSERT_OBJ(propSpecp, funcrefp, "Property has no body PropSpec");
        propSpecp = propSpecp->cloneTree(false);

        const V3TaskConnects tconnects = V3Task::taskConnects(funcrefp, propyp->stmtsp());
        std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
        for (const auto& tconnect : tconnects) {
            portMap[tconnect.first] = tconnect.second->exprp();
        }

        // Promote property-local variables to module-level temps (IEEE 16.10).
        std::unordered_map<const AstVar*, AstVar*> localVarMap;
        for (AstNode* stmtp = propyp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (!varp->isIO()) {
                    const string newName = m_propVarNames.get(varp);
                    AstVar* const newVarp = new AstVar{varp->fileline(), VVarType::MODULETEMP,
                                                       newName, varp->dtypep()};
                    newVarp->lifetime(VLifetime::STATIC_EXPLICIT);
                    m_modp->addStmtsp(newVarp);
                    localVarMap[varp] = newVarp;
                }
            }
        }

        propSpecp->foreach([&](AstVarRef* refp) {
            const auto portIt = portMap.find(refp->varp());
            if (portIt != portMap.end()) {
                refp->replaceWith(portIt->second->cloneTree(false));
                VL_DO_DANGLING(pushDeletep(refp), refp);
                return;
            }
            const auto localIt = localVarMap.find(refp->varp());
            if (localIt != localVarMap.end()) refp->varp(localIt->second);
        });  // LCOV_EXCL_LINE -- gcov attributes lambda's implicit return to `})`

        // Resolve width-dependent operators that V3Width deliberately left deferred while they
        // referenced an untyped formal.  At this point every formal has its call-site actual, so
        // queries such as `$bits(formal)` have an unambiguous type.
        propSpecp = VN_AS(
            V3Width::widthParamsLateEdit(propSpecp, /*suppressWarnings=*/!propyp->untypedBodyp()),
            PropSpec);

        for (const auto& tconnect : tconnects) {
            pushDeletep(tconnect.second->exprp()->unlinkFrBack());
        }

        // Merge disable iff (IEEE 1800-2023 16.12.1)
        if (outerSpecp->disablep() && propSpecp->disablep()) {
            outerSpecp->v3error("disable iff expression before property call "
                                "and in its body is not legal");
            pushDeletep(propSpecp->disablep()->unlinkFrBack());
        }
        if (outerSpecp->disablep()) {
            propSpecp->disablep(outerSpecp->disablep()->unlinkFrBack());
        }

        if (outerSpecp->sensesp() && propSpecp->sensesp()) {
            outerSpecp->v3warn(E_UNSUPPORTED,
                               "Unsupported: Clock event before property call and in its body");
            pushDeletep(propSpecp->sensesp()->unlinkFrBack());
        }
        if (outerSpecp->sensesp()) {
            AstSenItem* const sensesp = outerSpecp->sensesp();
            sensesp->unlinkFrBack();
            propSpecp->sensesp(sensesp);
        }

        outerSpecp->replaceWith(propSpecp);
        VL_DO_DANGLING(pushDeletep(outerSpecp), outerSpecp);
    }

    static bool canInlineNestedProperty(const AstProperty* propp,
                                        std::set<const AstProperty*>& visiting) {
        if (propp->recursive() || !visiting.emplace(propp).second) return false;
        const AstPropSpec* const specp = getPropertySpecp(propp);
        bool supported = specp && !specp->sensesp() && !specp->disablep()
                         && specp->propStrength() == VPropStrength::DEFAULT;
        for (const AstNode* stmtp = propp->stmtsp(); supported && stmtp; stmtp = stmtp->nextp()) {
            if (const AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (!varp->isIO() || varp->svaLocalFormal()) supported = false;
            }
        }
        if (supported) {
            specp->propp()->foreach([&](const AstFuncRef* refp) {
                if (!supported) return;
                if (const AstProperty* const nestedp = VN_CAST(refp->taskp(), Property)) {
                    supported = canInlineNestedProperty(nestedp, visiting);
                }
            });
        }
        visiting.erase(propp);
        return supported;
    }

    static bool canInlineNestedProperty(const AstProperty* propp) {
        std::set<const AstProperty*> visiting;
        return canInlineNestedProperty(propp, visiting);
    }

    void inlineNestedPropertyRef(AstFuncRef* funcrefp, const AstProperty* propp) {
        const AstPropSpec* const specp = getPropertySpecp(propp);
        UASSERT_OBJ(specp, funcrefp, "Property has no body PropSpec");
        AstNodeExpr* clonedp = VN_AS(specp->propp(), NodeExpr)->cloneTree(false);
        const V3TaskConnects tconnects = V3Task::taskConnects(funcrefp, propp->stmtsp());
        std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
        for (const auto& tconnect : tconnects) {
            portMap[tconnect.first] = tconnect.second->exprp();
        }
        if (AstVarRef* const rootRefp = VN_CAST(clonedp, VarRef)) {
            const auto it = portMap.find(rootRefp->varp());
            if (it != portMap.end()) {
                clonedp = it->second->cloneTree(false);
                VL_DO_DANGLING(pushDeletep(rootRefp), rootRefp);
            }
        } else {
            clonedp->foreach([&](AstVarRef* refp) {
                const auto it = portMap.find(refp->varp());
                if (it == portMap.end()) return;
                refp->replaceWith(it->second->cloneTree(false));
                VL_DO_DANGLING(pushDeletep(refp), refp);
            });
        }
        for (const auto& tconnect : tconnects) {
            pushDeletep(tconnect.second->exprp()->unlinkFrBack());
        }
        // An untyped formal is self-determined from its actual at each property instance.  The
        // declaration body intentionally retains its pre-width expression tree, so finish width
        // resolution only after the outer property's actuals have flowed through this nested
        // call too.
        clonedp = VN_AS(
            V3Width::widthParamsLateEdit(clonedp, /*suppressWarnings=*/!propp->untypedBodyp()),
            NodeExpr);
        funcrefp->replaceWith(clonedp);
        VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
    }

    void inlineAllNestedPropertyRefs(AstNode* rootp) {
        while (true) {
            AstFuncRef* nestedRefp = nullptr;
            rootp->foreach([&](AstFuncRef* refp) {
                if (nestedRefp) return;
                const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
                if (propp && canInlineNestedProperty(propp)) nestedRefp = refp;
            });
            if (!nestedRefp) return;
            inlineNestedPropertyRef(nestedRefp, VN_AS(nestedRefp->taskp(), Property));
        }
    }

    static bool hasRecursivePropertyRef(const AstNode* rootp) {
        return rootp->exists([](const AstFuncRef* refp) {
            const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
            return propp && propp->recursive();
        });
    }

    static bool hasNegatedRecursivePropertyRef(const AstNode* rootp) {
        return rootp->exists([](const AstLogNot* notp) {
            return notp->fromProperty() && hasRecursivePropertyRef(notp->lhsp());
        });
    }

    static bool recursiveCallAdvancesTime(const AstFuncRef* refp) {
        const AstNode* childp = refp;
        for (const AstNode* parentp = childp->backp(); parentp;
             childp = parentp, parentp = parentp->backp()) {
            if (const AstImplication* const implp = VN_CAST(parentp, Implication)) {
                if (implp->rhsp() == childp && !implp->isOverlapped()) return true;
            }
            if (const AstSExpr* const sexprp = VN_CAST(parentp, SExpr)) {
                if (sexprp->exprp() == childp) {
                    const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
                    const AstConst* const countp
                        = delayp ? VN_CAST(delayp->lhsp(), Const) : nullptr;
                    if (countp && !countp->isZero()) return true;
                }
            }
        }
        return false;
    }

    AstNodeExpr* simplifyRecursiveGuard(AstNodeExpr* exprp) {
        if (!VN_IS(exprp, SOr) && !VN_IS(exprp, LogOr)) return exprp;
        AstNodeBiop* const orp = VN_AS(exprp, NodeBiop);
        V3Const::constifyEdit(orp->lhsp());
        const AstConst* const guardp = VN_CAST(orp->lhsp(), Const);
        if (!guardp) return exprp;

        AstNodeExpr* const lhsp = orp->lhsp()->unlinkFrBack();
        AstNodeExpr* const rhsp = orp->rhsp()->unlinkFrBack();
        AstNodeExpr* const resultp = guardp->isZero() ? rhsp : lhsp;
        pushDeletep(guardp->isZero() ? lhsp : rhsp);
        pushDeletep(orp);
        return resultp;
    }

    AstNodeExpr* expandRecursivePropertyExpr(AstNodeExpr* exprp,
                                             std::vector<const AstProperty*>& activeProps,
                                             unsigned& expansionCount, bool& errorEmitted) {
        const auto instantiate = [&](AstFuncRef* refp, const AstProperty* propp) -> AstNodeExpr* {
            const bool recursiveInstance
                = std::find(activeProps.begin(), activeProps.end(), propp) != activeProps.end();
            if (recursiveInstance && !recursiveCallAdvancesTime(refp)) {
                refp->v3error("Recursive property instance must occur after a positive advance"
                              " in time (IEEE 1800-2023 16.12.17)");
                errorEmitted = true;
                return new AstConst{refp->fileline(), AstConst::BitFalse{}};
            }
            const AstPropSpec* const specp = getPropertySpecp(propp);
            UASSERT_OBJ(specp, refp, "Property has no body PropSpec");
            if (propp->recursive() && specp->disablep()) {
                refp->v3error("disable iff is not legal in a recursive property declaration"
                              " (IEEE 1800-2023 16.12.17)");
                errorEmitted = true;
                return new AstConst{refp->fileline(), AstConst::BitFalse{}};
            }
            if (propp->recursive() && specp->propStrength() == VPropStrength::STRONG) {
                refp->v3error("strong is not legal on an expression that instantiates a recursive"
                              " property (IEEE 1800-2023 16.12.17)");
                errorEmitted = true;
                return new AstConst{refp->fileline(), AstConst::BitFalse{}};
            }
            if (++expansionCount > 1024) {
                refp->v3warn(E_UNSUPPORTED,
                             "Unsupported: recursive property expansion exceeds 1024 instances"
                             " (IEEE 1800-2023 16.12.17)");
                errorEmitted = true;
                return new AstConst{refp->fileline(), AstConst::BitFalse{}};
            }

            AstNodeExpr* clonedp = VN_AS(specp->propp(), NodeExpr)->cloneTree(false);
            const V3TaskConnects tconnects = V3Task::taskConnects(refp, propp->stmtsp());
            std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
            for (const auto& tconnect : tconnects) {
                portMap[tconnect.first] = tconnect.second->exprp();
            }
            clonedp->foreach([&](AstVarRef* varrefp) {
                const auto it = portMap.find(varrefp->varp());
                if (it == portMap.end()) return;
                varrefp->replaceWith(it->second->cloneTree(false));
                VL_DO_DANGLING(pushDeletep(varrefp), varrefp);
            });
            for (const auto& tconnect : tconnects) {
                pushDeletep(tconnect.second->exprp()->unlinkFrBack());
            }

            clonedp = simplifyRecursiveGuard(clonedp);
            activeProps.push_back(propp);
            clonedp
                = expandRecursivePropertyExpr(clonedp, activeProps, expansionCount, errorEmitted);
            activeProps.pop_back();
            return clonedp;
        };

        if (AstFuncRef* const refp = VN_CAST(exprp, FuncRef)) {
            if (const AstProperty* const propp = VN_CAST(refp->taskp(), Property)) {
                AstNodeExpr* const replacementp = instantiate(refp, propp);
                pushDeletep(refp);
                return replacementp;
            }
        }

        while (true) {
            AstFuncRef* nestedRefp = nullptr;
            exprp->foreach([&](AstFuncRef* refp) {
                if (!nestedRefp && VN_IS(refp->taskp(), Property)) nestedRefp = refp;
            });
            if (!nestedRefp) break;
            const AstProperty* const propp = VN_AS(nestedRefp->taskp(), Property);
            AstNodeExpr* const replacementp = instantiate(nestedRefp, propp);
            nestedRefp->replaceWith(replacementp);
            VL_DO_DANGLING(pushDeletep(nestedRefp), nestedRefp);
        }
        return exprp;
    }

    bool expandRecursiveProperties(AstPropSpec* specp) {
        AstNodeExpr* exprp = VN_AS(specp->propp(), NodeExpr)->unlinkFrBack();
        std::vector<const AstProperty*> activeProps;
        unsigned expansionCount = 0;
        bool errorEmitted = false;
        if (specp->propStrength() == VPropStrength::STRONG) {
            exprp->v3error("strong is not legal on an expression that instantiates a recursive"
                           " property (IEEE 1800-2023 16.12.17)");
            errorEmitted = true;
        }
        if (hasNegatedRecursivePropertyRef(exprp)) {
            exprp->v3error("not is not legal on an expression that instantiates a recursive"
                           " property (IEEE 1800-2023 16.12.17)");
            errorEmitted = true;
        }
        exprp = expandRecursivePropertyExpr(exprp, activeProps, expansionCount, errorEmitted);
        specp->propp(exprp);
        return errorEmitted;
    }

    void inlineSequenceRef(AstFuncRef* funcrefp, AstSequence* seqp) {
        AstNodeExpr* const bodyExprp = getSequenceBodyExprp(seqp);
        UASSERT_OBJ(bodyExprp, funcrefp, "Sequence has no body expression");
        AstNodeExpr* clonedp = bodyExprp->cloneTree(false);

        const V3TaskConnects tconnects = V3Task::taskConnects(funcrefp, seqp->stmtsp());
        std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
        for (const auto& tconnect : tconnects) {
            portMap[tconnect.first] = tconnect.second->exprp();
        }
        if (AstVarRef* const rootRefp = VN_CAST(clonedp, VarRef)) {
            const auto it = portMap.find(rootRefp->varp());
            if (it != portMap.end()) {
                clonedp = it->second->cloneTree(false);
                VL_DO_DANGLING(pushDeletep(rootRefp), rootRefp);
            }
        } else {
            clonedp->foreach([&](AstVarRef* refp) {
                const auto it = portMap.find(refp->varp());
                if (it != portMap.end()) {
                    refp->replaceWith(it->second->cloneTree(false));
                    VL_DO_DANGLING(pushDeletep(refp), refp);
                }
            });
        }
        clonedp = VN_AS(
            V3Width::widthParamsLateEdit(clonedp, /*suppressWarnings=*/!seqp->untypedBodyp()),
            NodeExpr);
        for (const auto& tconnect : tconnects) {
            pushDeletep(tconnect.second->exprp()->unlinkFrBack());
        }
        funcrefp->replaceWith(clonedp);
        VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
        // Clear referenced flag so V3AssertPre cleanup does not emit
        // spurious UNSUPPORTED for sequences that were already inlined here.
        seqp->isReferenced(false);
    }

    // Must run before hasMultiCycleExpr() so NFA sees sequence bodies.
    void inlineAllSequenceRefs(AstNode* rootp) {
        bool changed = true;
        while (changed) {
            changed = false;
            rootp->foreach([&](AstFuncRef* funcrefp) {
                if (changed) return;
                if (AstSequence* const seqp = VN_CAST(funcrefp->taskp(), Sequence)) {
                    inlineSequenceRef(funcrefp, seqp);
                    changed = true;
                }
            });
        }
    }

    static bool hasMultiCycleExpr(const AstNode* nodep) {
        return nodep->exists([](const AstNode* np) {
            if (const auto* const ep = VN_CAST(np, NodeExpr)) return ep->isMultiCycleSva();
            return false;
        });
    }

    static VPropStrength effectiveAssertPropStrength(const AstPropSpec* const propSpecp) {
        if (propSpecp->propStrength() != VPropStrength::DEFAULT) return propSpecp->propStrength();
        return propSpecp->fileline()->language() <= V3LangCode::L1800_2005 ? VPropStrength::STRONG
                                                                           : VPropStrength::WEAK;
    }

    // Bare `assert property (p until q)` with boolean operands stays on
    // V3AssertPre's AstLoop lowering, which preserves per-attempt action-block
    // firings that this NFA's single-bit aggregated state cannot. Strong bare
    // forms are also lowered there. NFA still owns sequence operands and any
    // embedding inside a multi-cycle context (implication consequent, or/and
    // operands, etc.).
    static bool isBareTopLevelUntil(AstNode* propp) {
        AstNode* p = propp;
        if (AstPropSpec* const specp = VN_CAST(p, PropSpec)) p = specp->propp();
        while (AstLogNot* const notp = VN_CAST(p, LogNot)) p = notp->lhsp();
        AstUntil* const untilp = VN_CAST(p, Until);
        if (!untilp) return false;
        const auto hasSeq = [](const AstNodeExpr* ep) {
            return ep->exists([](const AstNodeExpr* np) { return np->isMultiCycleSva(); });
        };
        if (hasSeq(untilp->lhsp()) || hasSeq(untilp->rhsp())) return false;
        return true;
    }

    // A direct until consequent needs one executable frame per implication start. Multiple
    // overlapping attempts can all resolve on the same q sample, which a set-valued NFA would
    // collapse into one action firing. V3AssertPre's AstPExpr lowering preserves that
    // multiplicity and the per-attempt strong EOS outcome.
    static bool isProcessUntilConsequent(AstNode* propp) {
        if (AstPropSpec* const specp = VN_CAST(propp, PropSpec)) propp = specp->propp();
        const AstImplication* const implp = VN_CAST(propp, Implication);
        if (!implp) return false;
        const AstNodeExpr* rhsp = implp->rhsp();
        while (const AstLogNot* const notp = VN_CAST(rhsp, LogNot)) rhsp = notp->lhsp();
        return VN_IS(rhsp, Until);
    }

    // The current process lowering can own a complete property body, or the
    // consequent of a top-level implication. It cannot be embedded as a value
    // inside another property operator: AstPExpr represents asynchronous
    // pass/fail outcomes, not a one-bit expression. Reject those shapes before
    // V3AssertPre constructs an invalid nested PExpr tree.
    static bool isTopLevelProcessExpr(const AstNodeExpr* exprp) {
        const AstNode* childp = exprp;
        const AstNode* parentp = childp->backp();
        if (const AstImplication* const implp = VN_CAST(parentp, Implication)) {
            if (implp->rhsp() != childp) return false;
            childp = parentp;
            parentp = childp->backp();
        }
        return VN_IS(parentp, PropSpec);
    }

    // Unlike process-lowered properties, the NFA can compose an until operator after one or
    // more cycle-delay steps.  Accept only the right-hand sequence body of each AstSExpr, then
    // an optional top-level implication consequent.  An until in a delay's pre-expression,
    // antecedent, boolean/property operator, or control branch remains unsupported until that
    // parent has defined outcome-multiplicity semantics.
    static bool isTopLevelNfaUntilExpr(const AstUntil* untilp) {
        const AstNode* childp = untilp;
        const AstNode* parentp = childp->backp();
        while (const AstSExpr* const sexprp = VN_CAST(parentp, SExpr)) {
            if (sexprp->exprp() != childp) return false;
            childp = parentp;
            parentp = childp->backp();
        }
        if (const AstImplication* const implp = VN_CAST(parentp, Implication)) {
            if (implp->rhsp() != childp) return false;
            childp = parentp;
            parentp = childp->backp();
        }
        return VN_IS(parentp, PropSpec);
    }

    static bool isNestedInTopLevelNfaUntil(const AstUntil* untilp) {
        for (const AstNode* parentp = untilp->backp(); parentp; parentp = parentp->backp()) {
            if (const AstUntil* const outerp = VN_CAST(parentp, Until)) {
                if (isTopLevelNfaUntilExpr(outerp)) return true;
            }
            if (VN_IS(parentp, PropSpec)) break;
        }
        return false;
    }

    struct PropertyParts final {
        AstNodeExpr* triggerExprp = nullptr;
        AstNodeExpr* seqExprp = nullptr;
        bool isOverlapped = true;
        bool hasImplication = false;
        bool isFollowedBy = false;  // True for #-# / #=# (non-vacuous-fail on antecedent miss)
        bool isPropertyImplies = false;  // True for a lowered property `implies`
    };

    static PropertyParts decomposeProperty(AstNode* propp) {
        PropertyParts parts;
        if (AstPropSpec* const specp = VN_CAST(propp, PropSpec)) { propp = specp->propp(); }
        if (AstImplication* const implp = VN_CAST(propp, Implication)) {
            parts.hasImplication = true;
            parts.isOverlapped = implp->isOverlapped();
            parts.isFollowedBy = implp->isFollowedBy();
            parts.isPropertyImplies = implp->isPropertyImplies();
            parts.triggerExprp = implp->lhsp();
            parts.seqExprp = implp->rhsp();
        } else if (AstNodeExpr* const exprp = VN_CAST(propp, NodeExpr)) {
            parts.triggerExprp = nullptr;
            parts.seqExprp = exprp;
        }
        return parts;
    }

    // Negation and abort operators preserve the underlying property's vacuity classification
    // (IEEE 1800-2023 Annex F.5.3.3).  Find an implication below those wrappers so its pass
    // action can still distinguish vacuous from nonvacuous success.
    static AstImplication* vacuityImplication(AstNodeExpr* nodep) {
        while (true) {
            if (AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
                nodep = notp->lhsp();
            } else if (AstAbortOn* const abortp = VN_CAST(nodep, AbortOn)) {
                nodep = abortp->propp();
            } else {
                break;
            }
        }
        return VN_CAST(nodep, Implication);
    }

    static bool canSplitImplicationPassActions(const AstImplication* implicationp) {
        UASSERT(implicationp, "Implication pass action split requested without implication");
        // Direct vacuous/nonvacuous classification uses the antecedent value in the current
        // assertion attempt. Leave delayed antecedents on the existing NFA pass path.
        return !hasMultiCycleExpr(implicationp->lhsp());
    }

    static void splitImplicationPassActions(AstAssert* assertp, const AstImplication* implicationp,
                                            AstNodeExpr* nonvacuousMatchp,
                                            AstNodeExpr* overallPassp) {
        FileLine* const flp = assertp->fileline();

        AstNode* const passsp = assertp->passsp()->unlinkFrBackWithNext();
        AstNode* splitsp = nullptr;
        AstNodeExpr* const sampledAntecedentp
            = sampled(implicationp->lhsp()->cloneTreePure(false));

        if (!implicationp->isFollowedBy() && !implicationp->isPropertyImplies()) {
            AstNodeExpr* const vacuousp
                = new AstLogAnd{flp, overallPassp->cloneTreePure(false),
                                new AstLogNot{flp, sampledAntecedentp->cloneTreePure(false)}};
            AstNode* const vacuousBodyp = passsp->cloneTree(false);
            splitsp
                = newPassOnIf(flp, vacuousp, vacuousBodyp, assertp->userType(),
                              assertp->directive(), /*vacuous=*/true, assertp->assertStateVarp());
        } else if (implicationp->isPropertyImplies()) {
            // Property `implies` is Boolean implication between property outcomes, not the
            // sequence implication operator. A false left property therefore produces a
            // nonvacuous success. Keep this as a separate handler from a right-property match:
            // an older right attempt may complete on the same tick that the current left
            // operand is false, and both root attempts must execute the pass action.
            AstNodeExpr* const falseLeftp
                = new AstLogAnd{flp, overallPassp->cloneTreePure(false),
                                new AstLogNot{flp, sampledAntecedentp->cloneTreePure(false)}};
            AstNode* const falseLeftBodyp = passsp->cloneTree(false);
            splitsp
                = newPassOnIf(flp, falseLeftp, falseLeftBodyp, assertp->userType(),
                              assertp->directive(), /*vacuous=*/false, assertp->assertStateVarp());
        }

        // The match signal already descends from an antecedent endpoint and therefore carries
        // the root attempt's nonvacuous classification.  Do not gate it with the antecedent's
        // value on the completion tick: a pulsed antecedent is normally false by the time a
        // delayed consequent succeeds.
        AstIf* const nonvacuousp
            = newPassOnIf(flp, nonvacuousMatchp, passsp, assertp->userType(), assertp->directive(),
                          /*vacuous=*/false, assertp->assertStateVarp());
        splitsp = splitsp ? AstNode::addNext<AstNode, AstNode>(splitsp, nonvacuousp)
                          : static_cast<AstNode*>(nonvacuousp);
        assertp->addPasssp(splitsp);
    }

    // Allocate disable-iff counter + snapshot vars and unlink the original
    // disable expression from the PropSpec. Returns {cntp, snapp} or
    // {nullptr, nullptr} if no counter is needed.
    struct DisableVars final {
        AstVar* cntp = nullptr;
        AstVar* snapp = nullptr;
    };
    DisableVars createDisableCounterMechanism(FileLine* flp, AstNodeExpr* disableExprp,
                                              bool hasImplication, AstPropSpec* propSpecp) {
        if (!disableExprp || VN_IS(disableExprp, Const)) return {};
        if (disableExprp->exists([](const AstSampled*) { return true; })) return {};

        AstNodeDType* const u32DTypep = m_modp->findBasicDType(VBasicDTypeKwd::UINT32);
        const std::string cntName = m_disableCntNames.get("");
        AstVar* const cntp = new AstVar{flp, VVarType::MODULETEMP, cntName, u32DTypep};
        cntp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(cntp);

        AstNodeExpr* const incrExprp
            = new AstAdd{flp, new AstVarRef{flp, cntp, VAccess::READ},
                         new AstConst{flp, AstConst::WidthedValue{}, 32, 1u}};
        incrExprp->dtypeFrom(cntp);
        m_modp->addStmtsp(new AstAlways{
            flp, VAlwaysKwd::ALWAYS,
            new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_POSEDGE,
                                               disableExprp->cloneTreePure(false)}},
            new AstAssign{flp, new AstVarRef{flp, cntp, VAccess::WRITE}, incrExprp}});

        AstVar* const snapp = new AstVar{flp, VVarType::MODULETEMP, cntName + "__snap", u32DTypep};
        snapp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(snapp);

        // For a non-implication the NFA consumes the disable expression and uses the generation
        // snapshot to gate its complete result. An implication keeps the original expression on
        // AstPropSpec so V3Assert can preserve same-clock primary-result semantics; the counter
        // is then used only to cancel replay of older overlapping attempts after a between-clock
        // disable pulse.
        if (!hasImplication && propSpecp && propSpecp->disablep()) {
            propSpecp->disablep()->unlinkFrBack();
        }
        return {cntp, snapp};
    }

    // On a PropSpec-wrapped assertion whose NFA build failed with a semantic
    // error (errorEmitted), replace the body with a BitFalse const so later
    // passes see a well-formed AST. Returns true if replaced.
    void replaceBodyOnBuildError(FileLine* flp, AstPropSpec* propSpecp, bool errorEmitted) {
        if (!errorEmitted) return;
        AstNode* const innerPropp = propSpecp->propp();
        innerPropp->replaceWith(new AstConst{flp, AstConst::BitFalse{}});
        VL_DO_DANGLING(pushDeletep(innerPropp), innerPropp);
    }

    // Hoist a leading clocking event (IEEE 1800-2023 16.7):
    bool hoistClockedSeq(AstPropSpec* specp) {
        while (AstSClocked* const clockedp = VN_CAST(specp->propp(), SClocked)) {
            if (specp->sensesp()) {
                // Juxtaposed clocking events override from left to right (IEEE 1800-2023
                // 16.13.3).  Thus @(c) @(d) s has d as its semantic leading clock.
                AstSenItem* const oldSensesp = specp->sensesp()->unlinkFrBackWithNext();
                pushDeletep(oldSensesp);
            }
            specp->sensesp(clockedp->sensesp()->unlinkFrBackWithNext());
            AstNodeExpr* const bodyp = clockedp->exprp()->unlinkFrBack();
            clockedp->replaceWith(bodyp);
            VL_DO_DANGLING(pushDeletep(clockedp), clockedp);
        }
        if (specp->sensesp()) {
            SameClockNormalizer{VN_AS(specp->propp(), NodeExpr), specp->sensesp()};
        }
        // A clocking event elsewhere denotes a clock handoff.  Leave the tree intact for
        // V3AssertPre's per-attempt multiclock process lowering instead of partially lowering
        // it through the set-valued NFA.
        const AstSClocked* nestedp = nullptr;
        specp->propp()->foreach([&](const AstSClocked* p) {
            if (!nestedp) nestedp = p;
        });
        return nestedp != nullptr;
    }

    // Build the NFA graph for a property body, handling both the antecedent
    // |-> consequent and simple sequence cases. Returns the consequent/body
    // BuildResult (invalid on parse/build failure).
    BuildResult buildAssertionGraph(SvaNfaBuilder& builder, SvaGraph& graph, AstNodeExpr* seqBodyp,
                                    const PropertyParts& parts, FileLine* flp) {
        if (!parts.hasImplication) return builder.build(seqBodyp);

        graph.m_startVertexp = graph.createStateVertex();
        return builder.buildImplicationEdges(parts.triggerExprp, seqBodyp, graph.m_startVertexp,
                                             parts.isOverlapped, parts.isFollowedBy,
                                             parts.triggerExprp, flp);
    }

    // Install pass-action gating and replay simultaneous per-thread failures.
    void attachActionHandlers(AstAssert* const assertp, AstNodeExpr* matchExprp,
                              AstSenTree* const threadFailReplaySenTreep,
                              AstNodeExpr* const threadFailCountp) {
        // Gate pass handler on match to prevent vacuous-pass firings.
        if (matchExprp) {
            // needMatch implies passsp() was non-null when evaluated above;
            // lowering does not mutate the assert's pass-action between the
            // two reads, so passsp() is still non-null here.
            AstNode* passsp = assertp->passsp();
            UASSERT_OBJ(passsp, assertp, "needMatch set but passsp is null");
            passsp->unlinkFrBackWithNext();
            FileLine* const flp = assertp->fileline();
            AstIf* const ifp = new AstIf{flp, matchExprp, passsp, nullptr};
            assertp->addPasssp(ifp);
            // Fail-handler prefix for overlapping instances (IEEE 16.12):
            // fires when reject=1 && match=1 in the same cycle.
            if (AstNode* const failsp = assertp->failsp()) {
                failsp->addHereThisAsNext(ifp->cloneTree(false));
            }
        }

        if (threadFailCountp) {
            UASSERT_OBJ(threadFailReplaySenTreep, assertp,
                        "Thread fail count missing sensitivity tree");
            AstNode* const failsp = assertp->failsp();
            FileLine* const flp = assertp->fileline();
            // IEEE 1800-2023 16.12 requires one action-block evaluation per failed
            // thread. AstAssert handles the first, so replay the rest here.
            AstVar* const remainingFailCountVarp
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VnfaRemainingFailCount",
                             m_modp->findBasicDType(VBasicDTypeKwd::UINT32)};
            remainingFailCountVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstBegin* const replayBlockp = new AstBegin{flp, "", remainingFailCountVarp, true};
            replayBlockp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, remainingFailCountVarp, VAccess::WRITE},
                              threadFailCountp});
            AstLoop* const replayLoopp = new AstLoop{flp};
            replayLoopp->addStmtsp(new AstLoopTest{
                flp, replayLoopp,
                new AstGt{flp, new AstVarRef{flp, remainingFailCountVarp, VAccess::READ},
                          newTypedConstp(flp, remainingFailCountVarp->dtypep(), 1)}});
            replayLoopp->addStmtsp(newIfAssertFailOn(failsp->cloneTree(true), assertp->directive(),
                                                     assertp->userType(),
                                                     assertp->assertStateVarp()));
            AstSub* const decrementedFailCountp
                = new AstSub{flp, new AstVarRef{flp, remainingFailCountVarp, VAccess::READ},
                             newTypedConstp(flp, remainingFailCountVarp->dtypep(), 1)};
            replayLoopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, remainingFailCountVarp, VAccess::WRITE},
                              decrementedFailCountp});
            replayBlockp->addStmtsp(replayLoopp);
            m_modp->addStmtsp(
                new AstAlways{flp, VAlwaysKwd::ALWAYS, threadFailReplaySenTreep, replayBlockp});
        }
    }

    // Replace one VarRef to a captured local var with $past(rhs, K)
    // (or rhs inline when K == 0). No-op if refp is not in matchMap.
    void substituteMatchItemRef(AstVarRef* refp, unsigned K,
                                const std::unordered_map<const AstVar*, AstNodeExpr*>& matchMap) {
        const auto it = matchMap.find(refp->varp());
        if (it == matchMap.end()) return;
        AstNodeExpr* newp = it->second->cloneTreePure(false);
        if (K > 0) {
            AstConst* const ticksp = new AstConst{refp->fileline(), AstConst::WidthedValue{}, 32,
                                                  static_cast<uint32_t>(K)};
            AstPast* const pastp = new AstPast{refp->fileline(), newp, ticksp};
            pastp->dtypeFrom(newp);
            newp = pastp;
        }
        refp->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(refp), refp);
        return;
    }

    // Recursively walk a consequent. Returns cycle length consumed and
    // substitutes each VarRef to a captured local var with $past(rhs, K)
    // (or rhs inline when K == 0). Reports E_UNSUPPORTED on non-constant
    // delays or composite sequence operators.
    int walkSubstituteMatchItems(AstNodeExpr* nodep, unsigned K,
                                 const std::unordered_map<const AstVar*, AstNodeExpr*>& matchItems,
                                 bool& errorEmitted) {
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            // IEEE 1800-2023 16.9.2: cycle_delay's lhsp is a constant_expression
            // and the delay form in a sequence is always `##N`, folded by
            // V3Const + V3Param before V3AssertNfa. Range form `##[m:n]` is the
            // only user-visible reject here.
            AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
            UASSERT_OBJ(delayp->isCycleDelay() && VN_IS(delayp->lhsp(), Const), sexprp,
                        "SVA cycle delay must have a constant lhsp");
            if (delayp->isRangeDelay()) {
                sexprp->v3warn(E_UNSUPPORTED,
                               "Unsupported: sequence match-item variable used across "
                               "non-constant cycle delay in consequent"
                               " (IEEE 1800-2023 16.10)");
                errorEmitted = true;
                return -1;
            }
            const unsigned delayCycles = VN_AS(delayp->lhsp(), Const)->toUInt();
            int preLen = 0;
            if (AstNodeExpr* const prep = sexprp->preExprp()) {
                preLen = walkSubstituteMatchItems(prep, K, matchItems, errorEmitted);
                if (errorEmitted) return -1;
            }
            const int bodyLen = walkSubstituteMatchItems(sexprp->exprp(), K + preLen + delayCycles,
                                                         matchItems, errorEmitted);
            if (errorEmitted) return -1;
            return preLen + delayCycles + bodyLen;
        }
        if (nodep->isMultiCycleSva()) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: sequence match-item variable used across "
                                         "composite sequence operator in consequent"
                                         " (IEEE 1800-2023 16.10)");
            errorEmitted = true;
            return -1;
        }
        std::vector<AstVarRef*> refs;
        nodep->foreach([&refs](AstVarRef* p) { refs.push_back(p); });
        for (AstVarRef* const refp : refs) substituteMatchItemRef(refp, K, matchItems);
        return 0;
    }

    // Lower property-local match-item assignments before NFA construction.
    // Without this, the antecedent's AstExprStmt(<x = rhs_expr>, antBool)
    // survives into every NFA edge as a continuous-alias side-effect, so the
    // local-var temp tracks the current cycle's rhs_expr rather than the
    // antecedent-match cycle's value -- wrong for `|-> ##N` and `|=> ##N`
    // with N > 0 (issue #7587). Each consequent reference to the local var
    // is replaced with `$past(rhs_expr, K)` where K = (overlapped ? 0 : 1)
    // plus any accumulated `##N` delay. Returns true if E_UNSUPPORTED was
    // emitted; caller must replace the body with BitFalse and bail.
    bool liftMatchItemSubstitutions(PropertyParts& parts, AstNodeExpr* seqBodyp) {
        if (!parts.hasImplication) return false;
        AstExprStmt* const exprStmtp = VN_CAST(parts.triggerExprp, ExprStmt);
        if (!exprStmtp) return false;
        // IEEE 1800-2023 16.10 BNF requires `(expr, match_item {, match_item})`
        // with at least one match item; V3LinkParse only emits ExprStmt for
        // this form and only emits AstAssign with VarRef LHS for each item.
        std::unordered_map<const AstVar*, AstNodeExpr*> matchItems;
        for (AstNode* stmtp = exprStmtp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstAssign* const assignp = VN_AS(stmtp, Assign);
            AstVarRef* const lhsRefp = VN_AS(assignp->lhsp(), VarRef);
            matchItems[lhsRefp->varp()] = assignp->rhsp();
        }
        const unsigned startK = parts.isOverlapped ? 0 : 1;
        bool errorEmitted = false;
        walkSubstituteMatchItems(seqBodyp, startK, matchItems, errorEmitted);
        // Match-item substitution / strip mutates ancestor purity. Release
        // builds don't auto-clear caches on edits, so refresh here.
        VIsCached::clearCacheTree();
        if (errorEmitted) return true;
        AstNodeExpr* const antBoolp = exprStmtp->resultp()->unlinkFrBack();
        exprStmtp->replaceWith(antBoolp);
        VL_DO_DANGLING(pushDeletep(exprStmtp), exprStmtp);
        parts.triggerExprp = antBoolp;
        return false;
    }

    // Negating a parser-expanded property if/case needs the complement of the selected
    // branch's outcome, not the complement of the internal implication conjunction. Keep that
    // shape on a clean unsupported boundary until property-control branches carry explicit
    // outcome records.
    static const char* unsupportedPropertyControl(const AstNodeExpr* seqBodyp, bool negated) {
        if (!hasPropertyControlConjunction(seqBodyp)) return nullptr;
        if (negated) return "negation";
        return nullptr;
    }

    // Property if/case is represented as a property-control SAnd tree.  Once a selected branch
    // contains an endpoint-producing sequence operator, the set-valued NFA can merge distinct
    // branch endpoints and lose the final outcome.  Keep those trees intact for V3AssertPre's
    // per-attempt property-control dispatcher.  Fixed-linear Boolean branches remain eligible
    // for the static fast path.
    static bool hasProcessPropertyControlComposite(const AstNodeExpr* nodep) {
        if (!hasPropertyControlConjunction(nodep)) return false;
        return nodep->exists([](const AstSOr*) { return true; })
               || nodep->exists([](const AstSWithin*) { return true; })
               || nodep->exists([](const AstSIntersect*) { return true; })
               || nodep->exists([](const AstSConsRep*) { return true; })
               || nodep->exists([](const AstSAnd* const andp) { return !andp->propertyControl(); })
               || nodep->exists(
                   [](const AstDelay* const delayp) { return delayp->isRangeDelay(); });
    }

    // Canonicalize the common, side-effect-free subset of property `implies` into the NFA's
    // implication topology. Both operands of property `implies` conceptually start together,
    // but when the left operand is a pure single-cycle property its false result determines the
    // whole property immediately and suppressing the pure right operand is unobservable. Keep a
    // distinct AST flag because this immediate success is nonvacuous, unlike an antecedent miss
    // for |->. More general temporal left operands need two independent outcome records and stay
    // on the explicit Unsupported boundary.
    bool canonicalizeFinitePropertyImplies(AstNodeCoverOrAssert* assertp, AstPropSpec* specp) {
        const AstCover* const coverp = VN_CAST(assertp, Cover);
        if ((coverp && coverp->isCoverSeq()) || v3Global.opt.vpi()
            || (!specp->sensesp() && !m_defaultClockingp)) {
            return false;
        }
        AstLogOr* const orp = VN_CAST(specp->propp(), LogOr);
        AstLogNot* const notp = orp ? VN_CAST(orp->lhsp(), LogNot) : nullptr;
        AstSEventually* const eventuallyp = orp ? VN_CAST(orp->rhsp(), SEventually) : nullptr;
        const bool finiteEventually
            = eventuallyp && VN_IS(eventuallyp->loBoundp(), Const)
              && VN_IS(eventuallyp->hiBoundp(), Const) && !hasMultiCycleExpr(eventuallyp->exprp())
              && eventuallyp->exprp()->isPure()
              && !eventuallyp->exprp()->exists([](const AstExprStmt*) { return true; });
        const bool fixedLinear = orp && isFixedLinearSequence(orp->rhsp()) && orp->rhsp()->isPure()
                                 && !orp->rhsp()->exists([](const AstExprStmt*) { return true; });
        if (!orp || !orp->fromPropertyImplies() || !notp || !notp->fromProperty()
            || (!finiteEventually && !fixedLinear) || hasMultiCycleExpr(notp->lhsp())
            || !notp->lhsp()->isPure()
            || notp->lhsp()->exists([](const AstExprStmt*) { return true; })
            || notp->lhsp()->exists([](const AstSEventually*) { return true; })
            || notp->lhsp()->exists([](const AstUntil*) { return true; })
            || orp->exists([](const AstSClocked*) { return true; })) {
            return false;
        }

        FileLine* const flp = orp->fileline();
        AstNodeExpr* const lhsp = notp->lhsp()->unlinkFrBack();
        AstNodeExpr* const rhsp = orp->rhsp()->unlinkFrBack();
        AstNodeExpr* const oldLhsp = orp->lhsp()->unlinkFrBack();
        AstImplication* const implicationp = new AstImplication{flp,
                                                                lhsp,
                                                                rhsp,
                                                                /*isOverlapped=*/true,
                                                                /*isFollowedBy=*/false,
                                                                /*isPropertyImplies=*/true};
        implicationp->dtypeFrom(orp);
        orp->replaceWith(implicationp);
        VL_DO_DANGLING(pushDeletep(oldLhsp), oldLhsp);
        VL_DO_DANGLING(pushDeletep(orp), orp);
        VIsCached::clearCacheTree();
        return true;
    }

    // Inline property/sequence refs and reject unsupported shapes.
    // Returns the PropSpec to lower, or nullptr when fully handled here.
    AstPropSpec* prepareAssertionProp(AstNodeCoverOrAssert* assertp) {
        const AstCover* const ownerCoverp = VN_CAST(assertp, Cover);
        const bool isCoverSequence = ownerCoverp && ownerCoverp->isCoverSeq();
        if (AstPropSpec* const specp = VN_CAST(assertp->propp(), PropSpec)) {
            if (hasRecursivePropertyRef(specp)) {
                if (expandRecursiveProperties(specp)) {
                    replaceBodyOnBuildError(specp->fileline(), specp, /*errorEmitted=*/true);
                }
                // Recursive expansion can produce nested implication chains. Keep them on the
                // process path so each positive time advance remains a serial continuation;
                // the static NFA's set-valued implication merge is not multiplicity-safe here.
                return nullptr;
            }
        }
        // A property-typed formal can expand to another property call. Keep
        // expanding the top-level call until the assertion body is visible to
        // the normal sequence inliner and NFA builder.
        while (AstPropSpec* const specp = VN_CAST(assertp->propp(), PropSpec)) {
            AstFuncRef* const funcrefp = VN_CAST(specp->propp(), FuncRef);
            if (!funcrefp) break;
            const AstProperty* const propyp = VN_CAST(funcrefp->taskp(), Property);
            if (!propyp) break;
            if (isProcessMatchProperty(propyp) || isProcessMultiEndpointProperty(propyp)
                || isProcessFirstMatchProperty(propyp)
                || isProcessFirstMatchConsequentProperty(propyp)
                || isProcessFirstMatchAntecedentProperty(propyp)
                || isProcessFiniteWithinProperty(propyp) || isProcessFiniteAndProperty(propyp)
                || isProcessFiniteIntersectProperty(propyp) || isProcessLinearOrProperty(propyp)
                || isProcessRangedFollowedByProperty(propyp) || propertyHasLocalFormal(propyp)
                || propertyHasLocalMatchPayload(propyp)
                || isProcessThroughoutGotoSpec(getPropertySpecp(propyp))
                || (propertyHasLocalStorage(propyp)
                    && isProcessMaterializedThroughoutSpec(getPropertySpecp(propyp)))
                || (propertyHasLocalStorage(propyp)
                    && isProcessBoundedAlwaysConsequentSpec(getPropertySpecp(propyp)))
                || (propertyHasLocalStorage(propyp)
                    && isProcessNexttimeConsequentSpec(getPropertySpecp(propyp)))
                || (propertyHasLocalStorage(propyp)
                    && isProcessLivenessPropertyBinaryConsequent(getPropertySpecp(propyp)))
                || hasSequenceAndMatchItems(getPropertySpecp(propyp))
                || hasIntersectMatchItems(getPropertySpecp(propyp))
                || hasProcessFixedConjunction(getPropertySpecp(propyp))
                || hasProcessLinearPropertyConjunction(getPropertySpecp(propyp))
                || (hasProcessLinearPropertyDisjunction(getPropertySpecp(propyp))
                    && !isCoverSequence)
                || hasDynamicAssertionRef(getPropertySpecp(propyp))) {
                return nullptr;
            }
            inlineNamedProperty(specp, funcrefp, propyp);
        }

        if (hasDynamicAssertionRef(assertp->propp()) || hasSequenceAndMatchItems(assertp->propp())
            || hasIntersectMatchItems(assertp->propp())) {
            return nullptr;
        }
        // An unclocked, payload-free named property is an expression wherever a property is
        // legal. Inline nested calls before sequence lowering so ordinary NFA composition keeps
        // the declaration's temporal body instead of dropping the call. Clocked, disabled,
        // local-variable, strengthened, and recursive declarations retain the explicit
        // unsupported/dynamic boundary because they require property clock-flow or attempt
        // state, not expression substitution.
        inlineAllNestedPropertyRefs(assertp->propp());
        inlineAllSequenceRefs(assertp->propp());

        if (AstPropSpec* const specp = VN_CAST(assertp->propp(), PropSpec)) {
            canonicalizeFinitePropertyImplies(assertp, specp);
        }

        // Property `implies` and `iff` consume independent operand outcomes.  A fixed-linear
        // temporal subset uses V3AssertPre's per-attempt process combiner; feeding the parser's
        // Boolean-shaped AST to the set-valued NFA would merge their completion times.
        if (const AstPropSpec* const specp = VN_CAST(assertp->propp(), PropSpec)) {
            if (isProcessFixedPropertyBinary(specp) || isProcessLivenessPropertyBinary(specp)
                || isProcessLivenessPropertyBinaryConsequent(specp)
                || isProcessTemporalBoundedAlwaysConsequentSpec(specp)) {
                return nullptr;
            }
            // A bounded always whose operand is itself temporal needs one independent operand
            // attempt at every tick in the requested window. The static NFA implementation of
            // PropAlways only carries a sampled Boolean guard and cannot retain those overlapping
            // operand outcomes, so leave this shape intact for V3AssertPre's process backend.
            if (const AstPropAlways* const alwaysp = VN_CAST(specp->propp(), PropAlways)) {
                if (alwaysp->propp()->isMultiCycleSva()
                    || alwaysp->propp()->exists([](const AstImplication*) { return true; })) {
                    return nullptr;
                }
            }
        }

        if (AstPropSpec* const specp = VN_CAST(assertp->propp(), PropSpec)) {
            if (hoistClockedSeq(specp)) return nullptr;
            if (isProcessMatchSpec(specp) || isProcessMultiEndpointSpec(specp)
                || isProcessFiniteWithinSpec(specp) || isProcessFiniteWithinAntecedentSpec(specp)
                || isProcessFiniteAndSpec(specp) || isProcessFiniteAndAntecedentSpec(specp)
                || isProcessFiniteIntersectSpec(specp)
                || isProcessFiniteIntersectAntecedentSpec(specp)
                || isProcessRangedFollowedBySpec(specp) || isProcessOccurrenceFollowedBySpec(specp)
                || isProcessOccurrenceSuffixFollowedBySpec(specp)
                || isProcessFiniteExpandedFollowedBySpec(specp)
                || isProcessThroughoutGotoSpec(specp)
                || isProcessConsAntecedentSpec(specp) || isProcessGotoAntecedentSpec(specp)
                || isProcessNonConsAntecedentSpec(specp) || isProcessDirectNonConsRangeSpec(specp)
                || isProcessDirectOccurrenceRangeSuffixSpec(specp)
                || isProcessFirstMatchSpec(specp) || isProcessFirstMatchConsequentSpec(specp)
                || isProcessFirstMatchAntecedentSpec(specp) || isProcessLinearOrSpec(specp)
                || isProcessAbortSpec(specp) || isProcessFiniteMultiCycleRepetitionSpec(specp)
                || isProcessUnboundedMultiCycleRepetitionSpec(specp)
                || isProcessUnboundedBranchingMultiCycleRepetitionSpec(specp)
                || (!isCoverSequence && isProcessUnboundedRepeatedRangePropertySpec(specp))
                || finiteMultiCycleRepetitionExceedsLimit(specp)
                || isProcessMatchExpandedRangePropertySpec(specp)
                || (isProcessMaterializedThroughoutSpec(specp)
                    && hasSequenceMatchItems(VN_AS(specp->propp(), NodeExpr)))
                || (isProcessBoundedAlwaysConsequentSpec(specp)
                    && hasSequenceMatchItems(VN_AS(specp->propp(), NodeExpr)))
                || (isProcessNexttimeConsequentSpec(specp)
                    && hasSequenceMatchItems(VN_AS(specp->propp(), NodeExpr)))
                || (isProcessLivenessPropertyBinaryConsequent(specp)
                    && hasSequenceMatchItems(VN_AS(specp->propp(), NodeExpr)))
                || (!isCoverSequence && isProcessExpandedSequencePropertySpec(specp))
                || hasProcessFixedConjunction(specp) || hasProcessLinearPropertyConjunction(specp)
                || (hasProcessLinearPropertyDisjunction(specp) && !isCoverSequence)) {
                warnProcessNeverMatchIntersects(VN_AS(specp->propp(), NodeExpr));
                return nullptr;
            }
        }

        AstPropSpec* const propp = VN_AS(assertp->propp(), PropSpec);
        const AstSEventually* embeddedEventuallyp = nullptr;
        propp->foreach([&](const AstSEventually* eventuallyp) {
            if (!embeddedEventuallyp && !isTopLevelProcessExpr(eventuallyp)) {
                embeddedEventuallyp = eventuallyp;
            }
        });
        if (embeddedEventuallyp) {
            embeddedEventuallyp->v3warn(
                E_UNSUPPORTED,
                "Unsupported: eventually embedded inside a complex property expression");
            replaceBodyOnBuildError(propp->fileline(), propp, /*errorEmitted=*/true);
            return nullptr;
        }
        const AstUntil* embeddedUntilp = nullptr;
        propp->foreach([&](const AstUntil* untilp) {
            if (!embeddedUntilp && !isTopLevelProcessExpr(untilp)
                && !isTopLevelNfaUntilExpr(untilp) && !isNestedInTopLevelNfaUntil(untilp)) {
                embeddedUntilp = untilp;
            }
        });
        if (embeddedUntilp) {
            embeddedUntilp->v3warn(E_UNSUPPORTED,
                                   "Unsupported: '"
                                       << embeddedUntilp->verilogKwd()
                                       << "' embedded inside a complex property expression");
            replaceBodyOnBuildError(propp->fileline(), propp, /*errorEmitted=*/true);
            return nullptr;
        }
        // Unbounded eventually is lowered to a process-keyed PExpr so every
        // overlapping live attempt remains distinguishable at end of simulation.
        // Finite windows stay in the static NFA and can compose with implication.
        if (propp->exists([](const AstSEventually* eventuallyp) {
                return VN_IS(eventuallyp->hiBoundp(), Unbounded)
                       || eventuallyp->exprp()->isMultiCycleSva();
            })) {
            return nullptr;
        }
        // A bounded eventually can use the static NFA for fail-only assertions.  With a pass
        // action, however, every overlapping attempt needs its own completion (including weak
        // success at EOS).  The set-valued NFA cannot preserve that multiplicity, so retain the
        // process-backed per-attempt path.  This check must precede the single-cycle implication
        // pass-action exception below because AstSEventually does not currently serve as the
        // generic multi-cycle ownership marker.
        if (const AstAssert* const assertAssertp = VN_CAST(assertp, Assert)) {
            if (assertAssertp->passsp()
                && propp->exists([](const AstSEventually*) { return true; })
                && !(VN_IS(propp->propp(), Implication)
                     && VN_AS(propp->propp(), Implication)->isPropertyImplies())) {
                return nullptr;
            }
        }
        const AstImplication* const rootImplicationp = VN_CAST(propp->propp(), Implication);
        if (!hasMultiCycleExpr(propp)
            && !(rootImplicationp && rootImplicationp->isPropertyImplies())) {
            // A single-cycle implication normally uses V3AssertPre's Boolean fast path.  That
            // path is sufficient for truth/failure, but it deliberately erases whether a true
            // result was vacuous.  Keep implication assertions with a pass action in the NFA so
            // splitImplicationPassActions can apply $assertvacuousoff and
            // $assertnonvacuouson to the right outcome.  This also matters when ordinary Boolean
            // simplification would make the implication a constant true expression.
            const AstAssert* const assertAssertp = VN_CAST(assertp, Assert);
            if (!assertAssertp || !assertAssertp->passsp()
                || !VN_IS(propp->propp(), Implication)) {
                return nullptr;
            }
        }
        // A nested property instance keeps its body behind the call; lowering would drop it.
        if (propp->exists([](const AstFuncRef* refp) { return VN_IS(refp->taskp(), Property); })) {
            assertp->v3warn(E_UNSUPPORTED,
                            "Unsupported: property instance inside a multi-cycle property "
                            "expression");
            replaceBodyOnBuildError(propp->fileline(), propp, /*errorEmitted=*/true);
            return nullptr;
        }
        if (isBareTopLevelUntil(propp)) return nullptr;
        if (isProcessUntilConsequent(propp)) return nullptr;
        return propp;
    }

    void processAssertion(AstNodeCoverOrAssert* assertp) {
        if (assertp->immediate()) return;
        // An expect statement is a single procedural, blocking attempt.  The static NFA emits
        // module-level state evaluated on every assertion clock and therefore cannot preserve
        // the caller's suspension point.  Leave it for V3AssertPre's coroutine lowering.
        if (assertp->userType() == VAssertType::EXPECT) return;
        // A procedural concurrent assertion in a function or task creates one dynamic
        // activation each time execution reaches it (IEEE 1800-2023 16.14.6.1).  The static
        // NFA shares module state between starts and assumes evaluation on every clock, so it
        // cannot represent a task call's captured automatic payload.  Leave these assertions
        // for V3AssertPre's per-attempt AstPExpr lowering.
        if (m_ftaskp) return;
        if (m_procedurep) {
            const AstPropSpec* const specp = VN_CAST(assertp->propp(), PropSpec);
            // An inferred-clock assertion executes directly in the enclosing procedure and the
            // NFA's clocked state is therefore still valid.  An explicit/default independent
            // property clock instead creates one dynamic activation each time the statement is
            // reached, so module-shared NFA state would begin too early and merge activations.
            if ((specp && (specp->sensesp() || specp->propp()->exists([](const AstSClocked*) {
                     return true;
                 })))
                || m_defaultClockingp) {
                return;
            }
        }

        AstPropSpec* const propp = prepareAssertionProp(assertp);
        if (!propp) return;
        V3AssertCommon::normalizeFourStateTruth(propp);

        PropertyParts parts = decomposeProperty(propp);
        UASSERT_OBJ(parts.seqExprp, propp, "Property body must be an expression");
        AstImplication* const vacuityImplicationp
            = vacuityImplication(VN_AS(propp->propp(), NodeExpr));

        // Assertion VPI lifecycle callbacks require one durable token for every root attempt.
        // The static NFA deliberately stores sets of active states, so same-state attempts can
        // merge and lose both multiplicity and their original start time.  Route the fixed
        // linear subset to V3AssertPre's identity-preserving process backend after shared
        // property-call and leading-clock normalization.  More complex NFA-only topologies
        // retain an explicit negative capability until their endpoint producer is tokenized.
        const bool fixedLinearVpiAttempt = !parts.hasImplication
                                               ? isFixedLinearSequence(parts.seqExprp)
                                               : (!hasMultiCycleExpr(parts.triggerExprp)
                                                  && isFixedLinearSequence(parts.seqExprp));
        if (v3Global.opt.vpi() && assertp->directive() != VAssertDirectiveType::INTERNAL
            && fixedLinearVpiAttempt) {
            return;
        }

        // Unwrap `not` (IEEE 1800-2023 16.12.1); odd count -> negated semantics.
        AstNodeExpr* seqBodyp = parts.seqExprp;
        bool negated = false;
        while (AstLogNot* const notp = VN_CAST(seqBodyp, LogNot)) {
            negated = !negated;
            seqBodyp = notp->lhsp();
        }

        if (hasProcessPropertyControlComposite(seqBodyp)) return;

        const char* const propertyControlp = unsupportedPropertyControl(seqBodyp, negated);

        // Substitute property-local match-item refs in consequent with
        // $past(rhs, K) before NFA build (IEEE 1800-2023 16.10).
        if (liftMatchItemSubstitutions(parts, seqBodyp)) {
            AstPropSpec* const psp = VN_CAST(assertp->propp(), PropSpec);
            UASSERT_OBJ(psp, assertp, "Concurrent assertion must have PropSpec");
            replaceBodyOnBuildError(assertp->fileline(), psp, /*errorEmitted=*/true);
            return;
        }

        AstCover* const coverp = VN_CAST(assertp, Cover);
        // A pass action, cover, or negation must observe the selected property-control branch's
        // exact outcome. The static AND combiner is sufficient for fail-only assertions, but
        // its set-valued terminal cannot distinguish a selected nonvacuous pass from the other
        // branches' vacuous implications, nor complement those outcomes. Leave these shapes
        // intact for V3AssertPre's dynamic branch lowering.
        if (hasPropertyControlConjunction(seqBodyp)
            && (negated || coverp
                || (VN_IS(assertp, Assert) && VN_AS(assertp, Assert)->passsp()))) {
            return;
        }
        const bool isCoverSeq = coverp && coverp->isCoverSeq();
        // A sequence event control is not an assertion directive; no default
        // disable iff, no assertion control
        const bool isSeqEvent = coverp && coverp->isSeqEvent();
        // Inherit module defaults (IEEE 14.12, 16.15) when assertion has none.
        if (!propp->sensesp() && m_defaultClockingp) {
            propp->sensesp(m_defaultClockingp->sensesp()->cloneTree(true));
        }
        if (!propp->disablep() && m_defaultDisablep && !isSeqEvent) {
            propp->disablep(m_defaultDisablep->condp()->cloneTreePure(true));
        }
        if (!propp->sensesp()) return;
        AstSenTree* senTreep
            = new AstSenTree{propp->fileline(), propp->sensesp()->cloneTree(true)};
        AstNodeExpr* disableExprp = propp->disablep();

        // NFA lowering clones repeated operands and may hoist them into an
        // always_comb block. Resolve implicit sampled-value clocks first, while
        // the enclosing assertion clock is still available.
        {
            VL_RESTORER(m_sampledValueClockp);
            m_sampledValueClockp = senTreep;
            iterate(propp->propp());
        }

        FileLine* const flp = assertp->fileline();

        SvaGraph graph;
        const bool strongProperty
            = !isCoverSeq && effectiveAssertPropStrength(propp) == VPropStrength::STRONG;
        SvaNfaBuilder builder{graph,      m_modp,     m_propTempNames,
                              isCoverSeq, isSeqEvent, strongProperty};

        const BuildResult result = buildAssertionGraph(builder, graph, seqBodyp, parts, flp);
        if (result.valid()) wireMatchAndMidSources(graph, result, flp);
        if (!result.valid()) {
            // Fall through to V3AssertPre for unsupported constructs; only
            // replace the body on real semantic errors. Any hoisted temps
            // from this attempt become orphan MODULETEMPs; V3Dead removes
            // them along with the dead always_comb driver.
            replaceBodyOnBuildError(flp, propp, result.errorEmitted);
            VL_DO_DANGLING(pushDeletep(senTreep), senTreep);
            return;
        }
        UASSERT_OBJ(!propertyControlp, seqBodyp,
                    "Unsupported property control should have used process lowering");
        // The static NFA stores active-state sets rather than root-attempt tokens. Aggregate
        // coverage remains valid for its supported shapes, but Assertion VPI outcome callbacks
        // cannot report an exact attempt start time until the NFA propagates token queues.
        UASSERT_OBJ(assertp->assertCtlStatep(), assertp,
                    "Controlled assertion has no assertion-state metadata");
        assertp->assertCtlStatep()->exactAttemptEvents(false);
        assertp->assertCtlStatep()->exactStepEvents(false);

        // Build succeeded. Now create snapshot mechanism for disable iff if needed.
        // Done here (not before build) so failed builds don't pollute the AST.
        const DisableVars disableVars
            = createDisableCounterMechanism(flp, disableExprp, parts.hasImplication, propp);
        AstVar* const disableCntVarp = disableVars.cntp;
        AstVar* const snapshotVarp = disableVars.snapp;
        const bool disableExprUnlinked = disableCntVarp && disableExprp && !parts.hasImplication;

        AstAssert* const assertAssertp = VN_CAST(assertp, Assert);
        const bool splitImplicationPasssp = assertAssertp && assertAssertp->passsp()
                                            && vacuityImplicationp
                                            && canSplitImplicationPassActions(vacuityImplicationp);
        const bool needMatch = assertAssertp && assertAssertp->passsp()
                               && (!parts.hasImplication || splitImplicationPasssp);

        // Distinct implication attempts can reject different required consequent steps on the
        // same clock tick.  The Boolean assertion result is necessarily OR-reduced, so retain
        // the per-edge count for implications as well and replay every additional failure
        // action below (IEEE 1800-2023 16.12).
        const bool needsThreadFailReplay = assertAssertp && assertAssertp->failsp();
        AstNode* strongFailsp = assertAssertp && assertAssertp->failsp()
                                    ? assertAssertp->failsp()->cloneTree(true)
                                    : nullptr;
        if (strongFailsp) {
            AstBegin* const holderp = new AstBegin{flp, "", strongFailsp, true};
            VL_RESTORER(m_sampledValueClockp);
            m_sampledValueClockp = senTreep;
            iterateAndNextNull(holderp->stmtsp());
            strongFailsp = holderp->stmtsp()->unlinkFrBackWithNext();
            VL_DO_DANGLING(holderp->deleteTree(), holderp);
        }
        AstNodeExpr* strongStartCondp = nullptr;
        if (assertAssertp) {
            if (!parts.hasImplication) {
                strongStartCondp = new AstConst{flp, AstConst::BitTrue{}};
            } else if (!hasMultiCycleExpr(parts.triggerExprp)) {
                strongStartCondp = sampled(parts.triggerExprp->cloneTreePure(false));
            }
        }
        // For `cover sequence` (IEEE 1800-2023 16.14.3) collect per-edge match
        // signals so each end-of-match fires the action independently, rather
        // than getting OR-folded into a single per-cycle terminalActive.
        // coverp / isCoverSeq are computed earlier (passed to SvaNfaBuilder).
        std::vector<AstNodeExpr*> perMidSrcs;

        const auto signals = m_loweringp->lower(
            assertp, graph, senTreep, result.finalCondp, disableExprp, disableCntVarp,
            snapshotVarp, !parts.hasImplication, strongStartCondp, strongFailsp, negated,
            needsThreadFailReplay, needsThreadFailReplay && !negated,
            isCoverSeq ? &perMidSrcs : nullptr);
        AstNodeExpr* matchExprp = nullptr;
        AstNodeExpr* const outputExprp = m_loweringp->assembleResult(
            assertp, negated, result.finalCondp, signals, needMatch ? &matchExprp : nullptr);
        AstNodeExpr* const propertyImpliesFalsep
            = coverp && parts.isPropertyImplies
                  ? static_cast<AstNodeExpr*>(
                        new AstLogNot{flp, sampled(parts.triggerExprp->cloneTreePure(false))})
                  : nullptr;

        AstSenTree* const threadFailReplaySenTreep
            = signals.threadFailCountp ? senTreep->cloneTree(false) : nullptr;

        VL_DO_DANGLING(pushDeletep(senTreep), senTreep);
        if (disableExprUnlinked) VL_DO_DANGLING(pushDeletep(disableExprp), disableExprp);
        if (result.finalCondp && !result.finalCondp->backp()) pushDeletep(result.finalCondp);

        if (splitImplicationPasssp) {
            splitImplicationPassActions(assertAssertp, vacuityImplicationp, matchExprp,
                                        outputExprp);
        } else {
            attachActionHandlers(assertAssertp, matchExprp, threadFailReplaySenTreep,
                                 signals.threadFailCountp);
        }

        if (isCoverSeq && perMidSrcs.size() > 1) {
            // Clone AstCover (N-1) times, each gated by its own per-mid signal.
            // V3Assert sees N independent covers and emits N `if (cond_i) {coverinc;
            // userAction}` bodies; the shared AstCoverDecl bucket is incremented
            // per fire, matching IEEE "executed each time the sequence matches."
            // Clones reuse AstCover->propp's original SVA tree, but we overwrite
            // each clone's inner propp with the corresponding per-mid signal
            // BEFORE the next iterator step, so hasMultiCycleExpr() returns false
            // and processAssertion skips them on revisit.
            std::vector<AstCover*> coverList;
            coverList.push_back(coverp);
            for (size_t i = 1; i < perMidSrcs.size(); ++i) {
                AstCover* const clonep = coverp->cloneTree(false);
                coverp->addNextHere(clonep);
                coverList.push_back(clonep);
            }
            for (size_t i = 0; i < perMidSrcs.size(); ++i) {
                AstPropSpec* const clonePropSpecp = VN_CAST(coverList[i]->propp(), PropSpec);
                AstNode* const innerp = clonePropSpecp->propp();
                innerp->replaceWith(perMidSrcs[i]);
                VL_DO_DANGLING(pushDeletep(innerp), innerp);
            }
            // Discard the OR-collapsed fallback signal -- cover_sequence path
            // does not use it.
            VL_DO_DANGLING(outputExprp->deleteTree(), outputExprp);
        } else if (propertyImpliesFalsep) {
            // A cover of property `implies` observes two independent success sources: a false
            // left property for the current root attempt and a matching right property from an
            // earlier root attempt. They may coincide, so OR-reducing them into one Boolean
            // would lose one cover action. Use two cover nodes sharing the same cover bucket,
            // exactly as the multi-endpoint cover-sequence path above does.
            AstCover* const falseLeftCoverp = coverp->cloneTree(false);
            coverp->addNextHere(falseLeftCoverp);
            AstPropSpec* const falseLeftSpecp = VN_AS(falseLeftCoverp->propp(), PropSpec);
            AstNode* const falseLeftOldp = falseLeftSpecp->propp();
            falseLeftOldp->replaceWith(propertyImpliesFalsep);
            VL_DO_DANGLING(pushDeletep(falseLeftOldp), falseLeftOldp);

            AstNode* const innerPropp = propp->propp();
            innerPropp->replaceWith(outputExprp);
            VL_DO_DANGLING(pushDeletep(innerPropp), innerPropp);
            for (AstNodeExpr* const sp : perMidSrcs) pushDeletep(sp);
        } else {
            AstNode* const innerPropp = propp->propp();
            innerPropp->replaceWith(outputExprp);
            VL_DO_DANGLING(pushDeletep(innerPropp), innerPropp);
            // If we collected per-mid (N==1) but didn't clone, drop the spare.
            for (AstNodeExpr* const sp : perMidSrcs) pushDeletep(sp);
        }

        UINFO(4, "NFA converted assertion at " << flp << endl);

        if (dumpGraphLevel() >= 6) graph.m_graph.dumpDotFilePrefixed("assert-nfa");
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        VL_RESTORER(m_loweringp);
        VL_RESTORER(m_defaultClockingp);
        VL_RESTORER(m_defaultDisablep);
        m_modp = nodep;
        m_defaultClockingp = nullptr;
        m_defaultDisablep = nodep->defaultDisablep();
        SvaNfaLowering lowering{nodep};
        m_loweringp = &lowering;
        iterateChildren(nodep);
    }
    void visit(AstClocking* nodep) override {
        if (nodep->isDefault() && !m_defaultClockingp) m_defaultClockingp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstGenBlock* nodep) override {
        VL_RESTORER(m_defaultDisablep);
        m_defaultDisablep = nodep->defaultDisablep();
        iterateChildren(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_procedurep);
        m_procedurep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstDefaultDisable* nodep) override {}
    void visit(AstFell* nodep) override { visitSampledValue(nodep); }
    void visit(AstPast* nodep) override { visitSampledValue(nodep); }
    void visit(AstRose* nodep) override { visitSampledValue(nodep); }
    void visit(AstStable* nodep) override { visitSampledValue(nodep); }
    void visit(AstAssert* nodep) override { processAssertion(nodep); }
    void visit(AstCover* nodep) override { processAssertion(nodep); }
    void visit(AstRestrict* nodep) override {
        // Restrict property is ignored by simulators (IEEE 1800-2023 16.12.2).
        // Remove here so temporal SExpr don't leak to V3AssertPre.
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstAssertIntrinsic* nodep) override {}
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit AssertNfaVisitor(AstNetlist* nodep) { iterate(nodep); }
};

//######################################################################
// Top entry point

void V3AssertNfa::assertNfaAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":" << endl);
    { AssertNfaVisitor{nodep}; }
    V3Global::dumpCheckGlobalTree("assertnfa", 0, dumpTreeEitherLevel() >= 3);
}
