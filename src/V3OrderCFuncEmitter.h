// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Block code ordering
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
//
//  Class used to construct AstCFuncs from a sequence of OrderLogicVertex's
//
//*************************************************************************

#ifndef VERILATOR_V3ORDERCFUNCEMITTER_H_
#define VERILATOR_V3ORDERCFUNCEMITTER_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3Ast.h"
#include "V3Graph.h"
#include "V3OrderGraph.h"
#include "V3Sched.h"
#include "V3Stats.h"

#include <limits>
#include <map>
#include <vector>

class V3OrderCFuncEmitter final {
    static constexpr size_t WORD_GUARD_BATCH_SIZE = 64;
    static constexpr size_t WORD_GUARD_MIN_DOMAINS = 8;

    struct TriggerWord final {
        AstVarScope* m_vscp;
        uint32_t m_index;
        uint64_t m_mask;
    };

    struct DomainCall final {
        AstIf* m_ifp;
        std::vector<TriggerWord> m_words;
        bool m_cacheable;
    };

    using WordCaches = std::map<const AstVarScope*, std::map<uint32_t, AstVarScope*>>;

    class WordCacheVisitor final : public VNVisitor {
        const WordCaches& m_caches;
        size_t m_replacements = 0;

        void visit(AstArraySel* const nodep) override {
            AstVarRef* const refp = VN_CAST(nodep->fromp(), VarRef);
            AstConst* const indexp = VN_CAST(nodep->bitp(), Const);
            if (refp && indexp) {
                const auto variable = m_caches.find(refp->varScopep());
                if (variable != m_caches.end()) {
                    const auto word = variable->second.find(indexp->toUInt());
                    if (word != variable->second.end()) {
                        UASSERT_OBJ(refp->access() == VAccess::READ, nodep,
                                    "Ordered logic must only read its trigger vector");
                        nodep->replaceWith(
                            new AstVarRef{nodep->fileline(), word->second, VAccess::READ});
                        pushDeletep(nodep);
                        ++m_replacements;
                        return;
                    }
                }
            }
            iterateChildren(nodep);
        }
        void visit(AstNode* const nodep) override { iterateChildren(nodep); }

        WordCacheVisitor(AstNode* const nodep, const WordCaches& caches)
            : m_caches{caches} {
            iterateAndNextNull(nodep);
        }

    public:
        static size_t apply(AstNode* const nodep, const WordCaches& caches) {
            WordCacheVisitor visitor{nodep, caches};
            return visitor.m_replacements;
        }
    };

    // Name component to add to function - must be unique
    const std::string m_tag;
    // True if creating slow functions
    const bool m_slow;
    // Whether to split functions
    const bool m_split = v3Global.opt.outputSplitCFuncs();
    // Size of code emitted so in the current function - for splitting
    size_t m_size = 0;
    // Maximum size of code per function
    const size_t m_splitSize = []() -> size_t {
        // Don't want to split with procCFuncs
        if (v3Global.opt.profCFuncs()) return std::numeric_limits<size_t>::max();
        // Otherwise split at the specified size (- 1, so we can do >= comparison)
        if (const size_t limit = v3Global.opt.outputSplitCFuncs()) return limit - 1;
        return std::numeric_limits<size_t>::max();
    }();
    // Current function being populated
    AstCFunc* m_funcp = nullptr;
    // Function ordinals to ensure unique names
    std::map<std::pair<AstNodeModule*, std::string>, unsigned> m_funcNums;
    // The resulting ordered CFuncs with the trigger conditions needed to call them
    std::vector<std::pair<AstCFunc*, AstSenTree*>> m_result;

