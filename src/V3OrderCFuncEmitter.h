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
    // Upper bound on fanout tests emitted into one helper function
    static constexpr size_t FANOUT_HELPER_TESTS = 1024;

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

    // A run of adjacent domains guarded and evaluated together
    struct PendingBatch final {
        AstNodeStmt* m_stmtsp = nullptr;  // The domains' exact predicate AstIfs, in order
        std::vector<AstIf*> m_ifps;  // Same AstIfs, indexed by position in the batch
        std::vector<std::vector<TriggerWord>> m_domainWords;  // Words read by each domain
        std::vector<TriggerWord> m_words;  // Union of words read by the batch
        bool m_cacheable = true;  // Exact predicates may move into a helper function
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
    static AstNodeExpr* wordGuardExpr(FileLine* const flp, const std::vector<TriggerWord>& words) {
        AstNodeExpr* guardp = nullptr;
        for (const TriggerWord& word : words) {
            AstNodeExpr* onep
                = new AstArraySel{flp, new AstVarRef{flp, word.m_vscp, VAccess::READ},
                                  static_cast<int>(word.m_index)};
            if (word.m_mask != ~uint64_t{0}) {
                onep
                    = new AstAnd{flp, new AstConst{flp, AstConst::Unsized64{}, word.m_mask}, onep};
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
        const std::string name = prefix + "__" + cvtToStr(m_funcNums[{scopep->modp(), prefix}]++);
        AstCFunc* const funcp = V3Sched::util::makeSubFunction(netlistp, name, m_slow);
        funcp->noLife(true);
        WordCaches caches;
        size_t ordinal = 0;
        for (const TriggerWord& word : words) {
            AstNodeExpr* const loadp
                = new AstArraySel{flp, new AstVarRef{flp, word.m_vscp, VAccess::READ},
                                  static_cast<int>(word.m_index)};
            AstVar* const varp = new AstVar{flp, VVarType::BLOCKTEMP,
                                            "__Vword" + cvtToStr(ordinal), loadp->dtypep()};
            ++ordinal;
            varp->funcLocal(true);
            varp->isInternal(true);
            varp->noReset(true);
            funcp->addVarsp(varp);
            AstVarScope* const localp = new AstVarScope{flp, scopep, varp};
            scopep->addVarsp(localp);
            const bool inserted = caches[word.m_vscp].emplace(word.m_index, localp).second;
            UASSERT_OBJ(inserted, batchp, "Batch trigger words must be unique");
            funcp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, localp, VAccess::WRITE}, loadp});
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

    // Unique suffix for a batch condition vector, shared across all emitters of a region
    static unsigned nextCondVectorNum(const std::string& tag) {
        static std::map<std::string, unsigned> s_nums;
        return s_nums[tag]++;
    }

    static AstVarScope* newLocalWord(AstCFunc* const funcp, AstScope* const scopep,
                                     FileLine* const flp, const std::string& name,
                                     AstNodeDType* const dtypep) {
        AstVar* const varp = new AstVar{flp, VVarType::BLOCKTEMP, name, dtypep};
        varp->funcLocal(true);
        varp->isInternal(true);
        varp->noReset(true);
        funcp->addVarsp(varp);
        AstVarScope* const vscp = new AstVarScope{flp, scopep, varp};
        scopep->addVarsp(vscp);
        return vscp;
    }

    // Trigger vectors remain unchanged while ordered logic executes, so which exact
    // predicates hold is known before the first of them is evaluated. Visit only the set
    // bits of the trigger words: each set bit marks, in one condition word per batch,
    // the domains whose predicates it satisfies. Batches then test single bits, and an
    // inactive batch costs one word test, independent of how many masks it holds.
    // Return the statements computing the condition words, and set 'condsp'.
    AstNodeStmt* buildFanout(const std::vector<PendingBatch>& batches, AstVarScope*& condsp) {
        AstNetlist* const netlistp = v3Global.rootp();
        AstScope* const scopep = netlistp->topScopep()->scopep();
        FileLine* const flp = batches.front().m_stmtsp->fileline();
        AstNodeDType* const wordDTypep
            = VN_AS(batches.front().m_words.front().m_vscp->dtypep()->skipRefp(),
                    UnpackArrayDType)
                  ->subDTypep();
        AstRange* const rangep = new AstRange{flp, static_cast<int>(batches.size() - 1), 0};
        AstUnpackArrayDType* const vecDTypep = new AstUnpackArrayDType{flp, wordDTypep, rangep};
        netlistp->typeTablep()->addTypesp(vecDTypep);
        condsp = scopep->createTemp(
            "__V" + m_tag + "BatchConds__" + cvtToStr(nextCondVectorNum(m_tag)), vecDTypep);
        condsp->varp()->isInternal(true);

        // Fanout entries per trigger word, in order of first use for stable output.
        // Within a word, key (batch, mask) -> domain bits of that batch.
        std::vector<const TriggerWord*> wordOrder;
        std::map<std::pair<const AstVarScope*, uint32_t>, size_t> wordSlot;
        std::vector<std::map<std::pair<size_t, uint64_t>, uint64_t>> entries;
        for (size_t batch = 0; batch < batches.size(); ++batch) {
            const PendingBatch& pending = batches[batch];
            for (size_t domain = 0; domain < pending.m_domainWords.size(); ++domain) {
                for (const TriggerWord& word : pending.m_domainWords[domain]) {
                    const auto pair = wordSlot.emplace(std::make_pair(word.m_vscp, word.m_index),
                                                       wordOrder.size());
                    if (pair.second) {
                        wordOrder.push_back(&word);
                        entries.emplace_back();
                    }
                    entries[pair.first->second][{batch, word.m_mask}] |= uint64_t{1} << domain;
                }
            }
        }

        const auto condSel = [&](size_t batch, VAccess access) {
            return new AstArraySel{flp, new AstVarRef{flp, condsp, access},
                                   static_cast<int>(batch)};
        };
        const auto word64 = [&](uint64_t value) {
            return new AstConst{flp, AstConst::Unsized64{}, value};
        };

        AstNodeStmt* stmtsp = nullptr;
        AstCFunc* funcp = nullptr;
        AstVarScope* localp = nullptr;
        size_t helperTests = 0;
        size_t nEntries = 0;
        const std::string prefix = "_" + m_tag + "_trigger_fanout";
        const auto newHelper = [&]() {
            const std::string name
                = prefix + "__" + cvtToStr(m_funcNums[{scopep->modp(), prefix}]++);
            funcp = V3Sched::util::makeSubFunction(netlistp, name, m_slow);
            funcp->noLife(true);
            localp = newLocalWord(funcp, scopep, flp, "__Vfword", wordDTypep);
            AstCCall* const callp = new AstCCall{flp, funcp};
            callp->dtypeSetVoid();
            stmtsp = AstNode::addNext(stmtsp, callp->makeStmt());
            helperTests = 0;
        };
        newHelper();
        for (size_t batch = 0; batch < batches.size(); ++batch) {
            funcp->addStmtsp(new AstAssign{flp, condSel(batch, VAccess::WRITE),
                                           new AstConst{flp, AstConst::DTyped{}, wordDTypep}});
        }
        for (size_t slot = 0; slot < wordOrder.size(); ++slot) {
            if (helperTests >= FANOUT_HELPER_TESTS) newHelper();
            const TriggerWord& word = *wordOrder[slot];
            funcp->addStmtsp(new AstAssign{
                flp, new AstVarRef{flp, localp, VAccess::WRITE},
                new AstArraySel{flp, new AstVarRef{flp, word.m_vscp, VAccess::READ},
                                static_cast<int>(word.m_index)}});
            AstIf* const anyp = new AstIf{flp, new AstVarRef{flp, localp, VAccess::READ}};
            for (const auto& entry : entries[slot]) {
                const size_t batch = entry.first.first;
                const uint64_t mask = entry.first.second;
                AstNodeStmt* const setp = new AstAssign{
                    flp, condSel(batch, VAccess::WRITE),
                    new AstOr{flp, condSel(batch, VAccess::READ), word64(entry.second)}};
                if (mask == ~uint64_t{0}) {
                    anyp->addThensp(setp);
                } else {
                    AstIf* const testp = new AstIf{
                        flp,
                        new AstAnd{flp, word64(mask), new AstVarRef{flp, localp, VAccess::READ}}};
                    testp->addThensp(setp);
                    anyp->addThensp(testp);
                }
            }
            funcp->addStmtsp(anyp);
            helperTests += entries[slot].size() + 1;
            nEntries += entries[slot].size();
        }
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger fanout batches", batches.size());
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger fanout words", wordOrder.size());
        V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger fanout entries", nEntries);
        return stmtsp;
    }

    // Emit a batch under its coarse guard, reading the trigger words directly
    AstNodeStmt* emitWordBatch(const PendingBatch& batch) {
        if (batch.m_cacheable) return cacheBatchWords(batch.m_stmtsp, batch.m_words);
        AstIf* const guardp
            = new AstIf{batch.m_stmtsp->fileline(),
                        wordGuardExpr(batch.m_stmtsp->fileline(), batch.m_words)};
        guardp->addThensp(batch.m_stmtsp);
        return guardp;
    }

    // Emit a batch whose exact predicates were precomputed into condition word 'index'
    AstNodeStmt* emitCondBatch(const PendingBatch& batch, size_t index,
                               AstVarScope* const condsp) {
        UASSERT_OBJ(batch.m_ifps.size() <= 64, batch.m_stmtsp, "Batch exceeds condition word");
        for (size_t domain = 0; domain < batch.m_ifps.size(); ++domain) {
            AstIf* const ifp = batch.m_ifps[domain];
            FileLine* const flp = ifp->fileline();
            AstNodeExpr* const oldp = ifp->condp()->unlinkFrBack();
            VL_DO_DANGLING(oldp->deleteTree(), oldp);
            ifp->condp(new AstAnd{
                flp, new AstConst{flp, AstConst::Unsized64{}, uint64_t{1} << domain},
                new AstArraySel{flp, new AstVarRef{flp, condsp, VAccess::READ},
                                static_cast<int>(index)}});
        }
        PendingBatch condBatch;
        condBatch.m_stmtsp = batch.m_stmtsp;
        condBatch.m_cacheable = batch.m_cacheable;
        condBatch.m_words.push_back({condsp, static_cast<uint32_t>(index), ~uint64_t{0}});
        return emitWordBatch(condBatch);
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
        // Statements are collected first: the condition vector is sized by the batch count.
        std::vector<PendingBatch> batches;
        // Output in order: a statement, or (nullptr, index into 'batches')
        std::vector<std::pair<AstNodeStmt*, size_t>> items;
        PendingBatch current;
        size_t guardedDomains = 0;
        size_t guardGroups = 0;
        const auto flushBatch = [&]() {
            if (!current.m_stmtsp) return;
            if (current.m_ifps.size() >= WORD_GUARD_MIN_DOMAINS) {
                size_t maskedWords = 0;
                for (const TriggerWord& word : current.m_words) {
                    if (word.m_mask != ~uint64_t{0}) ++maskedWords;
                }
                V3Stats::addStatSum("Scheduling, '" + m_tag + "' trigger word guard masked loads",
                                    maskedWords);
                guardedDomains += current.m_ifps.size();
                ++guardGroups;
                items.emplace_back(nullptr, batches.size());
                batches.push_back(std::move(current));
            } else {
                items.emplace_back(current.m_stmtsp, 0);
            }
            current = PendingBatch{};
        };
        for (DomainCall& domain : domains) {
            if (domain.m_words.empty()) {
                flushBatch();
                items.emplace_back(domain.m_ifp, 0);
                continue;
            }
            if (current.m_ifps.size() >= WORD_GUARD_BATCH_SIZE) flushBatch();
            current.m_stmtsp = AstNode::addNext(current.m_stmtsp,
                                                static_cast<AstNodeStmt*>(domain.m_ifp));
            current.m_ifps.push_back(domain.m_ifp);
            current.m_cacheable &= domain.m_cacheable;
            for (const TriggerWord& word : domain.m_words) {
                bool seen = false;
                for (TriggerWord& existing : current.m_words) {
                    if (existing.m_vscp == word.m_vscp && existing.m_index == word.m_index) {
                        existing.m_mask |= word.m_mask;
                        seen = true;
                        break;
                    }
                }
                if (!seen) current.m_words.push_back(word);
            }
            current.m_domainWords.push_back(std::move(domain.m_words));
        }
        flushBatch();
        AstNodeStmt* stmtsp = nullptr;
        AstVarScope* condsp = nullptr;
        if (v3Global.opt.fTriggerFanout() && !batches.empty()) {
            stmtsp = buildFanout(batches, condsp);
        }
        for (const auto& item : items) {
            if (item.first) {
                stmtsp = AstNode::addNext(stmtsp, item.first);
            } else if (condsp) {
                stmtsp = AstNode::addNext(stmtsp,
                                          emitCondBatch(batches[item.second], item.second, condsp));
            } else {
                stmtsp = AstNode::addNext(stmtsp, emitWordBatch(batches[item.second]));
            }
        }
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