    // Append the trigger-vector words read by the given sensitivity tree.  These trees are
    // produced by TriggerKit::newTriggerSenTree as mask-and-array-select expressions.  Return
    // false for any other shape so callers can retain the original exact checking path.
    static bool appendTriggerWords(const AstSenTree* const senTreep,
                                   std::vector<TriggerWord>& wordsp) {
        std::vector<TriggerWord> newWords;
        for (const AstSenItem* senp = senTreep->sensesp(); senp;
             senp = VN_AS(senp->nextp(), SenItem)) {
            if (senp->edgeType() != VEdgeType::ET_TRUE) return false;
            const AstNodeExpr* wordp = senp->sensp();
            uint64_t mask = ~uint64_t{0};
            if (const AstAnd* const andp = VN_CAST(wordp, And)) {
                const AstConst* const maskp = VN_CAST(andp->lhsp(), Const);
                if (!maskp) return false;
                mask = maskp->toUQuad();
                wordp = andp->rhsp();
            }
            // Constant folding removes an all-ones mask from a full-word read.
            const AstArraySel* const aselp = VN_CAST(wordp, ArraySel);
            if (!aselp) return false;
            const AstVarRef* const refp = VN_CAST(aselp->fromp(), VarRef);
            const AstConst* const indexp = VN_CAST(aselp->bitp(), Const);
            if (!refp || !refp->varScopep() || !indexp) return false;
            const TriggerWord word{refp->varScopep(), indexp->toUInt(), mask};
            bool seen = false;
            for (TriggerWord& existing : newWords) {
                if (existing.m_vscp == word.m_vscp && existing.m_index == word.m_index) {
                    existing.m_mask |= word.m_mask;
                    seen = true;
                    break;
                }
            }
            if (!seen) newWords.push_back(word);
        }
        if (newWords.empty()) return false;
        for (const TriggerWord& word : newWords) {
            bool seen = false;
            for (TriggerWord& existing : wordsp) {
                if (existing.m_vscp == word.m_vscp && existing.m_index == word.m_index) {
                    existing.m_mask |= word.m_mask;
                    seen = true;
                    break;
                }
            }
            if (!seen) wordsp.push_back(word);
        }
        return true;
    }

    // Only bits tested by the batch can activate its guard. Unrelated bits in the same
    // trigger words must not force the helper to check every exact predicate.
    static AstNodeExpr* wordGuardExpr(FileLine* const flp,
                                      const std::vector<TriggerWord>& words) {
        AstNodeExpr* guardp = nullptr;
        for (const TriggerWord& word : words) {
            AstNodeExpr* onep
                = new AstArraySel{flp, new AstVarRef{flp, word.m_vscp, VAccess::READ},
                                  static_cast<int>(word.m_index)};
            if (word.m_mask != ~uint64_t{0}) {
                onep = new AstAnd{flp, new AstConst{flp, AstConst::Unsized64{}, word.m_mask}, onep};
            }
            guardp = guardp ? static_cast<AstNodeExpr*>(new AstOr{flp, guardp, onep}) : onep;
        }
        UASSERT(guardp, "Trigger-word guard must contain at least one word");
        return guardp;
    }

    // Trigger vectors remain unchanged while ordered logic executes. Capture the batch's
    // words once, so calls between exact predicates cannot force repeated loads through
    // the model pointer. The original exact masks and call order remain in the helper.
    AstNodeStmt* cacheBatchWords(AstNodeStmt* const batchp,
                                const std::vector<TriggerWord>& words) {
        AstNetlist* const netlistp = v3Global.rootp();
        AstScope* const scopep = netlistp->topScopep()->scopep();
        FileLine* const flp = batchp->fileline();
        const std::string prefix = "_" + m_tag + "_trigger_word_batch";
        const std::string name
            = prefix + "__" + cvtToStr(m_funcNums[{scopep->modp(), prefix}]++);
        AstCFunc* const funcp = V3Sched::util::makeSubFunction(netlistp, name, m_slow);
        funcp->noLife(true);
        WordCaches caches;
        size_t ordinal = 0;
        for (const TriggerWord& word : words) {
            AstNodeExpr* const loadp
                = new AstArraySel{flp, new AstVarRef{flp, word.m_vscp, VAccess::READ},
                                  static_cast<int>(word.m_index)};
            AstVar* const varp = new AstVar{flp, VVarType::BLOCKTEMP,
                                          "__Vword" + cvtToStr(ordinal),
                                          loadp->dtypep()};
            ++ordinal;
            varp->funcLocal(true);
            varp->isInternal(true);
            varp->noReset(true);
            funcp->addVarsp(varp);
            AstVarScope* const localp = new AstVarScope{flp, scopep, varp};
            scopep->addVarsp(localp);
            const bool inserted = caches[word.m_vscp].emplace(word.m_index, localp).second;
            UASSERT_OBJ(inserted, batchp, "Batch trigger words must be unique");
            funcp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, localp, VAccess::WRITE}, loadp});
        }
        // The call site already checks the coarse guard. Keep only the exact
        // predicates here; the captured words remain unchanged throughout the batch.
        const size_t replacements = WordCacheVisitor::apply(batchp, caches);
        UASSERT_OBJ(replacements >= words.size(), batchp,
                    "Every captured trigger word must occur in an exact predicate");
        funcp->addStmtsp(batchp);
        // V3DepthBlock captures these locals when splitting the completed function.
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger word cache functions", 1);
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger word cache loads", words.size());
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger word cache reads reused",
                           replacements - words.size());
        AstCCall* const callp = new AstCCall{flp, funcp};
        callp->dtypeSetVoid();
        // Skip the helper call entirely for an inactive batch. The helper still
        // captures immutable words and retains its original exact predicates.
        AstIf* const outerp = new AstIf{flp, wordGuardExpr(flp, words)};
        outerp->addThensp(callp->makeStmt());
        return outerp;
    }

    // Create a unique name for a new function
    std::string cfuncName(FileLine* flp, AstScope* scopep, AstNodeModule* modp,
                          AstSenTree* domainp) {
        std::string name = "_" + m_tag;
        name += domainp->isMulti() ? "_comb" : "_sequent";
        name += "__" + scopep->nameDotless();
        name += "__" + std::to_string(m_funcNums[{modp, name}]++);
        if (v3Global.opt.profCFuncs()) name += "__PROF__" + flp->profileFuncname();
        return name;
    }

public:
    // CONSTRUCTOR
    V3OrderCFuncEmitter(const std::string& tag, bool slow)
        : m_tag{tag}
        , m_slow{slow} {}
    VL_UNCOPYABLE(V3OrderCFuncEmitter);
    VL_UNMOVABLE(V3OrderCFuncEmitter);

    // Force the creation of a new function
    void forceNewFunction() {
        m_size = 0;
        m_funcp = nullptr;
    }

    // Retrieve list of statements which when executed will call the constructed functions
    AstNodeStmt* getStmts() {
        std::vector<DomainCall> domains;
        AstSenTree* prevSenTreep = nullptr;
        // Call each function under an AstIf that checks for the trigger condition
        for (const auto& pair : m_result) {
            AstCFunc* const cfuncp = pair.first;
            AstSenTree* senTreep = pair.second;
            // Create a new AstIf if the trigger is different
            if (senTreep != prevSenTreep) {
                prevSenTreep = senTreep;
                // Build the exact predicate first: constant folding can remove
                // zero-mask words from the sensitivity tree.
                AstIf* const ifp = V3Sched::util::createIfFromSenTree(senTreep);
                std::vector<TriggerWord> words;
                if (!appendTriggerWords(senTreep, words)) words.clear();
                domains.push_back({ifp, std::move(words), true});
            }
            // Keep process-sensitive calls in their original caller, preserving process
            // ownership and the RNG context established by that caller.
            domains.back().m_cacheable &= !cfuncp->needProcess();
            // Call function when triggered
            AstCCall* const callp = new AstCCall{cfuncp->fileline(), cfuncp};
            callp->dtypeSetVoid();
            domains.back().m_ifp->addThensp(callp->makeStmt());
        }

        // Batch adjacent domains under a coarse whole-word guard.  On a sparse trigger vector
        // this skips most of the exact mask checks while preserving their order and semantics.
        AstNodeStmt* stmtsp = nullptr;
        AstNodeStmt* batchp = nullptr;
        std::vector<TriggerWord> batchWords;
        size_t batchDomains = 0;
        bool batchCacheable = true;
        size_t guardedDomains = 0;
        size_t guardGroups = 0;
        const auto flushBatch = [&]() {
            if (!batchp) return;
            if (batchDomains >= WORD_GUARD_MIN_DOMAINS) {
                size_t maskedWords = 0;
                for (const TriggerWord& word : batchWords) {
                    if (word.m_mask != ~uint64_t{0}) ++maskedWords;
                }
                V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger word guard masked loads",
                                   maskedWords);
                if (batchCacheable) {
                    stmtsp = AstNode::addNext(stmtsp, cacheBatchWords(batchp, batchWords));
                } else {
                    AstIf* const guardp = new AstIf{
                        batchp->fileline(), wordGuardExpr(batchp->fileline(), batchWords)};
                    guardp->addThensp(batchp);
                    stmtsp = AstNode::addNext(stmtsp, guardp);
                }
                guardedDomains += batchDomains;
                ++guardGroups;
            } else {
                stmtsp = AstNode::addNext(stmtsp, batchp);
            }
            batchp = nullptr;
            batchWords.clear();
            batchDomains = 0;
            batchCacheable = true;
        };
        for (DomainCall& domain : domains) {
            if (domain.m_words.empty()) {
                flushBatch();
                stmtsp = AstNode::addNext(stmtsp, domain.m_ifp);
                continue;
            }
            if (batchDomains >= WORD_GUARD_BATCH_SIZE) flushBatch();
            batchp = AstNode::addNext(batchp, domain.m_ifp);
            ++batchDomains;
            batchCacheable &= domain.m_cacheable;
            for (const TriggerWord& word : domain.m_words) {
                bool seen = false;
                for (TriggerWord& existing : batchWords) {
                    if (existing.m_vscp == word.m_vscp && existing.m_index == word.m_index) {
                        existing.m_mask |= word.m_mask;
                        seen = true;
                        break;
                    }
                }
                if (!seen) batchWords.push_back(word);
            }
        }
        flushBatch();
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger word guard groups", guardGroups);
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger domains word guarded",
                            guardedDomains);
        // Result is now spent, reset the emitter state
        m_result.clear();
        forceNewFunction();
        // Return the list of statement
        return stmtsp;
    }

    // Emit one logic vertex
    void emitLogic(const OrderLogicVertex* lVtxp) {
        // Sensitivity domain of logic we are emitting
        AstSenTree* const domainp = lVtxp->domainp();
        // We are move the logic into a CFunc
        AstNode* const logicp = lVtxp->nodep();
        // If the logic is a procedure, we need to do a few special things
        AstNodeProcedure* const procp = VN_CAST(logicp, NodeProcedure);

        // Some properties to consider
        const bool suspendable = procp && procp->isSuspendable();
        const bool needProcess = procp && procp->needProcess();
        // TODO: This is a bit muddy: 'initial forever @(posedge clk) begin ... end' is a fancy
        //       way of saying always @(posedge clk), so it might be quite hot...
        //       Also, if m_funcp is slow, but this one isn't we should force a new function
        const bool slow = m_slow && !(suspendable && VN_IS(procp, Always));

        // Put suspendable processes into individual functions on their own
        if (suspendable) forceNewFunction();
        // When profCFuncs, create a new function for each logic vertex
        if (v3Global.opt.profCFuncs()) forceNewFunction();
        // If the new domain is different, force a new function as it needs to be called separately
        if (!m_result.empty() && m_result.back().second != domainp) forceNewFunction();

        // Process procedures per statement, so we can split CFuncs within procedures.
        // Everything else is handled as a unit.
        AstNode* const headp = [&]() -> AstNode* {
            if (!procp) return logicp->unlinkFrBack();  // Not a procedure, handle as a unit
            AstNode* const stmtsp = procp->stmtsp();
            UASSERT_OBJ(stmtsp, procp, "Empty process should have been deleted earlier");
            stmtsp->unlinkFrBackWithNext();
            // 'procp' is no longer needed but the OrderGraph still references
            // it (for debug dump). It will get deleted when deleting the
            // AstActives in V3Order.
            return stmtsp;
        }();
        // Process each statement in the list starting at headp
        for (AstNode *currp = headp, *nextp; currp; currp = nextp) {
            nextp = currp->nextp();
            // Unlink the current statement from the next statement (if any)
            if (nextp) nextp->unlinkFrBackWithNext();
            // Split the function if too large, but don't split suspendable processes
            if (!suspendable && m_size >= m_splitSize) forceNewFunction();
            // Create a new function if we don't have a current one
            if (!m_funcp) {
                UASSERT_OBJ(!m_size, currp, "Should have used forceNewFunction");
                FileLine* const flp = currp->fileline();
                AstScope* const scopep = lVtxp->scopep();
                AstNodeModule* const modp = scopep->modp();
                const std::string name = cfuncName(flp, scopep, modp, domainp);
                m_funcp = new AstCFunc{flp, name, scopep, suspendable ? "VlCoroutine" : ""};
                if (needProcess) m_funcp->setNeedProcess();
                m_funcp->isStatic(false);
                m_funcp->isLoose(true);
                m_funcp->slow(slow);
                scopep->addBlocksp(m_funcp);
                // Record function and sensitivity to call it with
                m_result.emplace_back(m_funcp, domainp);
            }
            // Add the code to the current function
            m_funcp->addStmtsp(currp);
            // If splitting, add in the size of the code we just added
            if (m_split) m_size += currp->nodeCount();
        }
        // Put suspendable processes into individual functions on their own
        if (suspendable) forceNewFunction();
    }
};

#endif  // Guard
