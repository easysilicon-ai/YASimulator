// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Functional coverage implementation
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
// FUNCTIONAL COVERAGE TRANSFORMATIONS:
//      For each covergroup (AstClass with isCovergroup()):
//          For each coverpoint (AstCoverpoint):
//              Generate member variable for VerilatedCoverpoint
//              Generate initialization in constructor
//              Generate sample code in sample() method
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Covergroup.h"

#include "V3Const.h"
#include "V3File.h"
#include "V3MemberMap.h"

#include <set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################
// Functional coverage visitor

class CoverBinItemSubstituter final : public VNVisitor {
    AstNodeExpr* const m_valuep;
    bool m_unsupported = false;

    void visit(AstLambdaArgRef* nodep) override {
        if (nodep->index()) {
            m_unsupported = true;
            return;
        }
        nodep->replaceWith(m_valuep->cloneTree(false));
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    CoverBinItemSubstituter(AstNodeExpr* exprp, AstNodeExpr* valuep)
        : m_valuep{valuep} {
        iterate(exprp);
    }
    bool unsupported() const { return m_unsupported; }
};

class FunctionalCoverageVisitor final : public VNVisitor {
    // NODE STATE
    // Entire netlist:
    //  AstCoverpoint::user1p()  -> AstVar*.  Previous-value variable for transition bins
    const VNUser1InUse m_inuser1;

    // STATE
    AstClass* m_covergroupp = nullptr;  // Current covergroup being processed
    AstClass* m_enclosingClassp = nullptr;  // Class lexically enclosing the covergroup, if any
    AstVar* m_embeddedVarp = nullptr;  // Embedded covergroup member of m_enclosingClassp, if any
    AstFunc* m_sampleFuncp = nullptr;  // Current sample() function
    AstFunc* m_constructorp = nullptr;  // Current constructor
    std::vector<AstCoverpoint*> m_coverpoints;  // Coverpoints in current covergroup
    std::map<std::string, AstCoverpoint*> m_coverpointMap;  // Name -> coverpoint for fast lookup
    std::map<AstCoverpoint*, AstVar*> m_prevValidVars;  // Transition previous-sample validity
    std::vector<AstCoverCross*> m_coverCrosses;  // Cross coverage items in current covergroup
    std::map<AstCoverBin*, AstWith*> m_binFilters;  // Bin value filters detached during lowering

    struct EmbeddedEventTrigger final {
        FileLine* eventFl;  // Clocking-event source location
        AstVar* baseVarp;  // Base enclosing-class member in the event expression
        AstVar* memberVarp;  // Selected member in a 'base.member' expression, or nullptr
        VEdgeType edgeType;  // Clocking-event edge qualifier
        AstVar* prevVarp;  // Member containing the previous event value, or nullptr
        EmbeddedEventTrigger(FileLine* eventFl, AstVar* baseVarp, AstVar* memberVarp,
                             VEdgeType edgeType)
            : eventFl{eventFl}
            , baseVarp{baseVarp}
            , memberVarp{memberVarp}
            , edgeType{edgeType}
            , prevVarp{nullptr} {}
    };

    std::set<std::string> m_crossedCpNames;  // Coverpoints referenced by a cross
    std::vector<AstVar*> m_cpVars;  // VlCoverpoint member, one per coverpoint
    std::vector<AstVar*> m_crossVars;  // VlCoverCross member, one per cross
    std::map<std::string, AstVar*> m_cpVarMap;  // Coverpoint name -> its VlCoverpoint member
    std::map<int, AstCDType*> m_vlCoverpointTypes;  // hit-list bound K -> "VlCoverpointT<K>" type
    AstCDType* m_vlCoverCrossDTypep = nullptr;  // Shared "VlCoverCross" C++ member type
    AstVar* m_registryVarp = nullptr;  // Per-type instance registry in the class package
    AstVar* m_instanceVarp = nullptr;  // RAII registration for this covergroup instance
    AstVar* m_enclosingHandlep = nullptr;  // Embedded covergroup's enclosing-object pointer
    uint32_t m_binIffIndex = 0;  // Unique per-covergroup member name for bin iff snapshots
    uint32_t m_binBoundIndex = 0;  // Unique per-covergroup frozen bin-bound member name
    uint32_t m_transitionSeqIndex = 0;  // Unique per-covergroup transition prefix state
    uint32_t m_transitionHitIndex = 0;  // Unique per-covergroup transition match flag

    VMemberMap m_memberMap;  // Member names cached for fast lookup

    // METHODS
    void processCovergroup() {
        UINFO(4, "Processing covergroup: " << m_covergroupp->name() << " with "
                                           << m_coverpoints.size() << " coverpoints and "
                                           << m_coverCrosses.size() << " crosses");

        m_crossedCpNames.clear();
        m_cpVars.clear();
        m_crossVars.clear();
        m_binIffIndex = 0;
        m_binBoundIndex = 0;
        m_transitionSeqIndex = 0;
        m_transitionHitIndex = 0;
        m_cpVarMap.clear();
        m_prevValidVars.clear();
        m_binFilters.clear();
        m_registryVarp = nullptr;
        m_instanceVarp = nullptr;

        for (AstCoverpoint* const coverpointp : m_coverpoints) {
            for (AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
                AstCoverBin* const cbinp = VN_AS(binp, CoverBin);
                for (AstNode *rangep = cbinp->rangesp(), *nextp; rangep; rangep = nextp) {
                    nextp = rangep->nextp();
                    if (AstWith* const withp = VN_CAST(rangep, With)) {
                        UASSERT_OBJ(!m_binFilters.count(cbinp), cbinp,
                                    "Multiple filters on a cover bin");
                        m_binFilters.emplace(cbinp, withp);
                        withp->unlinkFrBack();
                    }
                }
            }
        }

        // Scan every cross item to record its feeding coverpoint.  V3LinkParse already
        // synthesized a coverpoint for each standard bare-variable cross item.
        for (AstCoverCross* crossp : m_coverCrosses) {
            for (AstNode* itemp = crossp->itemsp(); itemp; itemp = itemp->nextp()) {
                const AstCoverpointRef* const refp = VN_AS(itemp, CoverpointRef);
                if (refp->exprp()) continue;  // Hierarchical ref: dropped in generateCrossCode.
                UASSERT_OBJ(m_coverpointMap.count(refp->name()), refp,
                            "Cross item has no coverpoint after LinkParse");
                m_crossedCpNames.insert(refp->name());
            }
        }

        // For each coverpoint, generate sampling code
        for (AstCoverpoint* cpp : m_coverpoints) generateCoverpointCode(cpp);

        // For each cross, generate sampling code
        for (AstCoverCross* crossp : m_coverCrosses) generateCrossCode(crossp);

        generateSamplingControl();
        generateInstanceNaming();

        // Generate coverage computation code (even for empty covergroups).  Bin registration
        // with the coverage database is handled per coverpoint/cross by their runtime
        // registerBins() calls (emitted in generateCoverpoint/generateCross).

        generateTypeRegistry();
        generateCoverageComputationCode();
        for (const auto& entry : m_binFilters)
            VL_DO_DANGLING(pushDeletep(entry.second), entry.second);
        m_binFilters.clear();
    }

    void generateSamplingControl() {
        FileLine* const fl = m_covergroupp->fileline();
        AstVar* const activeVarp
            = new AstVar{fl, VVarType::MEMBER, "__VcgActive", m_covergroupp->findBitDType()};
        m_covergroupp->addMembersp(activeVarp);
        m_constructorp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, activeVarp, VAccess::WRITE},
                                                new AstConst{fl, AstConst::BitTrue{}}});

        m_memberMap.clear();
        AstFunc* const startp = VN_CAST(m_memberMap.findMember(m_covergroupp, "start"), Func);
        AstFunc* const stopp = VN_CAST(m_memberMap.findMember(m_covergroupp, "stop"), Func);
        UASSERT_OBJ(startp && stopp, m_covergroupp, "Covergroup sampling methods missing");
        startp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, activeVarp, VAccess::WRITE},
                                        new AstConst{fl, AstConst::BitTrue{}}});
        stopp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, activeVarp, VAccess::WRITE},
                                       new AstConst{fl, AstConst::BitFalse{}}});

        AstNode* firstBodyp = m_sampleFuncp->stmtsp();
        while (VN_IS(firstBodyp, Var)) firstBodyp = firstBodyp->nextp();
        if (firstBodyp) {
            AstNode* const bodyp = firstBodyp->unlinkFrBackWithNext();
            m_sampleFuncp->addStmtsp(
                new AstIf{fl, new AstVarRef{fl, activeVarp, VAccess::READ}, bodyp});
        }
    }

    void generateInstanceNaming() {
        m_memberMap.clear();
        AstFunc* const funcp
            = VN_CAST(m_memberMap.findMember(m_covergroupp, "set_inst_name"), Func);
        UASSERT_OBJ(funcp, m_covergroupp, "Covergroup instance naming method missing");
        FileLine* const fl = funcp->fileline();
        AstVar* const nameVarp = VN_AS(funcp->stmtsp(), Var);
        for (AstVar* const varp : m_cpVars) {
            AstCStmt* const stmtp = new AstCStmt{fl};
            stmtp->add(memberRef(fl, varp));
            stmtp->add(".setInstanceName(");
            stmtp->add(new AstVarRef{fl, nameVarp, VAccess::READ});
            stmtp->add(");");
            funcp->addStmtsp(stmtp);
        }
        for (AstVar* const varp : m_crossVars) {
            AstCStmt* const stmtp = new AstCStmt{fl};
            stmtp->add(memberRef(fl, varp));
            stmtp->add(".setInstanceName(");
            stmtp->add(new AstVarRef{fl, nameVarp, VAccess::READ});
            stmtp->add(");");
            funcp->addStmtsp(stmtp);
        }
    }

    void generateTypeRegistry() {
        FileLine* const fl = m_covergroupp->fileline();
        m_memberMap.clear();
        AstVar* const optionVarp = VN_CAST(m_memberMap.findMember(m_covergroupp, "option"), Var);
        UASSERT_OBJ(optionVarp, m_covergroupp, "Covergroup options member missing");
        AstCDType* const registryTypep = new AstCDType{fl, "VlCovergroupRegistry"};
        AstCDType* const instanceTypep = new AstCDType{fl, "VlCovergroupInstance"};
        v3Global.rootp()->typeTablep()->addTypesp(registryTypep);
        v3Global.rootp()->typeTablep()->addTypesp(instanceTypep);
        m_registryVarp = new AstVar{fl, VVarType::MEMBER, "__VcgRegistry", registryTypep};
        m_registryVarp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_covergroupp->addStmtsp(m_registryVarp);
        m_instanceVarp = new AstVar{fl, VVarType::MEMBER, "__VcgInstance", instanceTypep};
        m_covergroupp->addMembersp(m_instanceVarp);

        AstCStmt* const regp = new AstCStmt{fl};
        regp->add(memberRef(fl, m_instanceVarp));
        regp->add(".attach(&");
        regp->add(new AstVarRef{fl, m_registryVarp, VAccess::READ});
        regp->add(", {");
        bool first = true;
        for (AstVar* const varp : m_cpVars) {
            if (!first) regp->add(", ");
            regp->add("&");
            regp->add(memberRef(fl, varp));
            first = false;
        }
        for (AstVar* const varp : m_crossVars) {
            if (!first) regp->add(", ");
            regp->add("&");
            regp->add(memberRef(fl, varp));
            first = false;
        }
        regp->add("}, &");
        regp->add(optionFieldRef(fl, optionVarp, "weight", VAccess::READ));
        regp->add(", &");
        regp->add(optionFieldRef(fl, optionVarp, "goal", VAccess::READ));
        regp->add(");");
        m_constructorp->addStmtsp(regp);
        if (m_covergroupp->cgPerInstance()) {
            AstCStmt* const namep = new AstCStmt{fl};
            namep->add("const std::string __VcgName = ");
            namep->add(new AstVarRef{fl, m_registryVarp, VAccess::READ});
            namep->add(".nextName(\"" + m_covergroupp->name() + "\");");
            m_constructorp->addStmtsp(namep);
            for (AstVar* const varp : m_cpVars) {
                AstCStmt* const stmtp = new AstCStmt{fl};
                stmtp->add(memberRef(fl, varp));
                stmtp->add(".setInstanceName(__VcgName);");
                m_constructorp->addStmtsp(stmtp);
            }
            for (AstVar* const varp : m_crossVars) {
                AstCStmt* const stmtp = new AstCStmt{fl};
                stmtp->add(memberRef(fl, varp));
                stmtp->add(".setInstanceName(__VcgName);");
                m_constructorp->addStmtsp(stmtp);
            }
        }
    }

    static constexpr int COVER_BINS_LIMIT
        = 1000;  // Sanity limit to avoid hangs from e.g. signed underflow

    static V3Number enumSizedValue(FileLine* const fl, const AstEnumDType* const enumDtp,
                                   const V3Number& value) {
        V3Number result{fl, enumDtp->width(), 0};
        result.opAssign(value);
        result.isSigned(false);
        return result;
    }

    static std::set<V3Number> enumValueSet(const AstEnumDType* const enumDtp) {
        std::set<V3Number> values;
        for (const AstEnumItem* itemp = enumDtp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), EnumItem)) {
            const AstConst* const constp = VN_AS(itemp->valuep(), Const);
            values.emplace(enumSizedValue(constp->fileline(), enumDtp, constp->num()));
        }
        return values;
    }

    static void validateEnumBinValue(const AstCoverpoint* const coverpointp,
                                     const AstCoverBin* const binp,
                                     const AstEnumDType* const enumDtp,
                                     const std::set<V3Number>& enumValues,
                                     const AstConst* const valuep) {
        const V3Number value = enumSizedValue(valuep->fileline(), enumDtp, valuep->num());
        if (enumValues.find(value) != enumValues.end()) return;
        valuep->v3error("Bin value '" << value.ascii(true, true) << "' in " << binp->prettyNameQ()
                                      << " does not belong to enum " << enumDtp->prettyDTypeNameQ()
                                      << " used by coverpoint " << coverpointp->prettyNameQ()
                                      << " (IEEE 1800-2023 19.5).");
    }

    static void validateEnumBins(const AstCoverpoint* const coverpointp) {
        const AstEnumDType* const enumDtp
            = VN_CAST(coverpointp->exprp()->dtypep()->skipRefToEnump(), EnumDType);
        if (!enumDtp) return;
        const std::set<V3Number> enumValues = enumValueSet(enumDtp);

        for (const AstNode* nodep = coverpointp->binsp(); nodep; nodep = nodep->nextp()) {
            const AstCoverBin* const binp = VN_AS(nodep, CoverBin);
            // Wildcard patterns describe sets of enum encodings and need not themselves be
            // enum members. Default and automatic bins have no explicit value list to check.
            if (binp->isWildcard()) continue;
            for (const AstNode* valuep = binp->rangesp(); valuep; valuep = valuep->nextp()) {
                if (const AstConst* const constp = VN_CAST(valuep, Const)) {
                    validateEnumBinValue(coverpointp, binp, enumDtp, enumValues, constp);
                } else if (const AstInsideRange* const rangep = VN_CAST(valuep, InsideRange)) {
                    if (const AstConst* const constp = VN_CAST(rangep->lhsp(), Const))
                        validateEnumBinValue(coverpointp, binp, enumDtp, enumValues, constp);
                    if (const AstConst* const constp = VN_CAST(rangep->rhsp(), Const))
                        validateEnumBinValue(coverpointp, binp, enumDtp, enumValues, constp);
                }
            }
        }
    }

    void expandAutomaticBins(AstCoverpoint* coverpointp, AstNodeExpr* exprp) {
        // Find and expand any automatic bins
        AstNode* prevBinp = nullptr;
        for (AstNode* binp = coverpointp->binsp(); binp;) {
            AstCoverBin* const cbinp = VN_AS(binp, CoverBin);
            AstNode* const nextBinp = binp->nextp();

            if (cbinp->binsType() == VCoverBinsType::BINS_AUTO) {
                UINFO(4, "  Expanding automatic bin: " << cbinp->name());

                // Get array size - must be a constant
                AstNodeExpr* const sizep = cbinp->arraySizep();

                // Evaluate as constant
                const AstConst* constp = VN_CAST(sizep, Const);
                if (!constp) {
                    cbinp->v3error("Automatic bins array size must be a constant");
                    binp = nextBinp;
                    continue;
                }

                const int numBins = constp->toSInt();
                if (numBins <= 0) {
                    cbinp->v3error("Automatic bins array size must be >= 1, got " << numBins);
                    binp = nextBinp;
                    continue;
                }
                if (numBins > COVER_BINS_LIMIT) {
                    cbinp->v3error("Automatic bins array size of "
                                   << numBins << " exceeds limit of " << COVER_BINS_LIMIT);
                    binp = nextBinp;
                    continue;
                }

                // Calculate range division
                const int width = exprp->width();
                const uint64_t maxVal = (width >= 64) ? UINT64_MAX : ((1ULL << width) - 1);
                // For width >= 64: (maxVal+1) would overflow; compute binSize without overflow
                const uint64_t binSize
                    = (width < 64) ? ((maxVal + 1) / numBins) : (UINT64_MAX / numBins + 1);

                UINFO(4, "    Width=" << width << " maxVal=" << maxVal << " numBins=" << numBins
                                      << " binSize=" << binSize);

                // Create expanded bins
                for (int i = 0; i < numBins; i++) {
                    const uint64_t lo = static_cast<uint64_t>(i) * binSize;
                    const uint64_t hi = (i == numBins - 1) ? maxVal : ((i + 1) * binSize - 1);

                    // Create constants for range (use setQuad to handle values > 32-bit)
                    V3Number loNum{cbinp->fileline(), width, 0};
                    loNum.setQuad(lo);
                    AstConst* const loConstp = new AstConst{cbinp->fileline(), loNum};
                    V3Number hiNum{cbinp->fileline(), width, 0};
                    hiNum.setQuad(hi);
                    AstConst* const hiConstp = new AstConst{cbinp->fileline(), hiNum};

                    // Create InsideRange [lo:hi]
                    AstInsideRange* const rangep
                        = new AstInsideRange{cbinp->fileline(), loConstp, hiConstp};
                    rangep->dtypeFrom(exprp);  // Set dtype from coverpoint expression

                    // Create new bin
                    const string binName = cbinp->name() + "[" + std::to_string(i) + "]";
                    AstCoverBin* const newBinp
                        = new AstCoverBin{cbinp->fileline(), binName, rangep, false, false};
                    if (AstNodeExpr* const iffp = cbinp->iffp())
                        newBinp->iffp(iffp->cloneTree(false));

                    // Insert after previous bin
                    if (prevBinp) {
                        prevBinp->addNext(newBinp);
                    } else {
                        coverpointp->addBinsp(newBinp);
                    }
                    prevBinp = newBinp;
                }

                // Remove the AUTO bin from the list
                VL_DO_DANGLING(pushDeletep(binp->unlinkFrBack()), binp);
            } else {
                prevBinp = binp;
            }

            binp = nextBinp;
        }
    }

    // Extract all coverpoint option values in a single pass.
    // atLeastOut: option.at_least (default 1)
    // autoBinMaxOut: option.auto_bin_max (coverpoint overrides covergroup, default 64)
    void extractCoverpointOptions(AstCoverpoint* coverpointp, int& atLeastOut, int& autoBinMaxOut,
                                  int& weightOut, int& goalOut) {
        atLeastOut = m_covergroupp->cgAtLeast();
        autoBinMaxOut = -1;  // -1 = not set at coverpoint level
        weightOut = 1;
        goalOut = 100;
        for (AstNode* optionp = coverpointp->optionsp(); optionp; optionp = optionp->nextp()) {
            AstCoverOption* const optp = VN_AS(optionp, CoverOption);
            AstConst* const constp = VN_CAST(optp->valuep(), Const);
            if (!constp) {
                // These fields are mutable per instance.  A constructor argument can be
                // installed into the SV-visible option record during new(), below.
                if (!(optp->optionType() == VCoverOptionType::AUTO_BIN_MAX)
                    && constructorOptionMember(optp->valuep()))
                    continue;
                optp->valuep()->v3warn(COVERIGN, "Ignoring unsupported: non-constant 'option."
                                                     << optp->optionType().ascii()
                                                     << "'; using default value");
                continue;
            }
            if (optp->optionType() == VCoverOptionType::AT_LEAST) {
                atLeastOut = constp->toSInt();
            } else if (optp->optionType() == VCoverOptionType::AUTO_BIN_MAX) {
                autoBinMaxOut = constp->toSInt();
            } else if (optp->optionType() == VCoverOptionType::WEIGHT) {
                weightOut = constp->toSInt();
            } else if (optp->optionType() == VCoverOptionType::GOAL) {
                goalOut = constp->toSInt();
            }
        }
        // Fall back to covergroup-level auto_bin_max if not set at coverpoint level
        if (autoBinMaxOut < 0) {
            if (m_covergroupp->cgAutoBinMax() >= 0) {
                autoBinMaxOut = m_covergroupp->cgAutoBinMax();
            } else {
                autoBinMaxOut = 64;  // Default per IEEE 1800-2023 Table 19-1
            }
        }
    }

    // Extract individual values from a range expression list, used only to carve values
    // out of implicit auto-bins.  Iterates over all siblings (nextp) in the list, handling
    // AstConst (single value) and AstInsideRange ([lo:hi]); an open-ended bound ('$',
    // AstUnbounded) resolves to the coverpoint domain min (lower) or max (upper, == maxVal).
    void extractValuesFromRange(AstNode* nodep, std::set<uint64_t>& values, uint64_t maxVal) {
        // Cap enumeration so a '$'-bounded or otherwise huge range cannot blow up memory;
        // auto-bins are per-value only for small domains, so a partial set is harmless here.
        constexpr size_t maxEnumerate = 1ULL << 16;
        for (AstNode* np = nodep; np; np = np->nextp()) {
            if (AstConst* constp = VN_CAST(np, Const)) {
                if (constp->num().isFourState())
                    continue;  // wildcard patterns can't be enumerated
                values.insert(constp->toUQuad());
            } else if (AstInsideRange* rangep = VN_CAST(np, InsideRange)) {
                AstNodeExpr* const lhsp = V3Const::constifyEdit(rangep->lhsp());
                AstNodeExpr* const rhsp = V3Const::constifyEdit(rangep->rhsp());
                const bool loUnbounded = VN_IS(lhsp, Unbounded);
                const bool hiUnbounded = VN_IS(rhsp, Unbounded);
                AstConst* const loConstp = VN_CAST(lhsp, Const);
                AstConst* const hiConstp = VN_CAST(rhsp, Const);
                if ((!loConstp && !loUnbounded) || (!hiConstp && !hiUnbounded)) {
                    rangep->v3error("Non-constant expression in bin range; "
                                    "range bounds must be constants");
                    continue;
                }
                if ((loConstp && loConstp->num().isFourState())
                    || (hiConstp && hiConstp->num().isFourState()))
                    continue;
                const uint64_t lo = loUnbounded ? 0 : loConstp->toUQuad();
                const uint64_t hi = hiUnbounded ? maxVal : hiConstp->toUQuad();
                for (uint64_t v = lo; v <= hi; v++) {
                    if (values.size() >= maxEnumerate) break;
                    values.insert(v);
                }
            } else {
                np->v3error("Non-constant expression in bin value list; values must be constants");
            }
        }
    }

    // Determine whether implicit bins are needed before enumerating excluded values.
    // Explicit bins use buildBinCondition, which supports dynamic bounds and wide constants;
    // those expressions must not go through the uint64_t implicit-bin enumeration path.
    void categorizeBins(AstCoverpoint* coverpointp, bool& hasRegularOut,
                        std::set<uint64_t>& excludedOut, uint64_t maxVal) {
        hasRegularOut = false;
        for (const AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
            const VCoverBinsType btype = VN_AS(binp, CoverBin)->binsType();
            if (btype != VCoverBinsType::BINS_IGNORE && btype != VCoverBinsType::BINS_ILLEGAL) {
                hasRegularOut = true;
                return;
            }
        }
        for (AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
            AstCoverBin* const cbinp = VN_AS(binp, CoverBin);
            if (AstNode* const rangep = cbinp->rangesp()) {
                extractValuesFromRange(rangep, excludedOut, maxVal);
            }
        }
    }

    // Create implicit automatic bins when coverpoint has no explicit regular bins
    void createImplicitAutoBins(AstCoverpoint* coverpointp, AstNodeExpr* exprp, int autoBinMax) {
        const int width = exprp->width();
        const uint64_t maxVal = (width >= 64) ? UINT64_MAX : ((1ULL << width) - 1);

        // Collect exclusions only when implicit bins are needed. maxVal resolves any '$'
        // (open-ended) bound in ignore_bins/illegal_bins ranges.
        bool hasRegular = false;
        std::set<uint64_t> excluded;
        categorizeBins(coverpointp, hasRegular, excluded, maxVal);

        // If already has regular bins, nothing to do
        if (hasRegular) return;

        UINFO(4, "  Creating implicit automatic bins for coverpoint: " << coverpointp->name());

        // An enum's domain is its named values, not every encoding of its base type.
        // IEEE 1800-2023 19.5.3 also makes auto_bin_max inapplicable to enum coverpoints.
        if (const AstEnumDType* const enumDtp
            = VN_CAST(exprp->dtypep()->skipRefToEnump(), EnumDType)) {
            for (const AstEnumItem* itemp = enumDtp->itemsp(); itemp;
                 itemp = VN_AS(itemp->nextp(), EnumItem)) {
                const AstConst* const constp = VN_AS(itemp->valuep(), Const);
                const V3Number value = enumSizedValue(constp->fileline(), enumDtp, constp->num());
                if (value.isFourState() || excluded.find(value.toUQuad()) != excluded.end()) {
                    continue;
                }
                AstInsideRange* const rangep
                    = new AstInsideRange{itemp->fileline(), new AstConst{itemp->fileline(), value},
                                         new AstConst{itemp->fileline(), value}};
                rangep->dtypeFrom(exprp);
                coverpointp->addBinsp(new AstCoverBin{
                    itemp->fileline(), "auto[" + itemp->name() + "]", rangep, false, false});
            }
            return;
        }

        const uint64_t numTotalValues = (width >= 64) ? UINT64_MAX : (1ULL << width);
        const uint64_t numValidValues = numTotalValues - excluded.size();

        // Determine number of bins to create (based on non-excluded values)
        int numBins;
        if (numValidValues <= static_cast<uint64_t>(autoBinMax)) {
            // Create one bin per valid value
            numBins = numValidValues;
        } else {
            // Create autoBinMax bins, dividing range
            numBins = autoBinMax;
        }

        UINFO(4, "    Width=" << width << " numTotalValues=" << numTotalValues
                              << " numValidValues=" << numValidValues << " autoBinMax="
                              << autoBinMax << " creating " << numBins << " bins");

        // Strategy: Create bins for each value (if numValidValues <= autoBinMax)
        // or create range bins that avoid excluded values
        if (numValidValues <= static_cast<uint64_t>(autoBinMax)) {
            // Create one bin per valid value
            int binCount = 0;
            for (uint64_t v = 0; v <= maxVal && binCount < numBins; v++) {
                // Skip excluded values
                if (excluded.find(v) != excluded.end()) continue;

                // Create single-value bin
                AstConst* const valConstp = new AstConst{
                    coverpointp->fileline(), V3Number(coverpointp->fileline(), width, v)};
                AstConst* const valConstp2 = new AstConst{
                    coverpointp->fileline(), V3Number(coverpointp->fileline(), width, v)};

                AstInsideRange* const rangep
                    = new AstInsideRange{coverpointp->fileline(), valConstp, valConstp2};
                rangep->dtypeFrom(exprp);

                const string binName = "auto_" + std::to_string(binCount);
                AstCoverBin* const newBinp
                    = new AstCoverBin{coverpointp->fileline(), binName, rangep, false, false};

                coverpointp->addBinsp(newBinp);
                binCount++;
            }
            UINFO(4, "    Created " << binCount << " single-value automatic bins");
        } else {
            // Create range bins (more complex - need to handle excluded values in ranges)
            // For simplicity, create bins and let excluded values not match any bin
            const uint64_t binSize = (maxVal + 1) / numBins;

            for (int i = 0; i < numBins; i++) {
                const uint64_t lo = i * binSize;
                const uint64_t hi = (i == numBins - 1) ? maxVal : ((i + 1) * binSize - 1);

                // Create constants for range
                AstConst* const loConstp = new AstConst{
                    coverpointp->fileline(), V3Number(coverpointp->fileline(), width, lo)};
                AstConst* const hiConstp = new AstConst{
                    coverpointp->fileline(), V3Number(coverpointp->fileline(), width, hi)};

                // Create InsideRange [lo:hi]
                AstInsideRange* const rangep
                    = new AstInsideRange{coverpointp->fileline(), loConstp, hiConstp};
                rangep->dtypeFrom(exprp);

                // Create bin name
                const string binName = "auto_" + std::to_string(i);
                AstCoverBin* const newBinp
                    = new AstCoverBin{coverpointp->fileline(), binName, rangep, false, false};

                // Add to coverpoint
                coverpointp->addBinsp(newBinp);
            }

            UINFO(4, "    Created range-based automatic bins");
        }
    }

    // Sanitize generated names to be valid C++ identifiers
    static string sanitizeGeneratedName(string name) {
        std::replace(name.begin(), name.end(), '[', '_');
        std::replace(name.begin(), name.end(), ']', '_');
        return name;
    }

    // Capture an iff guard once per sample(). Keep the temporary on the
    // covergroup object: V3Task clones class methods, which would otherwise
    // leave a scoped function-local variable pointing at the deleted original.
    AstVarRef* captureIffToTemp(AstNodeExpr* iffp, const string& tempName) {
        FileLine* const fl = iffp->fileline();
        AstVar* const iffVarp = new AstVar{fl, VVarType::MEMBER, tempName, iffp->findBitDType()};
        m_covergroupp->addMembersp(iffVarp);
        iffp->unlinkFrBack();
        m_sampleFuncp->addStmtsp(
            new AstAssign{fl, new AstVarRef{fl, iffVarp, VAccess::WRITE}, iffp});
        return new AstVarRef{fl, iffVarp, VAccess::READ};
    }

    AstNodeExpr* applyBinIffCondition(AstCoverpoint* coverpointp, AstCoverBin* binp, FileLine* fl,
                                      AstNodeExpr* condp) {
        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            UINFO(6, "      Adding iff condition");
            condp = new AstAnd{fl, iffp->cloneTree(false), condp};
        }
        if (AstNodeExpr* const iffp = binp->iffp()) {
            condp = new AstAnd{fl, iffp->cloneTree(false), condp};
        }
        return condp;
    }

    // Create previous value variable for transition tracking
    AstVar* createPrevValueVar(AstCoverpoint* coverpointp, AstNodeExpr* exprp) {
        // Check if already created
        if (AstVar* const prevVarp = VN_CAST(coverpointp->user1p(), Var)) return prevVarp;

        // Create variable to store previous sampled value
        const string varName = "__Vprev_" + coverpointp->name();
        AstVar* prevVarp
            = new AstVar{coverpointp->fileline(), VVarType::MEMBER, varName, exprp->dtypep()};
        prevVarp->isStatic(false);
        m_covergroupp->addMembersp(prevVarp);

        UINFO(4, "    Created previous value variable: " << varName);

        // Initialize to zero in constructor
        AstNodeExpr* const initExprp
            = new AstConst{prevVarp->fileline(), AstConst::WidthedValue{}, prevVarp->width(), 0};
        AstNodeStmt* const initStmtp = new AstAssign{
            prevVarp->fileline(), new AstVarRef{prevVarp->fileline(), prevVarp, VAccess::WRITE},
            initExprp};
        m_constructorp->addStmtsp(initStmtp);

        AstVar* const validVarp
            = new AstVar{coverpointp->fileline(), VVarType::MEMBER,
                         "__VprevValid_" + coverpointp->name(), coverpointp->findBitDType()};
        m_covergroupp->addMembersp(validVarp);
        m_constructorp->addStmtsp(
            new AstAssign{coverpointp->fileline(),
                          new AstVarRef{coverpointp->fileline(), validVarp, VAccess::WRITE},
                          new AstConst{coverpointp->fileline(), AstConst::BitFalse{}}});
        m_prevValidVars.emplace(coverpointp, validVarp);

        coverpointp->user1p(prevVarp);
        return prevVarp;
    }

    void generateCoverpointCode(AstCoverpoint* coverpointp) {
        UINFO(4, "  Generating code for coverpoint: " << coverpointp->name());

        // Get the coverpoint expression
        AstNodeExpr* const exprp = coverpointp->exprp();

        validateEnumBins(coverpointp);

        // Expand automatic bins before processing
        expandAutomaticBins(coverpointp, exprp);

        // Extract all coverpoint options in a single pass
        int atLeastValue;
        int autoBinMax;
        int weight;
        int goal;
        extractCoverpointOptions(coverpointp, atLeastValue, autoBinMax, weight, goal);
        UINFO(6, "    Coverpoint at_least = " << atLeastValue << " auto_bin_max = " << autoBinMax);

        // Create implicit automatic bins if no regular bins exist
        createImplicitAutoBins(coverpointp, exprp, autoBinMax);

        // A bin-level iff is evaluated once for each covergroup sample, before any bin action.
        // Keep the snapshot on the covergroup object so method cloning retains the reference.
        for (AstNode* nodep = coverpointp->binsp(); nodep; nodep = nodep->nextp()) {
            AstCoverBin* const binp = VN_AS(nodep, CoverBin);
            if (AstNodeExpr* const iffp = binp->iffp()) {
                binp->iffp(captureIffToTemp(iffp, "__VbinIff" + std::to_string(m_binIffIndex++)));
            }
        }

        if (generateConstructorRangeBins(coverpointp, exprp, atLeastValue, weight, goal)) return;
        if (generateEmbeddedMultiArrayBins(coverpointp, exprp, atLeastValue, weight, goal)) return;
        if (generateEmbeddedRangeArrayBins(coverpointp, exprp, atLeastValue, weight, goal)) return;

        // Reserve transition state even if a later bin is diagnosed as unsupported.
        // The coverpoint sample epilogue still updates its previous-value state.
        if (coverpointHasTransition(coverpointp)) createPrevValueVar(coverpointp, exprp);

        // Every coverpoint routes through the VlCoverpoint runtime.  Transition coverpoints are
        // included: their per-value matching is still generated as a state machine in sample()
        // (see generateCoverpoint), but the bin hit is recorded in the runtime bin
        // rather than a bare counter.
        generateCoverpoint(coverpointp, exprp, atLeastValue, weight, goal);
    }

    // Build the condition under which a default bin matches: NOT(OR of all normal bins).
    AstNodeExpr* buildDefaultCondition(AstCoverpoint* coverpointp, AstNodeExpr* exprp,
                                       FileLine* fl) {
        AstNodeExpr* anyBinMatchp = nullptr;
        for (AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
            AstCoverBin* const cbinp = VN_AS(binp, CoverBin);
            if (cbinp->binsType() == VCoverBinsType::BINS_DEFAULT
                || cbinp->binsType() == VCoverBinsType::BINS_IGNORE
                || cbinp->binsType() == VCoverBinsType::BINS_ILLEGAL)
                continue;
            AstNodeExpr* const binCondp = buildBinCondition(cbinp, exprp);
            UASSERT_OBJ(binCondp, cbinp,
                        "buildBinCondition returned nullptr for non-ignore/non-illegal bin");
            anyBinMatchp = anyBinMatchp ? new AstOr{fl, anyBinMatchp, binCondp} : binCondp;
        }
        return anyBinMatchp ? static_cast<AstNodeExpr*>(new AstNot{fl, anyBinMatchp})
                            : static_cast<AstNodeExpr*>(new AstConst{fl, AstConst::BitTrue{}});
    }

    //====================================================================
    // VlCoverpoint conversion

    // True if a coverpoint has any transition bin.  Used to decide whether sample() emits the
    // end-of-sample previous-value update that transition matching needs.
    static bool coverpointHasTransition(AstCoverpoint* coverpointp) {
        for (AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
            if (VN_AS(binp, CoverBin)->transp()) return true;
        }
        return false;
    }

    // Get (or create) the "VlCoverpointT<K>" member type for hit-list bound K.
    AstCDType* vlCoverpointType(FileLine* fl, int hitBound) {
        const auto it = m_vlCoverpointTypes.find(hitBound);
        if (it != m_vlCoverpointTypes.end()) return it->second;
        AstCDType* const typep
            = new AstCDType{fl, "VlCoverpointT<" + std::to_string(hitBound) + ">"};
        v3Global.rootp()->typeTablep()->addTypesp(typep);
        m_vlCoverpointTypes.emplace(hitBound, typep);
        return typep;
    }

    // Constant bounds of one rangesp() element (an InsideRange or a single Const).  Each bound is
    // the raw AST node -- an AstConst or an AstUnbounded ('$') -- with the const/unbounded view
    // derived on demand, so there is one source of truth per bound.  After a successful
    // constRangeBounds() neither node is null; a single Const has both bounds aliasing one node.
    struct RangeBounds final {
        AstNode* loNodep = nullptr;  // low bound: AstConst or AstUnbounded
        AstNode* hiNodep = nullptr;  // high bound: AstConst or AstUnbounded
        bool loUnbounded() const { return VN_IS(loNodep, Unbounded); }
        bool hiUnbounded() const { return VN_IS(hiNodep, Unbounded); }
        AstConst* loConstp() const { return VN_CAST(loNodep, Const); }
        AstConst* hiConstp() const { return VN_CAST(hiNodep, Const); }
    };

    // Decode one rangesp() element into its constant bounds.  Returns false if rp is neither an
    // InsideRange nor a single Const, or if a present bound is non-constant or 4-state.  '$'
    // bounds are left as AstUnbounded (not resolved) -- the caller applies its own policy.
    // Centralizes the InsideRange/Const/Unbounded decode shared by the hit-list-bound paths.
    static bool constRangeBounds(AstNode* rp, RangeBounds& rb) {
        if (AstInsideRange* const irp = VN_CAST(rp, InsideRange)) {
            rb.loNodep = irp->lhsp();
            rb.hiNodep = irp->rhsp();
        } else if (AstConst* const cp = VN_CAST(rp, Const)) {
            rb.loNodep = rb.hiNodep = cp;
        } else {
            return false;
        }
        // Each bound must be a constant unless it is '$'; reject non-const and 4-state.
        AstConst* const lc = rb.loConstp();
        AstConst* const hc = rb.hiConstp();
        if ((!lc && !rb.loUnbounded()) || (!hc && !rb.hiUnbounded())) return false;
        if ((lc && lc->num().isFourState()) || (hc && hc->num().isFourState())) return false;
        return true;
    }

    // Collect the covered value intervals of a single (non-array) Normal bin.  Returns false
    // if any range isn't a constant/open InsideRange or single Const (e.g. wildcard, non-const).
    static bool extractRangeIntervals(AstCoverBin* cbinp, uint64_t maxVal,
                                      std::vector<std::pair<uint64_t, uint64_t>>& out) {
        if (!cbinp->rangesp()) return false;
        for (AstNode* rp = cbinp->rangesp(); rp; rp = rp->nextp()) {
            RangeBounds rb;
            if (!constRangeBounds(rp, rb)) return false;
            const uint64_t lo = rb.loUnbounded() ? 0 : rb.loConstp()->toUQuad();
            const uint64_t hi = rb.hiUnbounded() ? maxVal : rb.hiConstp()->toUQuad();
            if (lo > hi) return false;
            out.emplace_back(lo, hi);
        }
        return true;
    }

    // Append one Normal bin's cross-slot interval-sets to `bins` and bump `slotCount` by the
    // number of cross slots the bin contributes.  Returns false if any part isn't statically
    // enumerable (the caller then falls back to the always-safe Normal-slot count).  A non-array
    // bin is one slot covering the union of its intervals; an array bin contributes one
    // single-value slot per element value (mirroring how it lowers to b[0]..b[N-1]).
    bool appendBinCrossSlots(AstCoverBin* cbinp, uint64_t maxVal,
                             std::vector<std::vector<std::pair<uint64_t, uint64_t>>>& bins,
                             int& slotCount) {
        if (cbinp->transp() && cbinp->isArray()) {
            if (const AstConst* const sizep = VN_CAST(cbinp->arraySizep(), Const)) {
                slotCount += std::max(0, sizep->toSInt());
            } else {
                for (AstNode* setp = cbinp->transp(); setp; setp = setp->nextp()) ++slotCount;
            }
            return false;
        }
        if (cbinp->isArray()) return appendArrayBinCrossSlots(cbinp, maxVal, bins, slotCount);
        // Non-array bin: one slot covering the union of its intervals.
        ++slotCount;
        std::vector<std::pair<uint64_t, uint64_t>> ivs;
        if (cbinp->isWildcard() || !extractRangeIntervals(cbinp, maxVal, ivs)) return false;
        bins.push_back(std::move(ivs));
        return true;
    }

    // Append the cross slots of an array Normal bin.  Explicitly sized arrays partition all
    // values into the requested number of slots, so their count is known without enumerating
    // a potentially enormous value range.  Unsized ranges are enumerated only up to the same
    // limit used by the lowering pass; larger arrays are ignored there and cannot add hits.
    bool appendArrayBinCrossSlots(AstCoverBin* cbinp, uint64_t maxVal,
                                  std::vector<std::vector<std::pair<uint64_t, uint64_t>>>& bins,
                                  int& slotCount) {
        if (AstNodeExpr* const sizep = cbinp->arraySizep()) {
            if (const AstConst* const constp = VN_CAST(sizep, Const)) {
                const int count = std::max(0, constp->toSInt());
                slotCount += count;
                if (!count || m_binFilters.count(cbinp)) return false;
                std::vector<std::pair<uint64_t, uint64_t>> source;
                if (!extractRangeIntervals(cbinp, maxVal, source)) return false;
                if (source.size() == 1 && source[0].first == 0 && source[0].second == UINT64_MAX) {
                    if (count == 1) {
                        bins.push_back(source);
                        return true;
                    }
                    const uint64_t divisor = static_cast<uint64_t>(count);
                    uint64_t perBin = UINT64_MAX / divisor;
                    uint64_t remainder = UINT64_MAX % divisor;
                    if (++remainder == divisor) {
                        ++perBin;
                        remainder = 0;
                    }
                    uint64_t current = 0;
                    for (int bin = 0; bin < count; ++bin) {
                        const uint64_t take = bin == count - 1 ? perBin + remainder : perBin;
                        const uint64_t high = bin == count - 1 ? UINT64_MAX : current + take - 1;
                        bins.push_back({{current, high}});
                        if (bin != count - 1) current = high + 1;
                    }
                    return true;
                }
                uint64_t total = 0;
                for (const auto& range : source) {
                    const uint64_t size = range.second - range.first + 1;
                    if (size > UINT64_MAX - total) return false;
                    total += size;
                }
                const uint64_t perBin
                    = std::max<uint64_t>(1, total / static_cast<uint64_t>(count));
                uint64_t left = total;
                size_t interval = 0;
                uint64_t current = source.empty() ? 0 : source.front().first;
                for (int bin = 0; bin < count; ++bin) {
                    uint64_t take = bin == count - 1 ? left : std::min(perBin, left);
                    left -= take;
                    std::vector<std::pair<uint64_t, uint64_t>> slot;
                    while (take) {
                        const uint64_t available = source[interval].second - current + 1;
                        const uint64_t amount = std::min(take, available);
                        slot.emplace_back(current, current + amount - 1);
                        take -= amount;
                        current += amount;
                        if (current > source[interval].second && ++interval < source.size())
                            current = source[interval].first;
                    }
                    bins.push_back(std::move(slot));
                }
                return true;
            }
            return false;
        }
        bool exact = true;
        for (AstNode* rp = cbinp->rangesp(); rp; rp = rp->nextp()) {
            RangeBounds rb;
            if (!constRangeBounds(rp, rb) || rb.loUnbounded() || rb.hiUnbounded()) {
                ++slotCount;
                exact = false;
            } else if (rb.loNodep == rb.hiNodep) {  // single Const element (both alias one node)
                ++slotCount;
                bins.push_back({{rb.loConstp()->toUQuad(), rb.loConstp()->toUQuad()}});
            } else {  // [lo:hi] range: one single-value slot per enumerated value
                const uint64_t lo = rb.loConstp()->toUQuad();
                const uint64_t hi = rb.hiConstp()->toUQuad();
                if (hi < lo || hi - lo >= COVER_BINS_LIMIT) {
                    exact = false;
                    continue;
                }
                for (uint64_t offset = 0; offset <= hi - lo; ++offset) {
                    ++slotCount;
                    bins.push_back({{lo + offset, lo + offset}});
                }
            }
        }
        return exact;
    }

    // Compute the hit-list bound for a coverpoint: the maximum number of Normal
    // bins one sample value can match.  Non-cross-fed coverpoints don't feed a cross, so
    // their hit list is unused -> 1.  Otherwise compute the exact max bin overlap; fall back
    // to the (always-safe) Normal-slot count when any bin isn't statically analyzable.
    int computeHitListBound(AstCoverpoint* coverpointp, AstNodeExpr* exprp, bool crossFed) {
        if (!crossFed) return 1;
        const int width = exprp->width();
        const uint64_t maxVal = (width >= 64) ? UINT64_MAX : ((1ULL << width) - 1);
        // One entry per Normal bin (cross slot): its covered intervals.
        std::vector<std::vector<std::pair<uint64_t, uint64_t>>> bins;
        int slotCount = 0;  // == runtime m_normal; the safe fallback bound
        bool exact = true;
        for (AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
            AstCoverBin* const cbinp = VN_AS(binp, CoverBin);
            if (!cbinp->binsType().binIsNormal())
                continue;  // ignore/illegal/default: not hit-listed
            if (!appendBinCrossSlots(cbinp, maxVal, bins, slotCount)) exact = false;
        }
        if (!exact) return std::max(1, slotCount);
        if (bins.empty()) return 1;
        // Max overlap occurs at some interval start; count covering bins at each lo.
        std::vector<uint64_t> pts;
        for (const auto& b : bins)
            for (const auto& iv : b) pts.push_back(iv.first);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
        int maxOverlap = 1;
        for (const uint64_t p : pts) {
            int cnt = 0;
            for (const auto& b : bins) {
                for (const auto& iv : b) {
                    if (iv.first <= p && p <= iv.second) {
                        ++cnt;
                        break;  // count each bin at most once
                    }
                }
            }
            if (cnt > maxOverlap) maxOverlap = cnt;
        }
        return maxOverlap;
    }

    // A 'this->m_member' reference for embedding in an AstCStmt
    AstVarRef* memberRef(FileLine* fl, AstVar* varp, VAccess access = VAccess::READ) {
        AstVarRef* const refp = new AstVarRef{fl, varp, access};
        refp->selfPointer(VSelfPointerText{VSelfPointerText::This{}});
        return refp;
    }

    AstVar* coverpointOptionVar(AstCoverpoint* coverpointp) {
        m_memberMap.clear();
        AstVar* const varp
            = VN_CAST(m_memberMap.findMember(m_covergroupp, coverpointp->name()), Var);
        if (!varp || !varp->dtypep()) return nullptr;
        const AstStructDType* const structp = VN_CAST(varp->dtypep()->skipRefp(), StructDType);
        if (!structp) return nullptr;
        for (const AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (memberp->name() == "option") return varp;
        }
        return nullptr;
    }

    AstNodeExpr* coverpointOptionFieldRef(FileLine* fl, AstVar* varp, const std::string& field,
                                          VAccess access) {
        AstStructDType* const wrapperp = VN_AS(varp->dtypep()->skipRefp(), StructDType);
        AstMemberDType* optionMemberp = nullptr;
        for (AstMemberDType* memberp = wrapperp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (memberp->name() == "option") optionMemberp = memberp;
        }
        UASSERT_OBJ(optionMemberp, varp, "Coverpoint option record missing");
        AstStructSel* const optionp = new AstStructSel{fl, memberRef(fl, varp, access), "option"};
        optionp->dtypeFrom(optionMemberp);
        AstStructDType* const optionStructp
            = VN_AS(optionMemberp->subDTypep()->skipRefp(), StructDType);
        for (AstMemberDType* memberp = optionStructp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (memberp->name() != field) continue;
            AstStructSel* const selp = new AstStructSel{fl, optionp, field};
            selp->dtypeFrom(memberp);
            return selp;
        }
        varp->v3fatalSrc("Coverpoint option field missing: " << field);
        return nullptr;
    }

    AstVar* constructorOptionMember(AstNodeExpr* valuep) {
        const AstVarRef* const refp = VN_CAST(valuep, VarRef);
        if (!refp || !m_constructorp) return nullptr;
        for (AstNode* stmtp = m_constructorp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const argp = VN_CAST(stmtp, Var);
            if (!argp || argp->direction() != VDirection::INPUT
                || argp->name() != refp->varp()->name())
                continue;
            m_memberMap.clear();
            return VN_CAST(m_memberMap.findMember(m_covergroupp, argp->name()), Var);
        }
        return nullptr;
    }

    void initCoverpointOptions(AstCoverpoint* coverpointp, AstVar* cpVarp, int atLeastValue,
                               int weight, int goal) {
        AstVar* const optionVarp = coverpointOptionVar(coverpointp);
        if (!optionVarp) return;
        FileLine* const fl = coverpointp->fileline();
        AstCStmt* const optionsp = new AstCStmt{fl};
        optionsp->add(coverpointOptionFieldRef(fl, optionVarp, "at_least", VAccess::WRITE));
        optionsp->add(" = " + std::to_string(atLeastValue) + "; ");
        optionsp->add(coverpointOptionFieldRef(fl, optionVarp, "weight", VAccess::WRITE));
        optionsp->add(" = " + std::to_string(weight) + "; ");
        optionsp->add(coverpointOptionFieldRef(fl, optionVarp, "goal", VAccess::WRITE));
        optionsp->add(" = " + std::to_string(goal) + ";");
        m_constructorp->addStmtsp(optionsp);

        for (AstNode* optionp = coverpointp->optionsp(); optionp; optionp = optionp->nextp()) {
            AstCoverOption* const optp = VN_AS(optionp, CoverOption);
            if (VN_IS(optp->valuep(), Const)) continue;
            AstVar* const memberp = constructorOptionMember(optp->valuep());
            if (!memberp) continue;
            const VCoverOptionType kind = optp->optionType();
            const string field = kind == VCoverOptionType::AT_LEAST ? "at_least"
                                 : kind == VCoverOptionType::WEIGHT ? "weight"
                                 : kind == VCoverOptionType::GOAL   ? "goal"
                                                                    : "";
            if (field.empty()) continue;
            AstCStmt* const dynamicp = new AstCStmt{optp->fileline()};
            dynamicp->add(coverpointOptionFieldRef(fl, optionVarp, field, VAccess::WRITE));
            dynamicp->add(" = ");
            dynamicp->add(memberRef(fl, memberp));
            dynamicp->add(";");
            m_constructorp->addStmtsp(dynamicp);
        }

        AstCStmt* const bindp = new AstCStmt{fl};
        bindp->add(memberRef(fl, cpVarp));
        bindp->add(".bindOptions(&");
        bindp->add(coverpointOptionFieldRef(fl, optionVarp, "at_least", VAccess::READ));
        bindp->add(", &");
        bindp->add(coverpointOptionFieldRef(fl, optionVarp, "weight", VAccess::READ));
        bindp->add(", &");
        bindp->add(coverpointOptionFieldRef(fl, optionVarp, "goal", VAccess::READ));
        bindp->add(");");
        m_constructorp->addStmtsp(bindp);
    }

    class ConstructorBinRefRewriter final : public VNVisitor {
        const std::map<std::string, AstVar*>& m_members;
        bool m_supported = true;
        bool m_sawMember = false;

        void visit(AstVarRef* nodep) override {
            const auto it = m_members.find(nodep->varp()->name());
            if (it == m_members.end()) {
                m_supported = false;
                return;
            }
            m_sawMember = true;
            nodep->varp(it->second);
            nodep->selfPointer(VSelfPointerText{VSelfPointerText::This{}});
        }
        void visit(AstNode* nodep) override { iterateChildren(nodep); }

    public:
        explicit ConstructorBinRefRewriter(const std::map<std::string, AstVar*>& members)
            : m_members{members} {}
        bool rewrite(AstNodeExpr* exprp) {
            iterate(exprp);
            return m_supported;
        }
        bool sawMember() const { return m_sawMember; }
    };

    // A covergroup constructor argument is constant for one instance, but not for the
    // compilation.  For one unsized array range, retain its bounds per instance and let
    // VlCoverpoint allocate exactly the number of bins selected by that instance.
    bool generateConstructorRangeBins(AstCoverpoint* coverpointp, AstNodeExpr* exprp,
                                      int atLeastValue, int weight, int goal) {
        AstCoverBin* const binp = VN_CAST(coverpointp->binsp(), CoverBin);
        const AstConst* const arraySizep
            = binp && binp->isArray() ? VN_CAST(binp->arraySizep(), Const) : nullptr;
        const bool sizedOne = arraySizep && arraySizep->toSInt() == 1;
        if (!binp || binp->nextp() || !binp->isArray()
            || (!VN_IS(binp->arraySizep(), Unbounded) && !sizedOne)
            || !binp->binsType().binIsNormal() || m_binFilters.count(binp) || binp->transp()
            || !VN_IS(binp->rangesp(), InsideRange) || binp->rangesp()->nextp()
            || exprp->width() > 64)
            return false;
        AstInsideRange* const rangep = VN_AS(binp->rangesp(), InsideRange);
        if (VN_IS(rangep->lhsp(), Unbounded) || VN_IS(rangep->rhsp(), Unbounded)) return false;
        if (VN_IS(rangep->lhsp(), Const) && VN_IS(rangep->rhsp(), Const)) return false;

        std::map<std::string, AstVar*> argMembers;
        for (AstNode* stmtp = m_constructorp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const argp = VN_CAST(stmtp, Var);
            if (!argp || argp->direction() != VDirection::INPUT) continue;
            m_memberMap.clear();
            AstVar* const memberp
                = VN_CAST(m_memberMap.findMember(m_covergroupp, argp->name()), Var);
            if (memberp) argMembers.emplace(argp->name(), memberp);
        }
        AstNodeExpr* const lop = rangep->lhsp()->cloneTree(false);
        AstNodeExpr* const hip = rangep->rhsp()->cloneTree(false);
        ConstructorBinRefRewriter rewrite{argMembers};
        const bool supported
            = m_enclosingHandlep
              || (rewrite.rewrite(lop) && rewrite.rewrite(hip) && rewrite.sawMember());
        if (!supported) {
            lop->deleteTree();
            hip->deleteTree();
            return false;
        }

        FileLine* const fl = binp->fileline();
        const string suffix = sanitizeGeneratedName(coverpointp->name());
        AstVar* const lopVar
            = new AstVar{fl, VVarType::MEMBER, "__VdynLo_" + suffix, VFlagBitPacked{}, 64};
        AstVar* const hipVar
            = new AstVar{fl, VVarType::MEMBER, "__VdynHi_" + suffix, VFlagBitPacked{}, 64};
        AstVar* const countVar
            = new AstVar{fl, VVarType::MEMBER, "__VdynCount_" + suffix, VFlagBitPacked{}, 32};
        m_covergroupp->addMembersp(lopVar);
        m_covergroupp->addMembersp(hipVar);
        m_covergroupp->addMembersp(countVar);
        AstNodeExpr* const loValuep
            = lop->isSigned() && lop->width() < 64 ? new AstExtendS{fl, lop, 64} : lop;
        AstNodeExpr* const hiValuep
            = hip->isSigned() && hip->width() < 64 ? new AstExtendS{fl, hip, 64} : hip;
        m_constructorp->addStmtsp(
            new AstAssign{fl, memberRef(fl, lopVar, VAccess::WRITE), loValuep});
        m_constructorp->addStmtsp(
            new AstAssign{fl, memberRef(fl, hipVar, VAccess::WRITE), hiValuep});

        const string compareType = exprp->dtypep()->isSigned() ? "int64_t" : "uint64_t";
        AstCStmt* const countp = new AstCStmt{fl};
        if (sizedOne) {
            countp->add(memberRef(fl, countVar, VAccess::WRITE));
            countp->add(" = 1;");
        } else {
            countp->add("{ const bool __VinOrder = ");
            countp->add(exprp->isSigned()
                            ? static_cast<AstNodeExpr*>(
                                  new AstGteS{fl, memberRef(fl, hipVar), memberRef(fl, lopVar)})
                            : static_cast<AstNodeExpr*>(
                                  new AstGte{fl, memberRef(fl, hipVar), memberRef(fl, lopVar)}));
            countp->add("; const uint64_t __Vsize = __VinOrder ? (");
            countp->add(memberRef(fl, hipVar));
            countp->add(" - ");
            countp->add(memberRef(fl, lopVar));
            countp->add(" + 1ULL) : 0ULL; if (__Vsize > " + std::to_string(COVER_BINS_LIMIT));
            countp->add(" || (__VinOrder && !__Vsize)) VL_FATAL_MT(__FILE__, __LINE__, \"\", "
                        "\"Dynamic coverage bin range exceeds limit\"); ");
            countp->add(memberRef(fl, countVar, VAccess::WRITE));
            countp->add(" = static_cast<uint32_t>(__Vsize); }");
        }
        m_constructorp->addStmtsp(countp);

        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            coverpointp->iffp(captureIffToTemp(iffp, "__VcpIff_" + suffix));
        }
        const bool crossFed = m_crossedCpNames.count(coverpointp->name()) != 0;
        AstVar* const cpVarp = new AstVar{fl, VVarType::MEMBER, "__Vcp_" + coverpointp->name(),
                                          vlCoverpointType(fl, 1)};
        cpVarp->isStatic(false);
        m_covergroupp->addMembersp(cpVarp);
        m_cpVars.push_back(cpVarp);
        m_cpVarMap[coverpointp->name()] = cpVarp;

        AstCStmt* const samplep = new AstCStmt{fl};
        if (crossFed) {
            samplep->add(memberRef(fl, cpVarp));
            samplep->add(".clearHitList(); ");
        }
        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            samplep->add("if (");
            samplep->add(iffp->cloneTree(false));
            samplep->add(") ");
        }
        if (AstNodeExpr* const iffp = binp->iffp()) {
            samplep->add("if (");
            samplep->add(iffp->cloneTree(false));
            samplep->add(") ");
        }
        samplep->add("{ const uint64_t __Vvalue = static_cast<uint64_t>(");
        AstNodeExpr* const sampleValuep = exprp->cloneTree(false);
        samplep->add(sampleValuep->isSigned() && sampleValuep->width() < 64
                         ? new AstExtendS{fl, sampleValuep, 64}
                         : sampleValuep);
        samplep->add("); if (static_cast<" + compareType + ">(__Vvalue) >= static_cast<"
                     + compareType + ">(");
        samplep->add(memberRef(fl, lopVar));
        samplep->add(") && static_cast<" + compareType + ">(__Vvalue) <= static_cast<"
                     + compareType + ">(");
        samplep->add(memberRef(fl, hipVar));
        samplep->add(")) ");
        samplep->add(memberRef(fl, cpVarp));
        if (sizedOne) {
            samplep->add(".incrementBin(0); }");
        } else {
            samplep->add(".incrementBin(static_cast<uint32_t>(__Vvalue - ");
            samplep->add(memberRef(fl, lopVar));
            samplep->add(")); }");
        }
        m_sampleFuncp->addStmtsp(samplep);

        const bool prot = v3Global.opt.protectIds();
        const string hier
            = VIdProtect::protectWordsIf(m_covergroupp->name() + "." + coverpointp->name(), prot);
        AstCStmt* const initp = new AstCStmt{fl};
        initp->add(memberRef(fl, cpVarp));
        initp->add(".init(\"" + hier + "\", " + std::to_string(atLeastValue) + ", ");
        initp->add(memberRef(fl, countVar));
        initp->add("); ");
        initp->add(memberRef(fl, cpVarp));
        initp->add(".setScoring(" + std::to_string(weight) + ", " + std::to_string(goal) + ");");
        m_constructorp->addStmtsp(initp);
        initCoverpointOptions(coverpointp, cpVarp, atLeastValue, weight, goal);
        AstCStmt* const namerp = new AstCStmt{fl};
        namerp->add(memberRef(fl, cpVarp));
        namerp->add(".addArrayNamer(" + string{binp->binsType().binSetEnum()} + ", ");
        namerp->add(memberRef(fl, countVar));
        namerp->add(", \"" + VIdProtect::protectWordsIf(binp->name(), prot) + "\", \""
                    + VIdProtect::protectIf(fl->filename(), prot) + "\", "
                    + std::to_string(fl->lineno()) + ", " + std::to_string(fl->firstColumn())
                    + ");");
        m_constructorp->addStmtsp(namerp);
        if (v3Global.opt.coverage()) {
            const string page
                = VIdProtect::protectIf("v_covergroup/" + m_covergroupp->name(), prot);
            AstCStmt* const regp = new AstCStmt{fl};
            regp->add(memberRef(fl, cpVarp));
            regp->add(".registerBins(vlSymsp->_vm_contextp__->coveragep(), \"" + page + "\", "
                      + (m_covergroupp->cgPerInstance() ? "true" : "false") + ");");
            m_constructorp->addStmtsp(regp);
        }
        return true;
    }

    // Multiple unsized array bins with enclosing-object expressions have per-instance bin counts
    // and offsets.  Build one value vector per source bin at covergroup construction, then use the
    // accumulated vector sizes for runtime naming and sampling.  Constant singleton bins may be
    // mixed in; this is the common VIP pattern: one bin covers zero, one array [1:limit-1], and
    // another array covers the limit itself.
    bool generateEmbeddedMultiArrayBins(AstCoverpoint* coverpointp, AstNodeExpr* exprp,
                                        int atLeastValue, int weight, int goal) {
        if (!m_enclosingHandlep || exprp->width() > 64) return false;
        std::vector<AstCoverBin*> bins;
        bool hasDynamicExpr = false;
        for (AstNode* nodep = coverpointp->binsp(); nodep; nodep = nodep->nextp()) {
            AstCoverBin* const binp = VN_CAST(nodep, CoverBin);
            if (!binp || !binp->binsType().binIsNormal() || binp->transp() || binp->isWildcard()
                || !binp->rangesp() || m_binFilters.count(binp))
                return false;
            if (binp->isArray()) {
                if (!VN_IS(binp->arraySizep(), Unbounded)) return false;
            } else if (binp->rangesp()->nextp() || !VN_IS(binp->rangesp(), Const)) {
                return false;
            }
            for (AstNode* rangep = binp->rangesp(); rangep; rangep = rangep->nextp()) {
                if (AstInsideRange* const insidep = VN_CAST(rangep, InsideRange)) {
                    if (VN_IS(insidep->lhsp(), Unbounded) || VN_IS(insidep->rhsp(), Unbounded))
                        return false;
                    if (!VN_IS(insidep->lhsp(), Const) || !VN_IS(insidep->rhsp(), Const))
                        hasDynamicExpr = true;
                } else if (VN_IS(rangep, NodeExpr)) {
                    if (!VN_IS(rangep, Const)) hasDynamicExpr = true;
                } else {
                    return false;
                }
            }
            bins.push_back(binp);
        }
        if (bins.size() < 2 || !hasDynamicExpr) return false;

        FileLine* const fl = coverpointp->fileline();
        const string suffix = sanitizeGeneratedName(coverpointp->name());
        AstCDType* const valuesDTypep = new AstCDType{fl, "std::vector<uint64_t>"};
        v3Global.rootp()->typeTablep()->addTypesp(valuesDTypep);
        std::vector<AstVar*> valuesVars;
        for (size_t binIndex = 0; binIndex < bins.size(); ++binIndex) {
            AstCoverBin* const binp = bins[binIndex];
            AstVar* const valuesVarp = new AstVar{
                binp->fileline(), VVarType::MEMBER,
                "__VdynValues_" + suffix + "_" + std::to_string(binIndex), valuesDTypep};
            valuesVarp->isStatic(false);
            m_covergroupp->addMembersp(valuesVarp);
            valuesVars.push_back(valuesVarp);
            for (AstNode* rangep = binp->rangesp(); rangep; rangep = rangep->nextp()) {
                AstCStmt* const initp = new AstCStmt{rangep->fileline()};
                if (AstInsideRange* const insidep = VN_CAST(rangep, InsideRange)) {
                    initp->add("{ const uint64_t __Vlo = static_cast<uint64_t>(");
                    initp->add(insidep->lhsp()->cloneTree(false));
                    initp->add("); const uint64_t __Vhi = static_cast<uint64_t>(");
                    initp->add(insidep->rhsp()->cloneTree(false));
                    initp->add("); if ((__Vhi >= __Vlo) && ((__Vhi - __Vlo) >= "
                               + std::to_string(COVER_BINS_LIMIT)
                               + "ULL)) VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Dynamic "
                                 "coverage bin range exceeds limit\"); for (uint64_t __Vvalue = "
                                 "__Vlo; __Vvalue <= __Vhi; ++__Vvalue) { ");
                    initp->add(memberRef(fl, valuesVarp, VAccess::READWRITE));
                    initp->add(".push_back(__Vvalue); if (__Vvalue == UINT64_MAX) break; } }");
                } else {
                    initp->add("{ const uint64_t __Vvalue = static_cast<uint64_t>(");
                    initp->add(VN_AS(rangep, NodeExpr)->cloneTree(false));
                    initp->add("); ");
                    initp->add(memberRef(fl, valuesVarp, VAccess::READWRITE));
                    initp->add(".push_back(__Vvalue); }");
                }
                m_constructorp->addStmtsp(initp);
            }
            AstCStmt* const limitp = new AstCStmt{binp->fileline()};
            limitp->add("if (");
            limitp->add(memberRef(fl, valuesVarp));
            limitp->add(".size() > " + std::to_string(COVER_BINS_LIMIT)
                        + "ULL) VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Dynamic coverage "
                          "bin array exceeds limit\");");
            m_constructorp->addStmtsp(limitp);
        }

        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            coverpointp->iffp(captureIffToTemp(iffp, "__VcpIff_" + suffix));
        }
        const bool crossFed = m_crossedCpNames.count(coverpointp->name()) != 0;
        AstVar* const cpVarp
            = new AstVar{fl, VVarType::MEMBER, "__Vcp_" + coverpointp->name(),
                         vlCoverpointType(fl, crossFed ? static_cast<int>(bins.size()) : 1)};
        cpVarp->isStatic(false);
        m_covergroupp->addMembersp(cpVarp);
        m_cpVars.push_back(cpVarp);
        m_cpVarMap[coverpointp->name()] = cpVarp;

        AstCStmt* const samplep = new AstCStmt{fl};
        if (crossFed) {
            samplep->add(memberRef(fl, cpVarp));
            samplep->add(".clearHitList(); ");
        }
        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            samplep->add("if (");
            samplep->add(iffp->cloneTree(false));
            samplep->add(") ");
        }
        samplep->add("{ const uint64_t __Vsample = static_cast<uint64_t>(");
        samplep->add(exprp->cloneTree(false));
        samplep->add("); uint32_t __Voffset = 0; ");
        for (size_t binIndex = 0; binIndex < bins.size(); ++binIndex) {
            AstCoverBin* const binp = bins[binIndex];
            AstVar* const valuesVarp = valuesVars[binIndex];
            if (AstNodeExpr* const iffp = binp->iffp()) {
                samplep->add("if (");
                samplep->add(iffp->cloneTree(false));
                samplep->add(") { ");
            }
            samplep->add("for (uint32_t __Vi = 0; __Vi < ");
            samplep->add(memberRef(fl, valuesVarp));
            samplep->add(".size(); ++__Vi) { if (__Vsample == ");
            samplep->add(memberRef(fl, valuesVarp));
            samplep->add("[__Vi]) { ");
            samplep->add(memberRef(fl, cpVarp));
            samplep->add(".incrementBin(__Voffset + __Vi); break; } } ");
            if (binp->iffp()) samplep->add("} ");
            samplep->add("__Voffset += static_cast<uint32_t>(");
            samplep->add(memberRef(fl, valuesVarp));
            samplep->add(".size()); ");
        }
        samplep->add("}");
        m_sampleFuncp->addStmtsp(samplep);

        const bool prot = v3Global.opt.protectIds();
        const string hier
            = VIdProtect::protectWordsIf(m_covergroupp->name() + "." + coverpointp->name(), prot);
        AstCStmt* const initp = new AstCStmt{fl};
        initp->add(memberRef(fl, cpVarp));
        initp->add(".init(\"" + hier + "\", " + std::to_string(atLeastValue)
                   + ", static_cast<uint32_t>(0");
        for (AstVar* const valuesVarp : valuesVars) {
            initp->add(" + ");
            initp->add(memberRef(fl, valuesVarp));
            initp->add(".size()");
        }
        initp->add(")); ");
        initp->add(memberRef(fl, cpVarp));
        initp->add(".setScoring(" + std::to_string(weight) + ", " + std::to_string(goal) + "); ");
        for (size_t binIndex = 0; binIndex < bins.size(); ++binIndex) {
            AstCoverBin* const binp = bins[binIndex];
            initp->add(memberRef(fl, cpVarp));
            if (binp->isArray()) {
                initp->add(".addArrayNamer(" + string{binp->binsType().binSetEnum()} + ", ");
                initp->add(memberRef(fl, valuesVars[binIndex]));
                initp->add(".size(), \"");
            } else {
                initp->add(".addSingleNamer(" + string{binp->binsType().binSetEnum()} + ", \"");
            }
            initp->add(VIdProtect::protectWordsIf(binp->name(), prot) + "\", \""
                       + VIdProtect::protectIf(binp->fileline()->filename(), prot) + "\", "
                       + std::to_string(binp->fileline()->lineno()) + ", "
                       + std::to_string(binp->fileline()->firstColumn()) + "); ");
        }
        m_constructorp->addStmtsp(initp);
        initCoverpointOptions(coverpointp, cpVarp, atLeastValue, weight, goal);
        if (v3Global.opt.coverage()) {
            const string page
                = VIdProtect::protectIf("v_covergroup/" + m_covergroupp->name(), prot);
            AstCStmt* const regp = new AstCStmt{fl};
            regp->add(memberRef(fl, cpVarp));
            regp->add(".registerBins(vlSymsp->_vm_contextp__->coveragep(), \"" + page + "\", "
                      + (m_covergroupp->cgPerInstance() ? "true" : "false") + ");");
            m_constructorp->addStmtsp(regp);
        }
        return true;
    }

    // An unsized array bin with enclosing-object bounds has a per-instance number of bins.
    // Build its selected value list in the embedded covergroup constructor, then use that list
    // both to size the runtime coverpoint and to map samples to array-bin indexes.  Restrict this
    // path to a coverpoint whose sole bin is the dynamic array; other forms retain their existing
    // diagnostics rather than silently changing bin numbering.
    bool generateEmbeddedRangeArrayBins(AstCoverpoint* coverpointp, AstNodeExpr* exprp,
                                        int atLeastValue, int weight, int goal) {
        AstCoverBin* const binp = VN_CAST(coverpointp->binsp(), CoverBin);
        if (!m_enclosingHandlep || !binp || binp->nextp() || !binp->isArray()
            || !VN_IS(binp->arraySizep(), Unbounded) || !binp->binsType().binIsNormal()
            || binp->transp() || binp->isWildcard() || !VN_IS(binp->rangesp(), InsideRange)
            || binp->rangesp()->nextp() || exprp->width() > 64)
            return false;
        AstInsideRange* const rangep = VN_AS(binp->rangesp(), InsideRange);
        if (VN_IS(rangep->lhsp(), Unbounded) || VN_IS(rangep->rhsp(), Unbounded)) return false;
        if (VN_IS(rangep->lhsp(), Const) && VN_IS(rangep->rhsp(), Const)) return false;

        FileLine* const fl = binp->fileline();
        const string suffix = sanitizeGeneratedName(coverpointp->name());
        AstCDType* const valuesDTypep = new AstCDType{fl, "std::vector<uint64_t>"};
        v3Global.rootp()->typeTablep()->addTypesp(valuesDTypep);
        AstVar* const valuesVarp
            = new AstVar{fl, VVarType::MEMBER, "__VdynValues_" + suffix, valuesDTypep};
        valuesVarp->isStatic(false);
        m_covergroupp->addMembersp(valuesVarp);

        AstNodeExpr* filterp = nullptr;
        const auto filterIt = m_binFilters.find(binp);
        if (filterIt != m_binFilters.end()) {
            filterp = VN_AS(filterIt->second->exprp()->cloneTree(false), NodeExpr);
            AstCExpr* const itemp = new AstCExpr{fl, "__Vvalue"};
            itemp->dtypeFrom(exprp);
            if (VN_IS(filterp, LambdaArgRef)) {
                filterp->deleteTree();
                filterp = itemp;
            } else {
                const CoverBinItemSubstituter substituter{filterp, itemp};
                itemp->deleteTree();
                if (substituter.unsupported()) {
                    filterp->deleteTree();
                    return false;
                }
            }
        }

        AstCStmt* const valuesInitp = new AstCStmt{fl};
        valuesInitp->add("{ const uint64_t __Vlo = static_cast<uint64_t>(");
        valuesInitp->add(rangep->lhsp()->cloneTree(false));
        valuesInitp->add("); const uint64_t __Vhi = static_cast<uint64_t>(");
        valuesInitp->add(rangep->rhsp()->cloneTree(false));
        valuesInitp->add("); if ((__Vhi >= __Vlo) && ((__Vhi - __Vlo) >= "
                         + std::to_string(COVER_BINS_LIMIT)
                         + "ULL)) VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Dynamic coverage "
                           "bin range exceeds limit\"); for (uint64_t __Vvalue = __Vlo; "
                           "__Vvalue <= __Vhi; ++__Vvalue) { if (");
        if (filterp) {
            valuesInitp->add(filterp);
        } else {
            valuesInitp->add("true");
        }
        valuesInitp->add(") { ");
        valuesInitp->add(memberRef(fl, valuesVarp, VAccess::READWRITE));
        valuesInitp->add(".push_back(__Vvalue); } if (__Vvalue == UINT64_MAX) break; } }");
        m_constructorp->addStmtsp(valuesInitp);

        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            coverpointp->iffp(captureIffToTemp(iffp, "__VcpIff_" + suffix));
        }
        const bool crossFed = m_crossedCpNames.count(coverpointp->name()) != 0;
        AstVar* const cpVarp = new AstVar{fl, VVarType::MEMBER, "__Vcp_" + coverpointp->name(),
                                          vlCoverpointType(fl, 1)};
        cpVarp->isStatic(false);
        m_covergroupp->addMembersp(cpVarp);
        m_cpVars.push_back(cpVarp);
        m_cpVarMap[coverpointp->name()] = cpVarp;

        AstCStmt* const samplep = new AstCStmt{fl};
        if (crossFed) {
            samplep->add(memberRef(fl, cpVarp));
            samplep->add(".clearHitList(); ");
        }
        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            samplep->add("if (");
            samplep->add(iffp->cloneTree(false));
            samplep->add(") ");
        }
        if (AstNodeExpr* const iffp = binp->iffp()) {
            samplep->add("if (");
            samplep->add(iffp->cloneTree(false));
            samplep->add(") ");
        }
        samplep->add("{ const uint64_t __Vsample = static_cast<uint64_t>(");
        samplep->add(exprp->cloneTree(false));
        samplep->add("); for (uint32_t __Vi = 0; __Vi < ");
        samplep->add(memberRef(fl, valuesVarp));
        samplep->add(".size(); ++__Vi) { if (__Vsample == ");
        samplep->add(memberRef(fl, valuesVarp));
        samplep->add("[__Vi]) { ");
        samplep->add(memberRef(fl, cpVarp));
        samplep->add(".incrementBin(__Vi); break; } } }");
        m_sampleFuncp->addStmtsp(samplep);

        const bool prot = v3Global.opt.protectIds();
        const string hier
            = VIdProtect::protectWordsIf(m_covergroupp->name() + "." + coverpointp->name(), prot);
        AstCStmt* const initp = new AstCStmt{fl};
        initp->add(memberRef(fl, cpVarp));
        initp->add(".init(\"" + hier + "\", " + std::to_string(atLeastValue) + ", ");
        initp->add(memberRef(fl, valuesVarp));
        initp->add(".size()); ");
        initp->add(memberRef(fl, cpVarp));
        initp->add(".setScoring(" + std::to_string(weight) + ", " + std::to_string(goal) + "); ");
        initp->add(memberRef(fl, cpVarp));
        initp->add(".addArrayNamer(" + string{binp->binsType().binSetEnum()} + ", ");
        initp->add(memberRef(fl, valuesVarp));
        initp->add(".size(), \"" + VIdProtect::protectWordsIf(binp->name(), prot) + "\", \""
                   + VIdProtect::protectIf(fl->filename(), prot) + "\", "
                   + std::to_string(fl->lineno()) + ", " + std::to_string(fl->firstColumn())
                   + ");");
        m_constructorp->addStmtsp(initp);
        initCoverpointOptions(coverpointp, cpVarp, atLeastValue, weight, goal);
        if (v3Global.opt.coverage()) {
            const string page
                = VIdProtect::protectIf("v_covergroup/" + m_covergroupp->name(), prot);
            AstCStmt* const regp = new AstCStmt{fl};
            regp->add(memberRef(fl, cpVarp));
            regp->add(".registerBins(vlSymsp->_vm_contextp__->coveragep(), \"" + page + "\", "
                      + (m_covergroupp->cgPerInstance() ? "true" : "false") + ");");
            m_constructorp->addStmtsp(regp);
        }
        return true;
    }

    // Individual equality targets of an array bin (bins b[] = {values/ranges}), in order.
    // An open-ended bound ('$', AstUnbounded) resolves to the coverpoint domain: '[lo:$]'
    // covers [lo:maxVal] and '[$:hi]' covers [0:hi].  One target is produced per value; a
    // range whose resolved size would exceed COVER_BINS_LIMIT (e.g. an open '[lo:$]' over a
    // wide coverpoint) is unsupported -- emits COVERIGN, sets unsupportedOut, yields nothing.
    bool binFilterPasses(AstCoverBin* binp, AstConst* valuep, bool& supportedOut) {
        const auto filterIt = m_binFilters.find(binp);
        if (filterIt == m_binFilters.end()) return true;
        AstNodeExpr* exprp = VN_AS(filterIt->second->exprp()->cloneTree(false), NodeExpr);
        if (VN_IS(exprp, LambdaArgRef)) {
            exprp->deleteTree();
            exprp = valuep->cloneTree(false);
        } else {
            const CoverBinItemSubstituter substituter{exprp, valuep};
            if (substituter.unsupported()) supportedOut = false;
        }
        if (supportedOut) exprp = V3Const::constifyEdit(exprp);
        const AstConst* const resultp = VN_CAST(exprp, Const);
        if (supportedOut && !resultp) supportedOut = false;
        const bool result = resultp && resultp->toSInt() != 0;
        exprp->deleteTree();
        if (!supportedOut) {
            binp->v3error("Unsupported: non-constant expression in coverage bin 'with' filter.");
        }
        return result;
    }

    static const AstNodeExpr* stripFilterExtend(const AstNodeExpr* exprp) {
        while (true) {
            if (const AstExtend* const extp = VN_CAST(exprp, Extend)) {
                exprp = extp->lhsp();
            } else if (const AstExtendS* const extp = VN_CAST(exprp, ExtendS)) {
                exprp = extp->lhsp();
            } else {
                return exprp;
            }
        }
    }

    static const AstConst* filterConstant(const AstNodeExpr* exprp) {
        if (const AstConst* const constp = VN_CAST(exprp, Const)) return constp;
        if (const AstEnumItemRef* const refp = VN_CAST(exprp, EnumItemRef))
            return VN_CAST(refp->itemp()->valuep(), Const);
        if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            if (refp->varp()->isParam()) return VN_CAST(refp->varp()->valuep(), Const);
        }
        return nullptr;
    }

    static bool collectFilterEqualityPoints(const AstNodeExpr* exprp,
                                            std::vector<uint64_t>& points) {
        if (const AstLogNot* const notp = VN_CAST(exprp, LogNot))
            return collectFilterEqualityPoints(notp->lhsp(), points);
        if (const AstLogOr* const orp = VN_CAST(exprp, LogOr))
            return collectFilterEqualityPoints(orp->lhsp(), points)
                   && collectFilterEqualityPoints(orp->rhsp(), points);
        if (const AstLogAnd* const andp = VN_CAST(exprp, LogAnd))
            return collectFilterEqualityPoints(andp->lhsp(), points)
                   && collectFilterEqualityPoints(andp->rhsp(), points);
        if (const AstInside* const insidep = VN_CAST(exprp, Inside)) {
            if (!VN_IS(stripFilterExtend(insidep->exprp()), LambdaArgRef)) return false;
            for (const AstNode* itemp = insidep->itemsp(); itemp; itemp = itemp->nextp()) {
                const AstConst* const constp = filterConstant(VN_CAST(itemp, NodeExpr));
                if (!constp || constp->num().isFourState() || constp->num().isOpaque())
                    return false;
                points.push_back(constp->toUQuad());
            }
            return true;
        }
        if (VN_IS(exprp, Const)) return true;
        if (!VN_IS(exprp, Eq) && !VN_IS(exprp, EqCase) && !VN_IS(exprp, EqWild)
            && !VN_IS(exprp, Neq) && !VN_IS(exprp, NeqCase))
            return false;
        const AstNodeBiop* const comparep = VN_AS(exprp, NodeBiop);
        const AstNodeExpr* const lhsp = stripFilterExtend(comparep->lhsp());
        const AstNodeExpr* const rhsp = stripFilterExtend(comparep->rhsp());
        const AstConst* const constp = filterConstant(VN_IS(lhsp, LambdaArgRef) ? rhsp : lhsp);
        if (!constp || (!VN_IS(lhsp, LambdaArgRef) && !VN_IS(rhsp, LambdaArgRef))
            || constp->num().isFourState() || constp->num().isOpaque())
            return false;
        points.push_back(constp->toUQuad());
        return true;
    }

    bool symbolicArrayIntervals(AstCoverBin* binp, AstNodeExpr* exprp,
                                std::vector<std::pair<uint64_t, uint64_t>>& selected) {
        const int width = exprp->width();
        if (width < 1 || width > 64 || exprp->isSigned()) return false;
        const uint64_t maxVal = width == 64 ? UINT64_MAX : (1ULL << width) - 1;
        std::vector<std::pair<uint64_t, uint64_t>> source;
        if (!extractRangeIntervals(binp, maxVal, source)) return false;
        std::vector<uint64_t> points;
        const auto filterIt = m_binFilters.find(binp);
        if (filterIt != m_binFilters.end()
            && !collectFilterEqualityPoints(VN_AS(filterIt->second->exprp(), NodeExpr), points))
            return false;
        for (const auto& range : source) {
            const uint64_t lo = range.first;
            const uint64_t hi = range.second;
            if (lo > hi || hi > maxVal) return false;
            std::vector<uint64_t> starts{lo};
            for (const uint64_t point : points) {
                if (point > lo && point <= hi) starts.push_back(point);
                if (point >= lo && point < hi) starts.push_back(point + 1);
            }
            std::sort(starts.begin(), starts.end());
            starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
            for (size_t i = 0; i < starts.size(); ++i) {
                const uint64_t end = i + 1 < starts.size() ? starts[i + 1] - 1 : hi;
                V3Number number{binp->fileline(), width, 0};
                number.setQuad(starts[i]);
                AstConst* const valuep = new AstConst{binp->fileline(), number};
                bool supported = true;
                const bool include = binFilterPasses(binp, valuep, supported);
                valuep->deleteTree();
                if (!supported) return false;
                if (include) selected.emplace_back(starts[i], end);
            }
        }
        return true;
    }

    bool emitSymbolicArrayBins(AstCoverpoint* coverpointp, AstCoverBin* binp, AstNodeExpr* exprp,
                               AstVar* cpVarp, int count, int& idx,
                               std::vector<AstCStmt*>& namerStmts) {
        std::vector<std::pair<uint64_t, uint64_t>> selected;
        if (!symbolicArrayIntervals(binp, exprp, selected)) return false;
        // The cardinality of the full 64-bit domain is 2^64, which cannot be represented in a
        // uint64_t.  Partition that domain directly.  This also avoids enumerating the source
        // range, as required for constructs such as bins b[16] =
        // {[64'h0:64'hffff_ffff_ffff_ffff]}.
        if (exprp->width() == 64 && selected.size() == 1 && selected[0].first == 0
            && selected[0].second == UINT64_MAX) {
            namerStmts.push_back(makeNamer(cpVarp, binp, count));
            if (count == 1) {
                V3Number loNum{binp->fileline(), 64, 0};
                V3Number hiNum{binp->fileline(), 64, 0};
                loNum.setQuad(0);
                hiNum.setQuad(UINT64_MAX);
                AstConst* const lop = new AstConst{binp->fileline(), loNum};
                AstConst* const hip = new AstConst{binp->fileline(), hiNum};
                emitConvHitIf(coverpointp, binp, cpVarp, idx++,
                              makeRangeCondition(binp->fileline(), exprp, lop, hip));
                lop->deleteTree();
                hip->deleteTree();
                return true;
            }
            const uint64_t divisor = static_cast<uint64_t>(count);
            uint64_t perBin = UINT64_MAX / divisor;
            uint64_t remainder = UINT64_MAX % divisor;
            if (++remainder == divisor) {
                ++perBin;
                remainder = 0;
            }
            uint64_t current = 0;
            for (int bin = 0; bin < count; ++bin) {
                const uint64_t take = bin == count - 1 ? perBin + remainder : perBin;
                const uint64_t high = bin == count - 1 ? UINT64_MAX : current + take - 1;
                V3Number loNum{binp->fileline(), 64, 0};
                V3Number hiNum{binp->fileline(), 64, 0};
                loNum.setQuad(current);
                hiNum.setQuad(high);
                AstConst* const lop = new AstConst{binp->fileline(), loNum};
                AstConst* const hip = new AstConst{binp->fileline(), hiNum};
                emitConvHitIf(coverpointp, binp, cpVarp, idx++,
                              makeRangeCondition(binp->fileline(), exprp, lop, hip));
                lop->deleteTree();
                hip->deleteTree();
                if (bin != count - 1) current = high + 1;
            }
            return true;
        }
        uint64_t total = 0;
        for (const auto& range : selected) {
            const uint64_t size = range.second - range.first + 1;
            if (size > UINT64_MAX - total) return false;
            total += size;
        }
        namerStmts.push_back(makeNamer(cpVarp, binp, count));
        const uint64_t perBin = std::max<uint64_t>(1, total / static_cast<uint64_t>(count));
        uint64_t left = total;
        size_t interval = 0;
        uint64_t current = selected.empty() ? 0 : selected.front().first;
        for (int bin = 0; bin < count; ++bin) {
            uint64_t take = bin == count - 1 ? left : std::min(perBin, left);
            left -= take;
            AstNodeExpr* condp = nullptr;
            while (take) {
                const uint64_t available = selected[interval].second - current + 1;
                const uint64_t amount = std::min(take, available);
                V3Number loNum{binp->fileline(), exprp->width(), 0};
                V3Number hiNum{binp->fileline(), exprp->width(), 0};
                loNum.setQuad(current);
                hiNum.setQuad(current + amount - 1);
                AstConst* const lop = new AstConst{binp->fileline(), loNum};
                AstConst* const hip = new AstConst{binp->fileline(), hiNum};
                AstNodeExpr* const matchp
                    = amount == 1
                          ? static_cast<AstNodeExpr*>(new AstEqCase{
                                binp->fileline(), exprp->cloneTree(false), lop->cloneTree(false)})
                          : makeRangeCondition(binp->fileline(), exprp, lop, hip);
                lop->deleteTree();
                hip->deleteTree();
                condp = condp ? new AstOr{binp->fileline(), condp, matchp} : matchp;
                take -= amount;
                current += amount;
                if (current > selected[interval].second && ++interval < selected.size())
                    current = selected[interval].first;
            }
            if (condp) emitConvHitIf(coverpointp, binp, cpVarp, idx, condp);
            ++idx;
        }
        return true;
    }

    std::vector<AstNodeExpr*> extractArrayValues(AstCoverBin* arrayBinp, AstNodeExpr* exprp,
                                                 bool& unsupportedOut) {
        unsupportedOut = false;
        const int width = exprp->width();
        const uint64_t maxVal = (width >= 64) ? UINT64_MAX : ((1ULL << width) - 1);
        std::vector<AstNodeExpr*> values;
        for (AstNode* rangep = arrayBinp->rangesp(); rangep; rangep = rangep->nextp()) {
            if (AstInsideRange* const irp = VN_CAST(rangep, InsideRange)) {
                AstNodeExpr* const lhsp = V3Const::constifyEdit(irp->lhsp());
                AstNodeExpr* const rhsp = V3Const::constifyEdit(irp->rhsp());
                const bool loUnb = VN_IS(lhsp, Unbounded);
                const bool hiUnb = VN_IS(rhsp, Unbounded);
                AstConst* const minp = VN_CAST(lhsp, Const);
                AstConst* const maxp = VN_CAST(rhsp, Const);
                if ((!minp && !loUnb) || (!maxp && !hiUnb)) {
                    arrayBinp->v3error("Non-constant expression in array bins range; "
                                       "range bounds must be constants");
                    return values;
                }
                if ((minp && minp->num().isFourState()) || (maxp && maxp->num().isFourState())) {
                    arrayBinp->v3error("Four-state (x/z) value in array bins range bound; "
                                       "range bounds must be two-state constants");
                    return values;
                }
                const uint64_t lo = loUnb ? 0 : minp->toUQuad();
                const uint64_t hi = hiUnb ? maxVal : maxp->toUQuad();
                if (hi < lo) continue;  // empty range contributes no bins
                // Guard against a '$'-bounded or otherwise huge range exploding the bin count.
                const uint64_t span = hi - lo;  // == valueCount - 1 (no overflow: hi >= lo)
                if (span >= static_cast<uint64_t>(COVER_BINS_LIMIT)
                    || values.size() + span + 1 > static_cast<uint64_t>(COVER_BINS_LIMIT)) {
                    arrayBinp->v3warn(COVERIGN, "Unsupported: array 'bins' covering more than "
                                                    << COVER_BINS_LIMIT
                                                    << " values (e.g. an open '[lo:$]' range over "
                                                       "a wide coverpoint); bin ignored");
                    unsupportedOut = true;
                    for (AstNodeExpr* const vp : values) VL_DO_DANGLING(pushDeletep(vp), vp);
                    values.clear();
                    return values;
                }
                for (uint64_t v = lo; v <= hi; ++v) {
                    V3Number number{irp->fileline(), width, 0};
                    number.setQuad(v);
                    AstConst* const valuep = new AstConst{irp->fileline(), number};
                    bool supported = true;
                    if (binFilterPasses(arrayBinp, valuep, supported)) {
                        values.push_back(valuep);
                    } else {
                        valuep->deleteTree();
                    }
                    if (!supported) {
                        unsupportedOut = true;
                        break;
                    }
                }
            } else if (VN_IS(rangep, Const)) {
                AstConst* const valuep = VN_AS(rangep->cloneTree(false), Const);
                if (arrayBinp->isWildcard() && valuep->num().isFourState()) {
                    // An unsized wildcard array has one bin for each value
                    // matching the pattern, not one bin for the pattern itself.
                    // Keep enumeration bounded just like explicit value ranges.
                    if (width >= 64 || maxVal >= COVER_BINS_LIMIT
                        || values.size() + maxVal + 1 > COVER_BINS_LIMIT) {
                        arrayBinp->v3warn(COVERIGN, "Unsupported: wildcard array 'bins' "
                                                    "covering more than "
                                                        << COVER_BINS_LIMIT << " values");
                        unsupportedOut = true;
                        valuep->deleteTree();
                        for (AstNodeExpr* const previousp : values) previousp->deleteTree();
                        values.clear();
                        return values;
                    }
                    uint64_t mask = 0;
                    uint64_t target = 0;
                    for (int bit = 0; bit < width; ++bit) {
                        if (valuep->num().bitIs0(bit) || valuep->num().bitIs1(bit)) {
                            mask |= 1ULL << bit;
                            if (valuep->num().bitIs1(bit)) target |= 1ULL << bit;
                        }
                    }
                    for (uint64_t value = 0; value <= maxVal; ++value) {
                        if ((value & mask) != target) continue;
                        V3Number number{valuep->fileline(), width, 0};
                        number.setQuad(value);
                        AstConst* const expandedp = new AstConst{valuep->fileline(), number};
                        bool supported = true;
                        if (binFilterPasses(arrayBinp, expandedp, supported)) {
                            values.push_back(expandedp);
                        } else {
                            expandedp->deleteTree();
                        }
                        if (!supported) {
                            unsupportedOut = true;
                            break;
                        }
                    }
                    valuep->deleteTree();
                    if (unsupportedOut) {
                        for (AstNodeExpr* const previousp : values) previousp->deleteTree();
                        values.clear();
                        return values;
                    }
                    continue;
                }
                bool supported = true;
                if (binFilterPasses(arrayBinp, valuep, supported)) {
                    values.push_back(valuep);
                } else {
                    valuep->deleteTree();
                }
                if (!supported) unsupportedOut = true;
            } else {
                arrayBinp->v3error("Non-constant expression in array bins value list; "
                                   "values must be constants");
                return values;
            }
            if (unsupportedOut) {
                for (AstNodeExpr* const valuep : values) valuep->deleteTree();
                values.clear();
                return values;
            }
        }
        return values;
    }

    // Emit a 'this->m_cp.addSingleNamer/addArrayNamer(...)' statement for one bin
    AstCStmt* makeNamer(AstVar* cpVarp, AstCoverBin* binp, int count) {
        FileLine* const fl = binp->fileline();
        AstCStmt* const cs = new AstCStmt{fl};
        cs->add(memberRef(fl, cpVarp));
        // Under --protect-ids the filename and bin name flow into the coverage database
        // verbatim, so obfuscate them exactly as line/toggle coverage points are (whole-
        // unit filename, per-word bin name).  A no-op when --protect-ids is off.
        const bool prot = v3Global.opt.protectIds();
        const std::string loc = "\"" + VIdProtect::protectIf(fl->filename(), prot) + "\", "
                                + std::to_string(fl->lineno()) + ", "
                                + std::to_string(fl->firstColumn()) + ");";
        const std::string binName = VIdProtect::protectWordsIf(binp->name(), prot);
        if (count < 0) {  // single bin
            cs->add(".addSingleNamer(" + std::string{binp->binsType().binSetEnum()} + ", \""
                    + binName + "\", " + loc);
        } else {  // value array bin
            cs->add(".addArrayNamer(" + std::string{binp->binsType().binSetEnum()} + ", "
                    + std::to_string(count) + ", \"" + binName + "\", " + loc);
        }
        return cs;
    }

    // Emit 'if (iff && cond) m_cp.incrementBin(idx);' (or recordHit, + illegal action) in sample()
    // Where a bin's hit is recorded in the runtime VlCoverpoint member.
    struct ConvBinTarget final {
        AstVar* cpVarp;  // the __Vcp_<coverpoint> member
        int idx;  // bin index within that coverpoint
        bool isNormal;  // Normal -> incrementBin (count + cross hit list); else recordHit (count)
    };

    // Emit 'this->m_cp.incrementBin(idx);' (Normal) or '.recordHit(idx);'
    // (ignore/illegal/default).
    AstNodeStmt* makeRuntimeBinHit(FileLine* fl, const ConvBinTarget& tgt) {
        AstCStmt* const cs = new AstCStmt{fl};
        cs->add(memberRef(fl, tgt.cpVarp));
        cs->add((tgt.isNormal ? ".incrementBin(" : ".recordHit(") + std::to_string(tgt.idx)
                + ");");
        return cs;
    }

    // Merge all alternatives of one transition bin before recording a sample hit.
    AstVar* newTransitionHitVar(AstCoverBin* binp) {
        FileLine* const fl = binp->fileline();
        AstVar* const hitVarp = new AstVar{fl, VVarType::MEMBER,
                                           "__VtransHit" + std::to_string(m_transitionHitIndex++),
                                           binp->findBitDType()};
        m_covergroupp->addMembersp(hitVarp);
        m_sampleFuncp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, hitVarp, VAccess::WRITE},
                                               new AstConst{fl, AstConst::BitFalse{}}});
        return hitVarp;
    }

    void emitTransitionBinHit(AstCoverpoint* coverpointp, AstCoverBin* binp,
                              const ConvBinTarget& tgt, AstVar* hitVarp) {
        FileLine* const fl = binp->fileline();
        AstNodeStmt* const actionp = makeRuntimeBinHit(fl, tgt);
        if (binp->binsType() == VCoverBinsType::BINS_ILLEGAL) {
            actionp->addNext(makeIllegalBinAction(
                fl, "Illegal transition bin " + binp->prettyNameQ() + " hit in coverpoint "
                        + coverpointp->prettyNameQ()));
        }
        m_sampleFuncp->addStmtsp(
            new AstIf{fl, new AstVarRef{fl, hitVarp, VAccess::READ}, actionp});
    }

    void emitConvHitIf(AstCoverpoint* coverpointp, AstCoverBin* binp, AstVar* cpVarp, int idx,
                       AstNodeExpr* condp) {
        FileLine* const fl = binp->fileline();
        AstNode* actionp = makeRuntimeBinHit(fl, {cpVarp, idx, binp->binsType().binIsNormal()});
        if (binp->binsType() == VCoverBinsType::BINS_ILLEGAL) {
            actionp->addNext(makeIllegalBinAction(fl, "Illegal bin " + binp->prettyNameQ()
                                                          + " hit in coverpoint "
                                                          + coverpointp->prettyNameQ()));
        }
        AstNodeExpr* const guardedp = applyBinIffCondition(coverpointp, binp, fl, condp);
        UASSERT_OBJ(m_sampleFuncp, binp, "sample() CFunc not set for coverpoint");
        m_sampleFuncp->addStmtsp(new AstIf{fl, guardedp, actionp, nullptr});
    }

    // Record a matching transition alternative. The runtime bin increments once after
    // all alternatives have been evaluated for this sample.
    void addConvTransHitIf(AstCoverpoint* coverpointp, AstCoverBin* binp, AstVar* hitVarp,
                           AstNodeExpr* condp) {
        FileLine* const fl = binp->fileline();
        AstNodeExpr* const guardedp = applyBinIffCondition(coverpointp, binp, fl, condp);
        UASSERT_OBJ(m_sampleFuncp, binp, "sample() CFunc not set for transition bin");
        m_sampleFuncp->addStmtsp(
            new AstIf{fl, guardedp,
                      new AstAssign{fl, new AstVarRef{fl, hitVarp, VAccess::WRITE},
                                    new AstConst{fl, AstConst::BitTrue{}}}});
    }

    void generateTransitionBin(AstCoverpoint* coverpointp, AstCoverBin* binp, AstNodeExpr* exprp,
                               AstVar* cpVarp, int& idx, std::vector<AstCStmt*>& namerStmts) {
        std::vector<AstCoverTransSet*> sets;
        for (AstNode* setp = binp->transp(); setp; setp = setp->nextp())
            sets.push_back(VN_AS(setp, CoverTransSet));

        const bool array = binp->isArray();
        const AstNodeExpr* const sizep = binp->arraySizep();
        const bool sized = array && sizep && !VN_IS(sizep, Unbounded);
        const AstConst* const sizeConstp = VN_CAST(sizep, Const);
        if (sized
            && (!sizeConstp || sizeConstp->toSInt() <= 0
                || sizeConstp->toSInt() > COVER_BINS_LIMIT)) {
            binp->v3error("Explicit coverage bin array size must be a constant in the range 1 to "
                          << COVER_BINS_LIMIT << ".");
            return;
        }
        if (array) {
            // A transition array needs one element for every concrete transition. Until
            // range/list expansion is available, refuse such items instead of merging them.
            for (AstCoverTransSet* const setp : sets) {
                for (AstCoverTransItem* itemp = setp->itemsp(); itemp;
                     itemp = VN_AS(itemp->nextp(), CoverTransItem)) {
                    AstNode* const valuep = itemp->valuesp();
                    if (!valuep || valuep->nextp() || VN_IS(valuep, InsideRange)) {
                        binp->v3error("Unsupported: transition bin array item with multiple "
                                      "or ranged values.");
                        return;
                    }
                }
            }
        }

        const int count
            = array ? (sized ? sizeConstp->toSInt() : static_cast<int>(sets.size())) : 1;
        namerStmts.push_back(makeNamer(cpVarp, binp, array ? count : -1));
        const size_t perBin
            = array ? (sized ? std::max<size_t>(1, sets.size() / count) : 1) : sets.size();
        size_t nextSet = 0;
        for (int bin = 0; bin < count; ++bin) {
            const size_t endSet
                = bin == count - 1 ? sets.size() : std::min(sets.size(), nextSet + perBin);
            AstVar* const hitVarp = newTransitionHitVar(binp);
            while (nextSet < endSet)
                generateSingleTransitionCode(coverpointp, binp, exprp, hitVarp, sets[nextSet++]);
            emitTransitionBinHit(coverpointp, binp,
                                 {cpVarp, idx++, binp->binsType().binIsNormal()}, hitVarp);
        }
    }

    // Route a coverpoint through a VlCoverpoint member: emit the member, its sample()
    // increments, the constructor configuration (init + namers), and registration.
    void generateCoverpoint(AstCoverpoint* coverpointp, AstNodeExpr* exprp, int atLeastValue,
                            int weight, int goal) {
        FileLine* const fl = coverpointp->fileline();
        UINFO(4, "  Generating VlCoverpoint member: " << coverpointp->name());

        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            coverpointp->iffp(
                captureIffToTemp(iffp, "__VcpIff_" + sanitizeGeneratedName(coverpointp->name())));
        }

        // Size the hit list to the gen-time max bin overlap (1 unless cross-fed with
        // overlapping ranges), so no cross hit is ever dropped and storage is minimal.
        const bool crossFed = m_crossedCpNames.count(coverpointp->name()) != 0;
        const int hitBound = computeHitListBound(coverpointp, exprp, crossFed);
        UINFO(6, "    Hit-list bound (max bin overlap) = " << hitBound);
        AstVar* const cpVarp = new AstVar{fl, VVarType::MEMBER, "__Vcp_" + coverpointp->name(),
                                          vlCoverpointType(fl, hitBound)};
        cpVarp->isStatic(false);
        m_covergroupp->addMembersp(cpVarp);
        m_cpVars.push_back(cpVarp);
        m_cpVarMap[coverpointp->name()] = cpVarp;

        // A cross reads this coverpoint's hit list, so clear it at the start of the
        // coverpoint's sample() contribution (before any incrementBin appends to it).
        if (crossFed) {
            AstCStmt* const clrp = new AstCStmt{fl};
            clrp->add(memberRef(fl, cpVarp));
            clrp->add(".clearHitList();");
            UASSERT_OBJ(m_sampleFuncp, coverpointp, "sample() CFunc not set for clearHitList");
            m_sampleFuncp->addStmtsp(clrp);
        }

        // Walk bins (non-default, then default), assigning sequential indices that match the
        // namer append order; emit sample increments and collect namer statements.
        std::vector<AstCStmt*> namerStmts;
        std::vector<AstCoverBin*> defaultBins;
        int idx = 0;
        for (AstNode* binp = coverpointp->binsp(); binp; binp = binp->nextp()) {
            AstCoverBin* const cbinp = VN_AS(binp, CoverBin);
            if (cbinp->binsType() == VCoverBinsType::BINS_DEFAULT) {
                defaultBins.push_back(cbinp);
                continue;
            }
            if (cbinp->binsType() == VCoverBinsType::BINS_AUTO) {
                // A malformed automatic bin was already diagnosed by
                // expandAutomaticBins; do not issue a second array error.
                continue;
            }
            if (cbinp->transp()) {
                generateTransitionBin(coverpointp, cbinp, exprp, cpVarp, idx, namerStmts);
                continue;
            }
            if (cbinp->isArray()) {  // value array: bins b[N] = {...} -> b[0]..b[N-1]
                const AstNodeExpr* const sizep = cbinp->arraySizep();
                const bool sized = sizep && !VN_IS(sizep, Unbounded);
                const AstConst* const sizeConstp = VN_CAST(sizep, Const);
                if (sized
                    && (!sizeConstp || sizeConstp->toSInt() <= 0
                        || sizeConstp->toSInt() > COVER_BINS_LIMIT)) {
                    cbinp->v3error("Explicit coverage bin array size must be a constant in the "
                                   "range 1 to "
                                   << COVER_BINS_LIMIT << ".");
                    continue;
                }
                bool needsSymbolic = false;
                if (sized) {
                    const int width = exprp->width();
                    const uint64_t maxVal = width >= 64 ? UINT64_MAX : (1ULL << width) - 1;
                    std::vector<std::pair<uint64_t, uint64_t>> ranges;
                    if (extractRangeIntervals(cbinp, maxVal, ranges)) {
                        uint64_t valueCount = 0;
                        for (const auto& range : ranges) {
                            if (range.first > range.second) continue;
                            const uint64_t span = range.second - range.first;
                            if (span >= COVER_BINS_LIMIT
                                || valueCount + span + 1 > COVER_BINS_LIMIT) {
                                needsSymbolic = true;
                                break;
                            }
                            valueCount += span + 1;
                        }
                    }
                }
                if (needsSymbolic) {
                    if (!emitSymbolicArrayBins(coverpointp, cbinp, exprp, cpVarp,
                                               sizeConstp->toSInt(), idx, namerStmts)) {
                        cbinp->v3error("Unsupported: large coverage bin array cannot be "
                                       "partitioned exactly with its filter.");
                    }
                    continue;
                }
                bool unsupported = false;
                std::vector<AstNodeExpr*> values = extractArrayValues(cbinp, exprp, unsupported);
                if (unsupported) continue;  // bin ignored (COVERIGN emitted); reserve no slot
                const int count = sized ? sizeConstp->toSInt() : static_cast<int>(values.size());
                namerStmts.push_back(makeNamer(cpVarp, cbinp, count));
                const size_t perBin
                    = sized ? std::max<size_t>(1, values.size() / static_cast<size_t>(count)) : 1;
                size_t nextValue = 0;
                for (int bin = 0; bin < count; ++bin) {
                    const size_t endValue = bin == count - 1
                                                ? values.size()
                                                : std::min(values.size(), nextValue + perBin);
                    AstNodeExpr* condp = nullptr;
                    while (nextValue < endValue) {
                        AstNodeExpr* const matchp = new AstEqCase{
                            cbinp->fileline(), exprp->cloneTree(false), values[nextValue++]};
                        condp = condp ? new AstOr{cbinp->fileline(), condp, matchp} : matchp;
                    }
                    if (condp) emitConvHitIf(coverpointp, cbinp, cpVarp, idx, condp);
                    ++idx;
                }
            } else {
                namerStmts.push_back(makeNamer(cpVarp, cbinp, -1));
                // buildBinCondition is null for 'ignore_bins = default' (no ranges); the bin
                // still gets a reserved slot (recorded, never incremented).
                if (AstNodeExpr* const condp = buildBinCondition(cbinp, exprp))
                    emitConvHitIf(coverpointp, cbinp, cpVarp, idx, condp);
                ++idx;
            }
        }
        for (AstCoverBin* const defBinp : defaultBins) {
            namerStmts.push_back(makeNamer(cpVarp, defBinp, -1));
            emitConvHitIf(coverpointp, defBinp, cpVarp, idx++,
                          buildDefaultCondition(coverpointp, exprp, defBinp->fileline()));
        }

        // Transition coverpoints track the previous enabled sample. A disabled coverpoint
        // sample does not replace that value or break a pending transition sequence.
        if (coverpointHasTransition(coverpointp)) {
            AstVar* const prevVarp = VN_AS(coverpointp->user1p(), Var);
            AstVar* const validVarp = m_prevValidVars.at(coverpointp);
            AstNodeStmt* const updatep
                = new AstAssign{coverpointp->fileline(),
                                new AstVarRef{prevVarp->fileline(), prevVarp, VAccess::WRITE},
                                exprp->cloneTree(false)};
            updatep->addNext(
                new AstAssign{coverpointp->fileline(),
                              new AstVarRef{coverpointp->fileline(), validVarp, VAccess::WRITE},
                              new AstConst{coverpointp->fileline(), AstConst::BitTrue{}}});
            if (AstNodeExpr* const iffp = coverpointp->iffp()) {
                m_sampleFuncp->addStmtsp(
                    new AstIf{coverpointp->fileline(), iffp->cloneTree(false), updatep});
            } else {
                m_sampleFuncp->addStmtsp(updatep);
            }
        }

        // Constructor: init (allocates), namers, then registration (under --coverage).
        // Under --protect-ids the hierarchy and page string reach the coverage database
        // verbatim, so obfuscate them like line/toggle points (per-word hierarchy, whole-
        // unit page).  No-ops when --protect-ids is off.
        const bool prot = v3Global.opt.protectIds();
        const std::string hier
            = VIdProtect::protectWordsIf(m_covergroupp->name() + "." + coverpointp->name(), prot);
        AstCStmt* const initp = new AstCStmt{fl};
        initp->add(memberRef(fl, cpVarp));
        initp->add(".init(\"" + hier + "\", " + std::to_string(atLeastValue) + ", "
                   + std::to_string(idx) + ");");
        m_constructorp->addStmtsp(initp);
        AstCStmt* const scoringp = new AstCStmt{fl};
        scoringp->add(memberRef(fl, cpVarp));
        scoringp->add(".setScoring(" + std::to_string(weight) + ", " + std::to_string(goal)
                      + ");");
        m_constructorp->addStmtsp(scoringp);
        initCoverpointOptions(coverpointp, cpVarp, atLeastValue, weight, goal);
        for (AstCStmt* const ns : namerStmts) m_constructorp->addStmtsp(ns);
        if (v3Global.opt.coverage()) {
            const std::string page
                = VIdProtect::protectIf("v_covergroup/" + m_covergroupp->name(), prot);
            AstCStmt* const regp = new AstCStmt{fl};
            regp->add(memberRef(fl, cpVarp));
            regp->add(".registerBins(vlSymsp->_vm_contextp__->coveragep(), \"" + page + "\", "
                      + (m_covergroupp->cgPerInstance() ? "true" : "false") + ");");
            m_constructorp->addStmtsp(regp);
        }
    }

    // Track every live prefix of a transition sequence. A single position counter loses
    // overlapping starts such as 0,0,0,1 matching (0 => 0 => 1) at the last sample.
    void generateMultiValueTransitionCode(AstCoverpoint* coverpointp, AstCoverBin* binp,
                                          AstNodeExpr* exprp, AstVar* hitVarp,
                                          const std::vector<AstCoverTransItem*>& items) {
        FileLine* const fl = binp->fileline();
        const uint32_t sequenceIndex = m_transitionSeqIndex++;
        std::vector<AstVar*> prefixVars;
        prefixVars.reserve(items.size() - 1);
        for (size_t pos = 1; pos < items.size(); ++pos) {
            const string varName
                = "__VseqMatch" + std::to_string(sequenceIndex) + "_" + std::to_string(pos);
            AstVar* const varp = new AstVar{fl, VVarType::MEMBER, varName, binp->findBitDType()};
            m_covergroupp->addMembersp(varp);
            m_constructorp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, varp, VAccess::WRITE},
                                                    new AstConst{fl, AstConst::BitFalse{}}});
            prefixVars.push_back(varp);
        }

        // Test completion before modifying any prefix. Reverse-order updates below read
        // only the preceding sample's state, even when values repeat.
        AstNodeExpr* hitCondp
            = new AstAnd{fl, new AstVarRef{fl, prefixVars.back(), VAccess::READ},
                         buildTransitionItemCondition(binp, items.back(), exprp)};
        hitCondp = applyBinIffCondition(coverpointp, binp, fl, hitCondp);
        AstNodeStmt* const bodyp
            = new AstIf{fl, hitCondp,
                        new AstAssign{fl, new AstVarRef{fl, hitVarp, VAccess::WRITE},
                                      new AstConst{fl, AstConst::BitTrue{}}}};

        for (size_t pos = items.size() - 1; pos > 1; --pos) {
            AstNodeExpr* nextp
                = new AstAnd{fl, new AstVarRef{fl, prefixVars[pos - 2], VAccess::READ},
                             buildTransitionItemCondition(binp, items[pos - 1], exprp)};
            nextp = applyBinIffCondition(coverpointp, binp, fl, nextp);
            bodyp->addNext(
                new AstAssign{fl, new AstVarRef{fl, prefixVars[pos - 1], VAccess::WRITE}, nextp});
        }
        AstNodeExpr* firstp = buildTransitionItemCondition(binp, items[0], exprp);
        firstp = applyBinIffCondition(coverpointp, binp, fl, firstp);
        bodyp->addNext(
            new AstAssign{fl, new AstVarRef{fl, prefixVars[0], VAccess::WRITE}, firstp});

        if (AstNodeExpr* const iffp = coverpointp->iffp()) {
            m_sampleFuncp->addStmtsp(new AstIf{fl, iffp->cloneTree(false), bodyp});
        } else {
            m_sampleFuncp->addStmtsp(bodyp);
        }
    }

    // Create: $error(msg); $stop;  Used when an illegal bin is hit.
    AstNodeStmt* makeIllegalBinAction(FileLine* fl, const string& errMsg) {
        AstDisplay* const errorp
            = new AstDisplay{fl, VDisplayType::DT_ERROR, errMsg, nullptr, nullptr};
        errorp->fmtp()->timeunit(m_covergroupp->timeunit());
        static_cast<AstNode*>(errorp)->addNext(new AstStop{fl, true});
        return errorp;
    }

    // Clone a constant node, widening to targetWidth if needed (zero-extend).
    // Used to ensure comparisons use matching widths after V3Width has run.
    static AstConst* widenConst(FileLine* fl, AstConst* constp, int targetWidth) {
        if (constp->width() == targetWidth) return constp->cloneTree(false);
        V3Number num{fl, targetWidth, 0};
        num.opAssign(constp->num());
        return new AstConst{fl, num};
    }

    // Return a constant representation for a transition-bin value, if available.
    // Enum item references survive V3Width and therefore need resolving explicitly here.
    static AstConst* transitionValueConst(AstNodeExpr* valuep, int targetWidth) {
        if (AstConst* const constp = VN_CAST(valuep, Const)) {
            return widenConst(valuep->fileline(), constp, targetWidth);
        }
        if (AstEnumItemRef* const refp = VN_CAST(valuep, EnumItemRef)) {
            AstConst* const constp = VN_AS(refp->itemp()->valuep(), Const);
            return widenConst(valuep->fileline(), constp, targetWidth);
        }
        return nullptr;
    }

    // Build a range condition: minp <= exprp <= maxp.
    // Uses signed comparisons if exprp is signed; omits trivially-true bounds for unsigned.
    // All arguments are non-owning; clones exprp/minp/maxp as needed.
    AstNodeExpr* makeRangeCondition(FileLine* fl, AstNodeExpr* exprp, AstNodeExpr* minp,
                                    AstNodeExpr* maxp) {
        const int exprWidth = exprp->widthMin();
        AstConst* const minConstp = VN_AS(minp, Const);
        AstConst* const maxConstp = VN_AS(maxp, Const);
        // Widen constants to match expression width so post-V3Width nodes use correct macros
        AstConst* const minWidep = widenConst(fl, minConstp, exprWidth);
        AstConst* const maxWidep = widenConst(fl, maxConstp, exprWidth);
        if (exprp->isSigned()) {
            return new AstAnd{fl, new AstGteS{fl, exprp->cloneTree(false), minWidep},
                              new AstLteS{fl, exprp->cloneTree(false), maxWidep}};
        }
        // Unsigned: skip bounds that are trivially satisfied for the expression width
        const bool skipLowerCheck = (minConstp->toUQuad() == 0);
        bool skipUpperCheck = false;
        if (exprWidth <= 64) {
            const uint64_t maxVal
                = (exprWidth == 64) ? ~static_cast<uint64_t>(0) : ((1ULL << exprWidth) - 1ULL);
            skipUpperCheck = (maxConstp->toUQuad() == maxVal);
        }
        if (skipLowerCheck && skipUpperCheck) {
            VL_DO_DANGLING(pushDeletep(minWidep), minWidep);
            VL_DO_DANGLING(pushDeletep(maxWidep), maxWidep);
            return new AstConst{fl, AstConst::BitTrue{}};
        } else if (skipLowerCheck) {
            VL_DO_DANGLING(pushDeletep(minWidep), minWidep);
            return new AstLte{fl, exprp->cloneTree(false), maxWidep};
        } else if (skipUpperCheck) {
            VL_DO_DANGLING(pushDeletep(maxWidep), maxWidep);
            return new AstGte{fl, exprp->cloneTree(false), minWidep};
        } else {
            return new AstAnd{fl, new AstGte{fl, exprp->cloneTree(false), minWidep},
                              new AstLte{fl, exprp->cloneTree(false), maxWidep}};
        }
    }

    // Build a one-sided comparison for an open-ended bin range whose other bound is '$'.
    // '$' denotes the coverpoint domain extreme, so {[lo:$]} == (expr >= lo) and
    // {[$:hi]} == (expr <= hi).
    AstNodeExpr* makeOpenRangeCondition(FileLine* fl, AstNodeExpr* exprp, AstConst* boundp,
                                        bool isLowerBound) {
        AstConst* const widep = widenConst(fl, boundp, exprp->widthMin());
        if (isLowerBound) {
            if (exprp->isSigned()) return new AstGteS{fl, exprp->cloneTree(false), widep};
            return new AstGte{fl, exprp->cloneTree(false), widep};
        }
        if (exprp->isSigned()) return new AstLteS{fl, exprp->cloneTree(false), widep};
        return new AstLte{fl, exprp->cloneTree(false), widep};
    }

    // As above, but for a value captured when an embedded covergroup is constructed.  Width
    // resolution has already run, and the captured member retains the source expression's type.
    // These comparisons are introduced after V3Width, so explicitly size both operands.
    // Do not truncate a wide bound to the sampled value's width: an out-of-domain bound must
    // remain out of domain (rather than wrapping into a matching value).
    static AstNodeExpr* newRangeOperand(FileLine* fl, AstNodeExpr* exprp, int width,
                                        bool isSigned) {
        AstNodeExpr* const clonep = exprp->cloneTree(false);
        if (exprp->width() == width) return clonep;
        if (isSigned) return new AstExtendS{fl, clonep, width};
        return new AstExtend{fl, clonep, width};
    }

    // As for ranges, constructor-dependent singleton values may be wider than the sample.
    // Keep case equality so X/Z samples cannot match ordinary two-state values.
    static AstNodeExpr* newDynamicBinEquality(FileLine* fl, AstNodeExpr* exprp,
                                              AstNodeExpr* valuep) {
        const int width = std::max(exprp->width(), valuep->width());
        const bool isSigned = exprp->isSigned();
        return new AstEqCase{fl, newRangeOperand(fl, exprp, width, isSigned),
                             newRangeOperand(fl, valuep, width, isSigned)};
    }

    AstNodeExpr* makeDynamicRangeCondition(FileLine* fl, AstNodeExpr* exprp, AstNodeExpr* minp,
                                           AstNodeExpr* maxp) {
        const int width = std::max({exprp->width(), minp->width(), maxp->width()});
        const bool isSigned = exprp->isSigned();
        AstNodeExpr* const lowerValuep = newRangeOperand(fl, exprp, width, isSigned);
        AstNodeExpr* const upperValuep = newRangeOperand(fl, exprp, width, isSigned);
        AstNodeExpr* const lowerp = newRangeOperand(fl, minp, width, isSigned);
        AstNodeExpr* const upperp = newRangeOperand(fl, maxp, width, isSigned);
        if (isSigned) {
            return new AstAnd{fl, new AstGteS{fl, lowerValuep, lowerp},
                              new AstLteS{fl, upperValuep, upperp}};
        }
        return new AstAnd{fl, new AstGte{fl, lowerValuep, lowerp},
                          new AstLte{fl, upperValuep, upperp}};
    }

    AstNodeExpr* makeDynamicOpenRangeCondition(FileLine* fl, AstNodeExpr* exprp,
                                               AstNodeExpr* boundp, bool isLowerBound) {
        const int width = std::max(exprp->width(), boundp->width());
        const bool isSigned = exprp->isSigned();
        AstNodeExpr* const valuep = newRangeOperand(fl, exprp, width, isSigned);
        AstNodeExpr* const limitp = newRangeOperand(fl, boundp, width, isSigned);
        if (isLowerBound) {
            if (isSigned) return new AstGteS{fl, valuep, limitp};
            return new AstGte{fl, valuep, limitp};
        }
        if (isSigned) return new AstLteS{fl, valuep, limitp};
        return new AstLte{fl, valuep, limitp};
    }

    // Build condition for a single transition item.
    // Returns expression that checks if exprp matches the item's value/range list.
    // Overload for when the expression is a variable read -- creates and manages the VarRef
    // internally, so callers don't need to construct a temporary node.
    AstNodeExpr* buildTransitionItemCondition(AstCoverBin* binp, AstCoverTransItem* itemp,
                                              AstVar* varp) {
        AstNodeExpr* varRefp = new AstVarRef{varp->fileline(), varp, VAccess::READ};
        AstNodeExpr* const condp = buildTransitionItemCondition(binp, itemp, varRefp);
        VL_DO_DANGLING(pushDeletep(varRefp), varRefp);
        return condp;
    }

    // Non-owning: exprp is cloned internally; caller retains ownership of exprp.
    AstNodeExpr* buildTransitionItemCondition(AstCoverBin* binp, AstCoverTransItem* itemp,
                                              AstNodeExpr* exprp) {
        AstNodeExpr* condp = nullptr;

        for (AstNode* valp = itemp->valuesp(); valp; valp = valp->nextp()) {
            AstNodeExpr* singleCondp = nullptr;

            AstNodeExpr* const valuep = VN_AS(valp, NodeExpr);
            AstNodeExpr* comparep = transitionValueConst(valuep, exprp->widthMin());
            if (!comparep) comparep = valuep->cloneTree(false);
            if (binp->isWildcard()) {
                if (AstConst* const constp = VN_CAST(comparep, Const)) {
                    singleCondp = buildWildcardCondition(binp, exprp, constp);
                    VL_DO_DANGLING(pushDeletep(comparep), comparep);
                } else {
                    singleCondp
                        = new AstEqWild{valuep->fileline(), exprp->cloneTree(false), comparep};
                }
            } else {
                singleCondp = new AstEqCase{valuep->fileline(), exprp->cloneTree(false), comparep};
            }

            if (condp) {
                condp = new AstOr{itemp->fileline(), condp, singleCondp};
            } else {
                condp = singleCondp;
            }
        }

        return condp;
    }

    // Generate code for a single transition sequence (used by both regular and array bins)
    void generateSingleTransitionCode(AstCoverpoint* coverpointp, AstCoverBin* binp,
                                      AstNodeExpr* exprp, AstVar* hitVarp,
                                      AstCoverTransSet* transSetp) {
        UINFO(4, "      Generating code for transition sequence");

        // Get or create previous value variable
        AstVar* const prevVarp = createPrevValueVar(coverpointp, exprp);

        UASSERT_OBJ(
            transSetp, binp,
            "Transition bin has no transition set (transp() was checked before calling this)");

        // Get transition items (the sequence: item1 => item2 => item3)
        std::vector<AstCoverTransItem*> items;
        for (AstNode* itemp = transSetp->itemsp(); itemp; itemp = itemp->nextp())
            items.push_back(VN_AS(itemp, CoverTransItem));
        UASSERT_OBJ(!items.empty(), transSetp, "Transition set without items");

        for (AstCoverTransItem* const itemp : items) {
            if (itemp->repType() != VTransRepType::NONE) {
                itemp->v3error("Unsupported: '" << itemp->repType().ascii()
                                                << "' repetition in cover transition bin "
                                                << binp->prettyNameQ() << ".");
                return;
            }
        }

        if (items.size() == 1) {
            // Single item transition not valid (need at least 2 values for =>)
            binp->v3error("Transition requires at least two values");
            return;
        } else if (items.size() == 2) {
            // Simple two-value transition: (val1 => val2)
            // Use optimized direct comparison (no state machine needed)
            AstNodeExpr* const cond1p = buildTransitionItemCondition(binp, items[0], prevVarp);
            AstNodeExpr* const cond2p = buildTransitionItemCondition(binp, items[1], exprp);

            // Combine: prev matches val1 AND current matches val2
            AstNodeExpr* fullCondp = new AstAnd{
                binp->fileline(),
                new AstVarRef{binp->fileline(), m_prevValidVars.at(coverpointp), VAccess::READ},
                new AstAnd{binp->fileline(), cond1p, cond2p}};

            addConvTransHitIf(coverpointp, binp, hitVarp, fullCondp);

            UINFO(4, "        Successfully added 2-value transition if statement");
        } else {
            // Multi-value sequence (a => b => c => ...)
            // Use state machine to track position in sequence
            generateMultiValueTransitionCode(coverpointp, binp, exprp, hitVarp, items);
        }
    }

    // Append a "{ VlCoverpoint* __Vcx_cps[] = {&cp0, &cp1, ...}; <member>.<call> }" statement.
    AstCStmt* makeCrossCpsCall(FileLine* fl, const std::vector<AstVar*>& cpVars, AstVar* cxVarp,
                               const std::string& callText) {
        AstCStmt* const cs = new AstCStmt{fl};
        cs->add("{ VlCoverpoint* __Vcx_cps[] = {");
        for (size_t d = 0; d < cpVars.size(); ++d) {
            cs->add(d == 0 ? "&" : ", &");
            cs->add(memberRef(fl, cpVars[d]));
        }
        cs->add("}; ");
        cs->add(memberRef(fl, cxVarp));
        cs->add(callText);
        cs->add(" }");
        return cs;
    }

    struct CrossBinInfo final {
        std::string name;
        std::vector<std::pair<uint64_t, uint64_t>> intervals;
        bool known = false;
    };

    std::vector<CrossBinInfo> crossBinInfo(const std::string& cpName) {
        AstCoverpoint* const cpp = m_coverpointMap.at(cpName);
        const int width = cpp->exprp()->width();
        const uint64_t maxVal = width >= 64 ? UINT64_MAX : ((1ULL << width) - 1);
        std::vector<CrossBinInfo> result;
        for (AstNode* nodep = cpp->binsp(); nodep; nodep = nodep->nextp()) {
            AstCoverBin* const binp = VN_AS(nodep, CoverBin);
            if (!binp->binsType().binIsNormal()) continue;
            std::vector<std::vector<std::pair<uint64_t, uint64_t>>> slots;
            int count = 0;
            const bool known = appendBinCrossSlots(binp, maxVal, slots, count);
            for (int i = 0; i < count; ++i) {
                CrossBinInfo info;
                info.name = binp->name();
                if (binp->isArray()) info.name += "[" + std::to_string(i) + "]";
                info.known = known && static_cast<size_t>(i) < slots.size();
                if (info.known) info.intervals = std::move(slots[i]);
                result.push_back(std::move(info));
            }
        }
        return result;
    }

    bool selectCrossTuple(const AstCoverSelect* selp, const std::map<std::string, size_t>& dims,
                          const std::vector<std::vector<CrossBinInfo>>& bins,
                          const std::vector<uint32_t>& tuple, bool& unsupported) {
        if (selp->kind() == AstCoverSelect::Kind::AND) {
            // Check both sides even when the left side selects no tuples, so unsupported
            // selections on the right cannot silently become an empty cross bin.
            const bool lhs = selectCrossTuple(selp->lhsp(), dims, bins, tuple, unsupported);
            const bool rhs = selectCrossTuple(selp->rhsp(), dims, bins, tuple, unsupported);
            return lhs && rhs;
        }
        if (selp->kind() == AstCoverSelect::Kind::OR) {
            const bool lhs = selectCrossTuple(selp->lhsp(), dims, bins, tuple, unsupported);
            const bool rhs = selectCrossTuple(selp->rhsp(), dims, bins, tuple, unsupported);
            return lhs || rhs;
        }
        if (selp->kind() == AstCoverSelect::Kind::NOT) {
            return !selectCrossTuple(selp->lhsp(), dims, bins, tuple, unsupported);
        }
        const auto dimIt = dims.find(selp->coverpoint());
        if (dimIt == dims.end()) {
            unsupported = true;
            return false;
        }
        const size_t dim = dimIt->second;
        const CrossBinInfo& info = bins[dim][tuple[dim]];
        if (!selp->bin().empty() && info.name != selp->bin()
            && info.name.rfind(selp->bin() + "[", 0) != 0)
            return false;
        if (!selp->rangesp()) return true;
        if (!info.known) {
            unsupported = true;
            return false;
        }
        const int width = m_coverpointMap.at(selp->coverpoint())->exprp()->width();
        const uint64_t maxVal = width >= 64 ? UINT64_MAX : ((1ULL << width) - 1);
        for (AstNode* rp = selp->rangesp(); rp; rp = rp->nextp()) {
            RangeBounds rb;
            if (!constRangeBounds(rp, rb)) {
                unsupported = true;
                return false;
            }
            const uint64_t lo = rb.loUnbounded() ? 0 : rb.loConstp()->toUQuad();
            const uint64_t hi = rb.hiUnbounded() ? maxVal : rb.hiConstp()->toUQuad();
            for (const auto& interval : info.intervals) {
                if (interval.first <= hi && lo <= interval.second) return true;
            }
        }
        return false;
    }

    std::vector<AstCoverBin*> generateExplicitCrossBins(AstCoverCross* crossp, AstVar* cxVarp,
                                                        const std::vector<std::string>& cpNames) {
        std::vector<AstCoverBin*> explicitBins;
        if (!crossp->rawBodyp()) return explicitBins;
        std::map<std::string, size_t> dims;
        std::vector<std::vector<CrossBinInfo>> bins;
        std::vector<uint32_t> strides(cpNames.size(), 1);
        uint64_t product = 1;
        for (size_t d = 0; d < cpNames.size(); ++d) {
            dims.emplace(cpNames[d], d);
            bins.push_back(crossBinInfo(cpNames[d]));
            product *= bins.back().size();
        }
        for (size_t d = cpNames.size(); d > 1; --d)
            strides[d - 2] = strides[d - 1] * static_cast<uint32_t>(bins[d - 1].size());
        for (AstNode* nodep = crossp->rawBodyp(); nodep; nodep = nodep->nextp()) {
            AstCoverBin* const binp = VN_AS(nodep, CoverBin);
            AstCoverSelect* const selp = VN_CAST(binp->rangesp(), CoverSelect);
            if (!selp) continue;
            std::vector<uint32_t> tuple(cpNames.size());
            std::vector<uint32_t> selected;
            bool unsupported = false;
            for (uint64_t flat = 0; flat < product; ++flat) {
                for (size_t d = 0; d < cpNames.size(); ++d)
                    tuple[d] = (flat / strides[d]) % bins[d].size();
                if (selectCrossTuple(selp, dims, bins, tuple, unsupported))
                    selected.push_back(static_cast<uint32_t>(flat));
            }
            if (unsupported) {
                binp->v3warn(COVERIGN, "Unsupported: non-constant or unresolvable explicit "
                                       "coverage cross selection");
                continue;
            }
            if (AstNodeExpr* const iffp = binp->iffp()) {
                binp->iffp(
                    captureIffToTemp(iffp, "__VcrossBinIff" + std::to_string(m_binIffIndex++)));
            }
            AstCStmt* const addp = new AstCStmt{binp->fileline()};
            addp->add(memberRef(binp->fileline(), cxVarp));
            const std::string name
                = VIdProtect::protectIf(binp->name(), v3Global.opt.protectIds());
            addp->add(".addExplicitBin(\"" + name + "\", " + binp->binsType().binSetEnum()
                      + ", {");
            for (size_t i = 0; i < selected.size(); ++i) {
                if (i) addp->add(", ");
                addp->add(std::to_string(selected[i]));
            }
            addp->add("});");
            m_constructorp->addStmtsp(addp);
            explicitBins.push_back(binp);
        }
        AstCStmt* const finalizep = new AstCStmt{crossp->fileline()};
        finalizep->add(memberRef(crossp->fileline(), cxVarp));
        finalizep->add(".finalizeSelections();");
        m_constructorp->addStmtsp(finalizep);
        return explicitBins;
    }

    // Route a cross through a VlCoverCross member: emit the member, its constructor init +
    // registration, and the sample() call.  The feeding coverpoints are already generated
    // (their hit lists drive the cross), so only O(1) generated code is needed here.
    void generateCross(AstCoverCross* crossp) {
        FileLine* const fl = crossp->fileline();
        UINFO(4, "  Generating VlCoverCross member: " << crossp->name());

        if (AstNodeExpr* const iffp = crossp->iffp()) {
            crossp->iffp(
                captureIffToTemp(iffp, "__VcrossIff_" + sanitizeGeneratedName(crossp->name())));
        }

        // Resolve and unlink the coverpoint refs, in dimension order.  Every ref resolves to a
        // known coverpoint (a cross with an unresolvable item was dropped earlier).
        std::vector<AstVar*> cpVars;
        std::vector<std::string> cpNames;
        for (AstNode* itemp = crossp->itemsp(); itemp;) {
            AstNode* const nextp = itemp->nextp();
            AstCoverpointRef* const refp = VN_AS(itemp, CoverpointRef);
            const auto it = m_cpVarMap.find(refp->name());
            UASSERT_OBJ(it != m_cpVarMap.end(), crossp, "Cross references an unknown coverpoint");
            cpVars.push_back(it->second);
            cpNames.push_back(refp->name());
            VL_DO_DANGLING(pushDeletep(refp->unlinkFrBack()), refp);
            itemp = nextp;
        }
        const int dims = static_cast<int>(cpVars.size());

        if (!m_vlCoverCrossDTypep) {
            m_vlCoverCrossDTypep = new AstCDType{fl, "VlCoverCross"};
            v3Global.rootp()->typeTablep()->addTypesp(m_vlCoverCrossDTypep);
        }
        AstVar* const cxVarp
            = new AstVar{fl, VVarType::MEMBER, "__Vcx_" + crossp->name(), m_vlCoverCrossDTypep};
        cxVarp->isStatic(false);
        m_covergroupp->addMembersp(cxVarp);
        m_crossVars.push_back(cxVarp);

        int atLeast = m_covergroupp->cgAtLeast();
        int weight = 1;
        int goal = 100;
        for (AstNode* optionp = crossp->optionsp(); optionp; optionp = optionp->nextp()) {
            AstCoverOption* const optp = VN_AS(optionp, CoverOption);
            AstConst* const constp = VN_CAST(optp->valuep(), Const);
            if (!constp) continue;
            if (optp->optionType() == VCoverOptionType::AT_LEAST) {
                atLeast = constp->toSInt();
            } else if (optp->optionType() == VCoverOptionType::WEIGHT) {
                weight = constp->toSInt();
            } else if (optp->optionType() == VCoverOptionType::GOAL) {
                goal = constp->toSInt();
            }
        }

        // Constructor: init (after the coverpoints, which generate earlier) then registration.
        // Obfuscate the hierarchy/filename/page under --protect-ids as for coverpoints above.
        const bool prot = v3Global.opt.protectIds();
        const std::string hier
            = VIdProtect::protectWordsIf(m_covergroupp->name() + "." + crossp->name(), prot);
        const std::string initCall
            = ".init(\"" + hier + "\", " + std::to_string(dims) + ", __Vcx_cps, \""
              + VIdProtect::protectIf(fl->filename(), prot) + "\", " + std::to_string(fl->lineno())
              + ", " + std::to_string(fl->firstColumn()) + ");";
        m_constructorp->addStmtsp(makeCrossCpsCall(fl, cpVars, cxVarp, initCall));
        const std::vector<AstCoverBin*> explicitBins
            = generateExplicitCrossBins(crossp, cxVarp, cpNames);
        AstCStmt* const scoringp = new AstCStmt{fl};
        scoringp->add(memberRef(fl, cxVarp));
        scoringp->add(".setScoring(" + std::to_string(atLeast) + ", " + std::to_string(weight)
                      + ", " + std::to_string(goal) + ");");
        m_constructorp->addStmtsp(scoringp);
        if (v3Global.opt.coverage()) {
            const std::string page
                = VIdProtect::protectIf("v_covergroup/" + m_covergroupp->name(), prot);
            AstCStmt* const regp = new AstCStmt{fl};
            regp->add(memberRef(fl, cxVarp));
            regp->add(".registerBins(vlSymsp->_vm_contextp__->coveragep(), \"" + page + "\", "
                      + (m_covergroupp->cgPerInstance() ? "true" : "false") + ");");
            m_constructorp->addStmtsp(regp);
        }

        // sample(): after all coverpoints have sampled (cross loop runs after coverpoint loop).
        UASSERT_OBJ(m_sampleFuncp, crossp, "sample() CFunc not set for cross");
        AstNodeStmt* samplep = nullptr;
        const bool hasBinIff = std::any_of(explicitBins.begin(), explicitBins.end(),
                                           [](const AstCoverBin* binp) { return binp->iffp(); });
        if (hasBinIff) {
            AstCStmt* const cs = new AstCStmt{fl};
            cs->add("{ VlCoverpoint* __Vcx_cps[] = {");
            for (size_t d = 0; d < cpVars.size(); ++d) {
                cs->add(d == 0 ? "&" : ", &");
                cs->add(memberRef(fl, cpVars[d]));
            }
            cs->add("}; ");
            cs->add(memberRef(fl, cxVarp));
            cs->add(".sample(__Vcx_cps, {");
            for (size_t i = 0; i < explicitBins.size(); ++i) {
                if (i) cs->add(", ");
                if (AstNodeExpr* const iffp = explicitBins[i]->iffp()) {
                    cs->add("static_cast<bool>(");
                    cs->add(iffp->cloneTree(false));
                    cs->add(")");
                } else {
                    cs->add("true");
                }
            }
            cs->add("}); }");
            samplep = cs;
        } else {
            samplep = makeCrossCpsCall(fl, cpVars, cxVarp, ".sample(__Vcx_cps);");
        }
        if (AstNodeExpr* const iffp = crossp->iffp()) {
            m_sampleFuncp->addStmtsp(new AstIf{fl, iffp->cloneTree(false), samplep});
        } else {
            m_sampleFuncp->addStmtsp(samplep);
        }
    }

    void generateCrossCode(AstCoverCross* crossp) {
        UINFO(4, "  Generating code for cross: " << crossp->name());

        // The non-standard hierarchical/dotted cross item (e.g. 'cross a.b') is
        // not yet supported.  Standard bare-variable items have already become
        // implicit coverpoints in V3LinkParse.
        for (AstNode* itemp = crossp->itemsp(); itemp; itemp = itemp->nextp()) {
            const AstCoverpointRef* const refp = VN_AS(itemp, CoverpointRef);
            if (refp->exprp()) {
                refp->v3warn(COVERIGN,
                             "Unsupported: cross of hierarchical reference (implicit coverpoint)");
                return;
            }
        }

        // Every supported cross routes through a VlCoverCross member.
        generateCross(crossp);
    }

    // IEEE 1800-2023 19.5: a non-constant bin expression is evaluated when the covergroup
    // instance is constructed.  Embedded covergroups are represented as sibling classes; their
    // hidden enclosing pointer is initialized at the start of the constructor, before these
    // generated snapshots.  Return null for a non-embedded covergroup, preserving the diagnostic
    // for expressions that are not legal per-instance constants.
    AstNodeExpr* freezeEmbeddedBinExpr(AstNodeExpr* exprp) {
        if (!exprp || !m_enclosingHandlep) return nullptr;
        FileLine* const fl = exprp->fileline();
        AstVar* const boundp
            = new AstVar{fl, VVarType::MEMBER, "__VbinBound_" + std::to_string(m_binBoundIndex++),
                         exprp->dtypep()};
        boundp->isStatic(false);
        m_covergroupp->addMembersp(boundp);
        m_constructorp->addStmtsp(
            new AstAssign{fl, memberRef(fl, boundp, VAccess::WRITE), exprp->cloneTree(false)});
        return memberRef(fl, boundp);
    }

    AstNodeExpr* buildBinCondition(AstCoverBin* binp, AstNodeExpr* exprp) {
        // Get the range list from the bin
        AstNode* const rangep = binp->rangesp();
        if (!rangep) return nullptr;

        // Check if this is a wildcard bin
        const bool isWildcard = binp->isWildcard();

        // Build condition by OR-ing all ranges together
        AstNodeExpr* fullCondp = nullptr;

        for (AstNode* currRangep = rangep; currRangep; currRangep = currRangep->nextp()) {
            AstNodeExpr* rangeCondp = nullptr;

            if (AstInsideRange* irp = VN_CAST(currRangep, InsideRange)) {
                AstNodeExpr* const minExprp = irp->lhsp();
                AstNodeExpr* const maxExprp = irp->rhsp();
                AstConst* const minConstp = VN_CAST(minExprp, Const);
                AstConst* const maxConstp = VN_CAST(maxExprp, Const);
                const bool loUnbounded = VN_IS(minExprp, Unbounded);
                const bool hiUnbounded = VN_IS(maxExprp, Unbounded);
                if (loUnbounded || hiUnbounded) {
                    // Open-ended range: '$' is the coverpoint domain min/max, so the
                    // range reduces to a single inequality (e.g. {[10:$]} -> expr >= 10).
                    AstConst* const boundp = hiUnbounded ? minConstp : maxConstp;
                    if (loUnbounded && hiUnbounded) {
                        rangeCondp = new AstConst{irp->fileline(), AstConst::BitTrue{}};
                    } else if (!boundp) {
                        AstNodeExpr* const dynamicp
                            = freezeEmbeddedBinExpr(hiUnbounded ? minExprp : maxExprp);
                        if (!dynamicp) {
                            irp->v3error("Non-constant expression in bin range; "
                                         "range bounds must be constants");
                            return nullptr;
                        }
                        rangeCondp
                            = makeDynamicOpenRangeCondition(irp->fileline(), exprp, dynamicp,
                                                            /*isLowerBound=*/hiUnbounded);
                        VL_DO_DANGLING(pushDeletep(dynamicp), dynamicp);
                    } else if (boundp->num().isFourState()) {
                        irp->v3error("Four-state (x/z) value in bin range bound; "
                                     "range bounds must be two-state constants");
                        return nullptr;
                    } else {
                        rangeCondp = makeOpenRangeCondition(irp->fileline(), exprp, boundp,
                                                            /*isLowerBound=*/hiUnbounded);
                    }
                } else if (!minConstp || !maxConstp) {
                    AstNodeExpr* const minBoundp
                        = minConstp ? minExprp->cloneTree(false) : freezeEmbeddedBinExpr(minExprp);
                    AstNodeExpr* const maxBoundp
                        = maxConstp ? maxExprp->cloneTree(false) : freezeEmbeddedBinExpr(maxExprp);
                    if (!minBoundp || !maxBoundp) {
                        if (minBoundp) VL_DO_DANGLING(pushDeletep(minBoundp), minBoundp);
                        if (maxBoundp) VL_DO_DANGLING(pushDeletep(maxBoundp), maxBoundp);
                        irp->v3error("Non-constant expression in bin range; "
                                     "range bounds must be constants");
                        return nullptr;
                    }
                    rangeCondp
                        = makeDynamicRangeCondition(irp->fileline(), exprp, minBoundp, maxBoundp);
                    VL_DO_DANGLING(pushDeletep(minBoundp), minBoundp);
                    VL_DO_DANGLING(pushDeletep(maxBoundp), maxBoundp);
                } else if (minConstp->num().isFourState() || maxConstp->num().isFourState()) {
                    irp->v3error("Four-state (x/z) value in bin range bound; "
                                 "range bounds must be two-state constants");
                    return nullptr;
                } else if (minConstp->num().isCaseEq(maxConstp->num())) {
                    // Single value
                    if (isWildcard) {
                        rangeCondp = buildWildcardCondition(binp, exprp, minConstp);
                    } else {
                        rangeCondp = new AstEqCase{
                            binp->fileline(), exprp->cloneTree(false),
                            widenConst(binp->fileline(), minConstp, exprp->widthMin())};
                    }
                } else {
                    rangeCondp = makeRangeCondition(irp->fileline(), exprp, minExprp, maxExprp);
                }
            } else if (AstConst* constp = VN_CAST(currRangep, Const)) {
                if (isWildcard) {
                    rangeCondp = buildWildcardCondition(binp, exprp, constp);
                } else {
                    rangeCondp
                        = new AstEqCase{binp->fileline(), exprp->cloneTree(false),
                                        widenConst(binp->fileline(), constp, exprp->widthMin())};
                }
            } else if (AstVarRef* const refp = VN_CAST(currRangep, VarRef)) {
                // IEEE 1800-2023 19.5 permits a covergroup constructor
                // argument in a bin expression; it is fixed per instance,
                // though it need not be a compile-time constant.
                bool constructorArg = false;
                for (AstNode* stmtp = m_constructorp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                    if (AstVar* const argp = VN_CAST(stmtp, Var)) {
                        if (argp->direction() == VDirection::INPUT
                            && argp->name() == refp->varp()->name()) {
                            constructorArg = true;
                            break;
                        }
                    }
                }
                if (!constructorArg || isWildcard) {
                    currRangep->v3error("Non-constant expression in bin range; "
                                        "values must be constants or constructor arguments");
                    return nullptr;
                }
                m_memberMap.clear();
                AstVar* const memberp
                    = VN_CAST(m_memberMap.findMember(m_covergroupp, refp->varp()->name()), Var);
                UASSERT_OBJ(memberp, refp, "Covergroup constructor argument member missing");
                AstNodeExpr* const valuep = memberRef(refp->fileline(), memberp);
                rangeCondp = newDynamicBinEquality(binp->fileline(), exprp, valuep);
                VL_DO_DANGLING(pushDeletep(valuep), valuep);
            } else {
                AstNodeExpr* const dynamicp = freezeEmbeddedBinExpr(VN_CAST(currRangep, NodeExpr));
                if (!dynamicp || isWildcard) {
                    if (dynamicp) VL_DO_DANGLING(pushDeletep(dynamicp), dynamicp);
                    currRangep->v3error(
                        "Non-constant expression in bin range; values must be constants");
                    return nullptr;
                }
                rangeCondp = newDynamicBinEquality(binp->fileline(), exprp, dynamicp);
                VL_DO_DANGLING(pushDeletep(dynamicp), dynamicp);
            }

            UASSERT_OBJ(rangeCondp, binp, "rangeCondp is null after building range condition");
            fullCondp
                = fullCondp ? new AstOr{binp->fileline(), fullCondp, rangeCondp} : rangeCondp;
        }

        // A filtered bin contains only values satisfying 'with'.  Apply the same
        // predicate when computing a default bin; otherwise a filtered-out value
        // disappears from both the explicit and default bins.  For a scalar bin,
        // this also avoids enumerating a potentially wide value range.
        const auto filterIt = m_binFilters.find(binp);
        if (fullCondp && filterIt != m_binFilters.end()) {
            AstNodeExpr* filterp = VN_AS(filterIt->second->exprp()->cloneTree(false), NodeExpr);
            if (VN_IS(filterp, LambdaArgRef)) {
                filterp->deleteTree();
                filterp = exprp->cloneTree(false);
            } else {
                const CoverBinItemSubstituter substituter{filterp, exprp};
                if (substituter.unsupported()) {
                    binp->v3error("Unsupported: indexed 'item' in coverage bin 'with' filter.");
                    filterp->deleteTree();
                    return fullCondp;
                }
            }
            fullCondp = new AstLogAnd{binp->fileline(), fullCondp, filterp};
        }
        return fullCondp;
    }

    // Build a wildcard condition: (expr & mask) == (value & mask)
    // where mask has 1s for defined bits and 0s for wildcard bits
    // Non-owning: exprp is cloned internally; caller retains ownership.
    AstNodeExpr* buildWildcardCondition(AstCoverBin* binp, AstNodeExpr* exprp, AstConst* constp) {
        FileLine* const fl = binp->fileline();

        // Extract mask from constant (bits that are not X/Z)
        V3Number mask{constp, constp->width()};
        V3Number value{constp, constp->width()};

        for (int bit = 0; bit < constp->width(); ++bit) {
            if (constp->num().bitIs0(bit) || constp->num().bitIs1(bit)) {
                mask.setBit(bit, 1);
                value.setBit(bit, constp->num().bitIs1(bit) ? 1 : 0);
            } else {
                mask.setBit(bit, 0);
                value.setBit(bit, 0);
            }
        }

        // Generate: (expr & mask) == (value & mask)
        AstConst* const maskConstp = new AstConst{fl, mask};
        AstConst* const valueConstp = new AstConst{fl, value};

        AstNodeExpr* const exprMasked = new AstAnd{fl, exprp->cloneTree(false), maskConstp};
        AstNodeExpr* const valueMasked = new AstAnd{fl, valueConstp, maskConstp->cloneTree(false)};

        return new AstEqCase{fl, exprMasked, valueMasked};
    }

    void generateCoverageComputationCode() {
        UINFO(4, "  Generating coverage computation code");

        // Invalidate cache: addMembersp() calls in generateCoverpointCode/generateCrossCode
        // have added new members since the last scan, so clear before re-querying.
        m_memberMap.clear();
        AstVar* const optionVarp = VN_CAST(m_memberMap.findMember(m_covergroupp, "option"), Var);
        UASSERT_OBJ(optionVarp, m_covergroupp, "Covergroup options member missing");
        FileLine* const fl = m_covergroupp->fileline();
        AstCStmt* const initp = new AstCStmt{fl};
        initp->add(optionFieldRef(fl, optionVarp, "weight", VAccess::WRITE));
        initp->add(" = " + std::to_string(m_covergroupp->cgWeight()) + "; ");
        initp->add(optionFieldRef(fl, optionVarp, "goal", VAccess::WRITE));
        initp->add(" = " + std::to_string(m_covergroupp->cgGoal()) + ";");
        m_constructorp->addStmtsp(initp);

        // Find get_coverage() and get_inst_coverage() methods
        AstFunc* const getCoveragep
            = VN_CAST(m_memberMap.findMember(m_covergroupp, "get_coverage"), Func);
        AstFunc* const getInstCoveragep
            = VN_CAST(m_memberMap.findMember(m_covergroupp, "get_inst_coverage"), Func);

        // In merged mode the LRM returns type coverage unless explicitly asked
        // to track per-instance results.
        if (m_covergroupp->cgMergeInstances() && !m_covergroupp->cgGetInstCoverage()) {
            AstVar* const instReturnVarp = VN_AS(getInstCoveragep->fvarp(), Var);
            AstCStmt* const instQueryp = new AstCStmt{getInstCoveragep->fileline()};
            instQueryp->add(
                new AstVarRef{getInstCoveragep->fileline(), instReturnVarp, VAccess::WRITE});
            instQueryp->add(" = VlCovergroupRegistry::applyGoal(");
            instQueryp->add(
                new AstVarRef{getInstCoveragep->fileline(), m_registryVarp, VAccess::READ});
            instQueryp->add(".coverage(true), " + std::to_string(m_covergroupp->cgTypeGoal())
                            + ");");
            getInstCoveragep->addStmtsp(instQueryp);
        } else {
            generateCoverageMethodBody(getInstCoveragep, optionVarp);
        }

        // Generate code for pooled type-level coverage across live instances.
        AstVar* const coverageReturnVarp = VN_AS(getCoveragep->fvarp(), Var);
        if (m_covergroupp->cgTypeWeight() == 0) {
            getCoveragep->addStmtsp(new AstAssign{
                getCoveragep->fileline(),
                new AstVarRef{getCoveragep->fileline(), coverageReturnVarp, VAccess::WRITE},
                new AstConst{getCoveragep->fileline(), AstConst::RealDouble{}, 100.0}});
            return;
        }
        AstCStmt* const queryp = new AstCStmt{getCoveragep->fileline()};
        queryp->add(new AstVarRef{getCoveragep->fileline(), coverageReturnVarp, VAccess::WRITE});
        queryp->add(" = ");
        queryp->add(new AstVarRef{getCoveragep->fileline(), m_registryVarp, VAccess::READ});
        queryp->add(std::string{".coverage("}
                    + (m_covergroupp->cgMergeInstances() ? "true" : "false") + ");");
        getCoveragep->addStmtsp(queryp);
        AstCStmt* const goalp = new AstCStmt{getCoveragep->fileline()};
        goalp->add(new AstVarRef{getCoveragep->fileline(), coverageReturnVarp, VAccess::WRITE});
        goalp->add(" = VlCovergroupRegistry::applyGoal(");
        goalp->add(new AstVarRef{getCoveragep->fileline(), coverageReturnVarp, VAccess::READ});
        goalp->add(", " + std::to_string(m_covergroupp->cgTypeGoal()) + ");");
        getCoveragep->addStmtsp(goalp);
    }

    static AstNodeExpr* optionFieldRef(FileLine* fl, AstVar* optionVarp, const std::string& field,
                                       VAccess access) {
        AstStructDType* const structp = VN_AS(optionVarp->dtypep()->skipRefp(), StructDType);
        for (AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (memberp->name() != field) continue;
            AstStructSel* const selp
                = new AstStructSel{fl, new AstVarRef{fl, optionVarp, access}, field};
            selp->dtypeFrom(memberp);
            return selp;
        }
        optionVarp->v3fatalSrc("Covergroup option field missing: " << field);
        return nullptr;
    }

    void generateCoverageMethodBody(AstFunc* funcp, AstVar* optionVarp) {
        FileLine* const fl = funcp->fileline();
        AstVar* const returnVarp = VN_AS(funcp->fvarp(), Var);

        AstCStmt* const zeroWeightp = new AstCStmt{fl};
        zeroWeightp->add("if (");
        zeroWeightp->add(optionFieldRef(fl, optionVarp, "weight", VAccess::READ));
        zeroWeightp->add(" == 0) { ");
        zeroWeightp->add(new AstVarRef{fl, returnVarp, VAccess::WRITE});
        zeroWeightp->add(" = 100.0; return; }");
        funcp->addStmtsp(zeroWeightp);

        // Every coverpoint and cross holds its bins in the runtime (VlCoverpoint/VlCoverCross).
        // Sum their covered/total contributions via coverageParts (Normal bins only; ignore,
        // illegal, and default are excluded per LRM 19.5).  A covergroup with no coverpoints
        // (and hence no crosses) has nothing to cover and reports 100%.
        if (m_cpVars.empty()) {
            funcp->addStmtsp(new AstAssign{fl, new AstVarRef{fl, returnVarp, VAccess::WRITE},
                                           new AstConst{fl, AstConst::RealDouble{}, 100.0}});
            return;
        }
        AstCStmt* const headp = new AstCStmt{fl};
        headp->add("double __Vcov = 0.0; double __Vtot = 0.0;");
        funcp->addStmtsp(headp);
        for (AstVar* const cpVarp : m_cpVars) {
            AstCStmt* const cs = new AstCStmt{fl};
            cs->add("__Vcov += ");
            cs->add(memberRef(fl, cpVarp));
            cs->add(".weight() * ");
            cs->add(memberRef(fl, cpVarp));
            cs->add(".coverageScore(); __Vtot += ");
            cs->add(memberRef(fl, cpVarp));
            cs->add(".weight();");
            funcp->addStmtsp(cs);
        }
        // Each cross contributes one weighted item, irrespective of its tuple count.
        for (AstVar* const cxVarp : m_crossVars) {
            AstCStmt* const cs = new AstCStmt{fl};
            cs->add("__Vcov += ");
            cs->add(memberRef(fl, cxVarp));
            cs->add(".weight() * ");
            cs->add(memberRef(fl, cxVarp));
            cs->add(".coverageScore(); __Vtot += ");
            cs->add(memberRef(fl, cxVarp));
            cs->add(".weight();");
            funcp->addStmtsp(cs);
        }
        AstCStmt* const retp = new AstCStmt{fl};
        retp->add(new AstVarRef{fl, returnVarp, VAccess::WRITE});
        retp->add(" = VlCovergroupRegistry::applyGoal((__Vtot != 0.0) ? (__Vcov / __Vtot) : "
                  "100.0, ");
        retp->add(optionFieldRef(fl, optionVarp, "goal", VAccess::READ));
        retp->add(");");
        funcp->addStmtsp(retp);
    }

    // VISITORS
    static bool isEnclosingInstanceVar(const AstVar* varp) {
        return varp->isClassMember() && !varp->lifetime().isStatic() && !varp->isParam();
    }

    void rewriteThisRef(AstThisRef* refp, AstVar* handleVarp) {
        const AstClassRefDType* const refDTypep
            = VN_CAST(refp->dtypep()->skipRefp(), ClassRefDType);
        UASSERT_OBJ(refDTypep && refDTypep->classp() == m_covergroupp, refp,
                    "Unexpected this reference in embedded covergroup");
        AstNodeExpr* const newp = new AstVarRef{refp->fileline(), handleVarp, VAccess::READ};
        refp->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(refp), refp);
    }

    void rewriteVarRef(AstVarRef* refp, AstVar* handleVarp) {
        FileLine* const fl = refp->fileline();
        AstMemberSel* const selp
            = new AstMemberSel{fl, new AstVarRef{fl, handleVarp, VAccess::READ}, refp->varp()};
        selp->access(refp->access());
        refp->replaceWith(selp);
        VL_DO_DANGLING(pushDeletep(refp), refp);
    }

    void rewriteFTaskRef(AstNodeFTaskRef* refp, AstVar* handleVarp) {
        AstArg* argsp = refp->argsp();
        if (argsp) argsp->unlinkFrBackWithNext();
        AstMethodCall* const newp = new AstMethodCall{
            refp->fileline(), new AstVarRef{refp->fileline(), handleVarp, VAccess::READ},
            refp->name(), argsp};
        newp->taskp(refp->taskp());
        newp->classOrPackagep(refp->classOrPackagep());
        newp->dtypeFrom(refp);
        newp->didWidth(true);
        if (AstWith* const withp = refp->withp()) newp->withp(withp->unlinkFrBack());
        if (AstScopeName* const scopeNamep = refp->scopeNamep())
            newp->scopeNamep(scopeNamep->unlinkFrBack());
        refp->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(refp), refp);
    }

    bool isEmbeddedCovergroupVar(const AstVar* varp) const {
        if (!varp || !varp->isClassMember()) return false;
        const AstClassRefDType* const refp = VN_CAST(varp->dtypep()->skipRefp(), ClassRefDType);
        return refp && refp->classp() == m_covergroupp;
    }

    AstVar* findEmbeddedCovergroupVar() const {
        if (!m_enclosingClassp) return nullptr;
        for (AstNode* itemp = m_enclosingClassp->membersp(); itemp; itemp = itemp->nextp()) {
            if (AstVar* const varp = VN_CAST(itemp, Var)) {
                if (isEmbeddedCovergroupVar(varp)) return varp;
            }
        }
        // V3LinkParse always creates an implicit variable for an embedded covergroup.
        return nullptr;  // LCOV_EXCL_LINE
    }

    std::vector<AstNodeAssign*> findCovergroupConstructions() {
        std::vector<AstNodeAssign*> foundps;
        if (!m_embeddedVarp) return foundps;
        AstFunc* const enclosingNewp
            = VN_CAST(m_memberMap.findMember(m_enclosingClassp, "new"), Func);
        if (!enclosingNewp) return foundps;
        enclosingNewp->foreach([&](AstNodeAssign* asgnp) {
            const AstNew* const newp = VN_CAST(asgnp->rhsp(), New);
            const AstVarRef* const lhsRefp = VN_CAST(asgnp->lhsp(), VarRef);
            if (!newp || !lhsRefp || lhsRefp->varp() != m_embeddedVarp) return;
            const AstClassRefDType* const refp = VN_CAST(newp->dtypep(), ClassRefDType);
            if (refp && refp->classp() == m_covergroupp) foundps.push_back(asgnp);
        });
        return foundps;
    }

    AstNodeAssign* findInvalidEmbeddedCovergroupAssignment() {
        if (!m_embeddedVarp) return nullptr;
        std::set<const AstNodeAssign*> constructorAssignps;
        AstFunc* const enclosingNewp
            = VN_CAST(m_memberMap.findMember(m_enclosingClassp, "new"), Func);
        if (enclosingNewp) {
            enclosingNewp->foreach([&](AstNodeAssign* asgnp) {
                const AstVarRef* const refp = VN_CAST(asgnp->lhsp(), VarRef);
                if (refp && refp->varp() == m_embeddedVarp) constructorAssignps.insert(asgnp);
            });
        }
        AstNodeAssign* invalidp = nullptr;
        m_enclosingClassp->foreach([&](AstNodeAssign* asgnp) {
            if (invalidp || constructorAssignps.count(asgnp)) return;
            const AstVarRef* const refp = VN_CAST(asgnp->lhsp(), VarRef);
            if (refp && refp->varp() == m_embeddedVarp) invalidp = asgnp;
        });
        return invalidp;
    }

    std::set<const AstVar*> enclosingInstanceVars() const {
        std::set<const AstVar*> vars;
        if (m_enclosingClassp) {
            m_enclosingClassp->foreachMember([&](AstClass* const, AstVar* const varp) {
                if (isEnclosingInstanceVar(varp)) vars.insert(varp);
            });
        }
        return vars;
    }

    bool hasEnclosingEventRef(AstCovergroup* cgp) const {
        if (!m_embeddedVarp || !cgp->eventp()) return false;
        const std::set<const AstVar*> enclosingVars = enclosingInstanceVars();
        bool found = false;
        cgp->eventp()->foreach([&](AstVarRef* refp) {
            if (enclosingVars.count(refp->varp())) found = true;
        });
        return found;
    }

    static bool parseEmbeddedEventExpr(AstNodeExpr* exprp, AstVar*& baseVarp,
                                       AstVar*& memberVarp) {
        if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            baseVarp = refp->varp();
            memberVarp = nullptr;
            return true;
        }
        AstMemberSel* const selp = VN_CAST(exprp, MemberSel);
        if (!selp) return false;
        AstVarRef* const baseRefp = VN_CAST(selp->fromp(), VarRef);
        if (!baseRefp) return false;
        baseVarp = baseRefp->varp();
        memberVarp = selp->varp();
        return true;
    }

    bool isEventLvalue(AstNodeExpr* exprp, const EmbeddedEventTrigger& trigger) const {
        if (AstSel* const selp = VN_CAST(exprp, Sel)) exprp = selp->fromp();
        AstVar* baseVarp = nullptr;
        AstVar* memberVarp = nullptr;
        if (!parseEmbeddedEventExpr(exprp, baseVarp, memberVarp)) return false;
        return baseVarp == trigger.baseVarp && memberVarp == trigger.memberVarp;
    }

    AstNodeExpr* newEventRead(FileLine* fl, const EmbeddedEventTrigger& trigger) const {
        AstNodeExpr* const basep = new AstVarRef{fl, trigger.baseVarp, VAccess::READ};
        if (!trigger.memberVarp) return basep;
        AstMemberSel* const selp = new AstMemberSel{fl, basep, trigger.memberVarp};
        selp->access(VAccess::READ);
        return selp;
    }

    string eventPrevName(const EmbeddedEventTrigger& trigger, size_t triggerIndex) const {
        string name = "__Vcg_prev_" + m_embeddedVarp->name() + "_" + std::to_string(triggerIndex)
                      + "_" + trigger.baseVarp->name();
        if (trigger.memberVarp) name += "_" + trigger.memberVarp->name();
        return name;
    }

    AstNodeExpr* newEmbeddedVarNonNull(FileLine* fl) const {
        return new AstNeq{fl, new AstVarRef{fl, m_embeddedVarp, VAccess::READ},
                          new AstConst{fl, AstConst::Null{}}};
    }

    AstNodeStmt* newSampleStmt(FileLine* fl) const {
        AstMethodCall* const callp = new AstMethodCall{
            fl, new AstVarRef{fl, m_embeddedVarp, VAccess::READ}, "sample", nullptr};
        callp->taskp(m_sampleFuncp);
        callp->dtypeSetVoid();
        return callp->makeStmt();
    }

    void installEmbeddedEventFork(AstSenTree* eventp,
                                  const std::vector<AstNodeAssign*>& constructps) {
        // IEEE 1800-2023 19.3 samples coverpoints whenever their clocking event occurs. A
        // per-instance event cannot use V3Active's static sensitivity path, so spawn
        // 'fork forever begin @(event); cg.sample(); end join_none' after each construction.
        for (AstNodeAssign* const constructp : constructps) {
            FileLine* const fl = constructp->fileline();
            AstLoop* const loopp = new AstLoop{fl};
            loopp->addStmtsp(new AstEventControl{fl, eventp->cloneTree(false), nullptr});
            loopp->addStmtsp(new AstIf{fl, newEmbeddedVarNonNull(fl), newSampleStmt(fl)});
            AstFork* const forkp = new AstFork{fl, VJoinType::JOIN_NONE};
            forkp->immediateStart(true);
            forkp->addForksp(new AstBegin{fl, "", loopp, true});
            constructp->addNextHere(forkp);
        }
        VL_DO_DANGLING(pushDeletep(eventp), eventp);
    }

    AstNodeExpr* newEventReadyCondition(FileLine* fl, const EmbeddedEventTrigger& trigger) const {
        AstNodeExpr* const curp = newEventRead(fl, trigger);
        AstNodeExpr* const prevp = new AstVarRef{fl, trigger.prevVarp, VAccess::READ};
        AstNodeExpr* edgep = nullptr;
        // IEEE 1800-2023 9.4.2 detects edge-qualified events only on the expression's LSB,
        // while an implicit change event observes the complete expression.
        if (trigger.edgeType == VEdgeType::ET_POSEDGE) {
            edgep = new AstSel{fl, new AstAnd{fl, curp, new AstNot{fl, prevp}}, 0, 1};
        } else if (trigger.edgeType == VEdgeType::ET_NEGEDGE) {
            edgep = new AstSel{fl, new AstAnd{fl, new AstNot{fl, curp}, prevp}, 0, 1};
        } else if (trigger.edgeType == VEdgeType::ET_BOTHEDGE) {
            edgep = new AstSel{fl, new AstXor{fl, curp, prevp}, 0, 1};
        } else {
            edgep = new AstNeq{fl, curp, prevp};
        }
        return new AstLogAnd{fl, newEmbeddedVarNonNull(fl), edgep};
    }

    std::vector<EmbeddedEventTrigger> collectEmbeddedEventTriggers(AstCovergroup* cgp) {
        std::vector<EmbeddedEventTrigger> triggers;
        const std::set<const AstVar*> enclosingVars = enclosingInstanceVars();
        for (AstNode* senp = cgp->eventp()->sensesp(); senp; senp = senp->nextp()) {
            AstSenItem* const itemp = VN_AS(senp, SenItem);
            AstVar* baseVarp = nullptr;
            AstVar* memberVarp = nullptr;
            if (!parseEmbeddedEventExpr(itemp->sensp(), baseVarp, memberVarp)
                || !enclosingVars.count(baseVarp)) {
                return {};
            }
            triggers.emplace_back(itemp->fileline(), baseVarp, memberVarp, itemp->edgeType());
        }
        return triggers;
    }

    void installEmbeddedEventTriggers(std::vector<EmbeddedEventTrigger>& triggers,
                                      const std::vector<AstNodeAssign*>& constructps) {
        // Without --timing, approximate a per-instance event by sampling after assignments
        // within the enclosing class. External writes and exact scheduling cannot be observed.
        if (constructps.empty()) return;
        for (size_t triggerIndex = 0; triggerIndex < triggers.size(); ++triggerIndex) {
            EmbeddedEventTrigger& trigger = triggers[triggerIndex];
            std::vector<AstNodeAssign*> assignps;
            m_enclosingClassp->foreach([&](AstNodeAssign* asgnp) {
                if (isEventLvalue(asgnp->lhsp(), trigger)) assignps.push_back(asgnp);
            });
            if (assignps.empty()) {
                trigger.eventFl->v3warn(
                    COVERIGN, "Unsupported: 'covergroup' clocking event signal has no assignment "
                              "within the enclosing class; no coverage sampled. Use --timing for "
                              "full support.");
                continue;
            }
            AstNodeDType* const dtypep
                = trigger.memberVarp ? trigger.memberVarp->dtypep() : trigger.baseVarp->dtypep();
            AstVar* const prevVarp = new AstVar{trigger.eventFl, VVarType::MEMBER,
                                                eventPrevName(trigger, triggerIndex), dtypep};
            prevVarp->isStatic(false);
            m_enclosingClassp->addMembersp(prevVarp);
            trigger.prevVarp = prevVarp;
            for (AstNodeAssign* const asgnp : assignps) {
                FileLine* const fl = asgnp->fileline();
                AstIf* const ifp
                    = new AstIf{fl, newEventReadyCondition(fl, trigger), newSampleStmt(fl)};
                ifp->addNextHere(new AstAssign{fl,
                                               new AstVarRef{fl, trigger.prevVarp, VAccess::WRITE},
                                               newEventRead(fl, trigger)});
                asgnp->addNextHere(ifp);
            }
        }
    }

    void deleteCoverageItems() {
        for (AstCoverpoint* const cpp : m_coverpoints) {
            VL_DO_DANGLING(pushDeletep(cpp->unlinkFrBack()), cpp);
        }
        for (AstCoverCross* const crossp : m_coverCrosses) {
            VL_DO_DANGLING(pushDeletep(crossp->unlinkFrBack()), crossp);
        }
    }

    class FormalRefVisitor final : public VNVisitor {
        const std::set<const AstVar*>& m_constructorArgs;
        const std::map<const AstVar*, AstVar*>& m_replacements;
        AstMemberSel* m_memberSelp = nullptr;
        AstNode* m_offenderp = nullptr;

        void visit(AstMemberSel* nodep) override {
            if (m_offenderp) return;
            VL_RESTORER(m_memberSelp);
            if (!m_memberSelp) m_memberSelp = nodep;
            iterateChildren(nodep);
        }
        void visit(AstVarRef* nodep) override {
            const auto it = m_replacements.find(nodep->varp());
            if (it != m_replacements.end()) {
                if (!m_memberSelp || VN_IS(nodep->varp()->dtypep()->skipRefp(), ClassRefDType)) {
                    nodep->varp(it->second);
                } else {
                    m_offenderp = m_memberSelp;
                }
            } else if (m_memberSelp && m_constructorArgs.count(nodep->varp())) {
                m_offenderp = m_memberSelp;
            }
        }
        void visit(AstNode* nodep) override {
            if (!m_offenderp) iterateChildren(nodep);
        }

    public:
        FormalRefVisitor(const std::set<const AstVar*>& constructorArgs,
                         const std::map<const AstVar*, AstVar*>& replacements)
            : m_constructorArgs{constructorArgs}
            , m_replacements{replacements} {}
        void scan(AstNode* nodep) {
            if (nodep && !m_offenderp) iterate(nodep);
        }
        AstNode* offenderp() const { return m_offenderp; }
    };

    AstNode* findUnsupportedFormalRef() {
        std::set<const AstVar*> constructorArgs;
        std::map<const AstVar*, AstVar*> replacements;
        for (AstNode* stmtp = m_constructorp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const varp = VN_CAST(stmtp, Var);
            if (!varp || !varp->isIO()) continue;
            constructorArgs.insert(varp);
            AstVar* const memberp
                = VN_CAST(m_memberMap.findMember(m_covergroupp, varp->name()), Var);
            UASSERT_OBJ(memberp && memberp->isClassMember(), varp,
                        "Covergroup constructor argument missing persistent member");
            // A direct coverpoint reference resolves in the constructor's lexical scope and
            // therefore initially points at the constructor argument.  Sampling happens after
            // that argument is gone, so use the persistent covergroup member instead.
            replacements.emplace(varp, memberp);
        }
        FormalRefVisitor visitor{constructorArgs, replacements};
        for (AstCoverpoint* const cpp : m_coverpoints) {
            visitor.scan(cpp->exprp());
            visitor.scan(cpp->iffp());
        }
        for (AstCoverCross* const crossp : m_coverCrosses) visitor.scan(crossp->iffp());
        return visitor.offenderp();
    }

    AstVarRef* installEnclosingBackPointer(const std::vector<AstNodeAssign*>& constructps) {
        // Simple-case support for embedded covergroups (IEEE 1800-2023 19.4) whose
        // coverpoints reference members of the enclosing class ("Class members can be used
        // in coverpoint expressions").  The covergroup is lowered into a sibling class with
        // no implicit handle to the enclosing object, so such references would emit
        // uncompilable C++.  Add an explicit back-pointer member to the enclosing instance,
        // route the member references through it, and pass the enclosing object as a hidden
        // constructor argument.  This makes the pointer available both to per-instance bin
        // setup and to sample().  Returns an invalid reference if an outer class member cannot
        // be reached; otherwise returns an empty result.
        if (!m_enclosingClassp) return nullptr;  // Offending refs require an enclosing class

        AstVarRef* invalidp = nullptr;
        AstNode* offenderp = nullptr;
        std::set<const AstVar*> ownVars;
        for (AstNode* itemp = m_covergroupp->membersp(); itemp; itemp = itemp->nextp()) {
            if (const AstVar* const varp = VN_CAST(itemp, Var)) ownVars.insert(varp);
        }
        const std::set<const AstVar*> enclosingVars = enclosingInstanceVars();
        std::vector<AstVarRef*> refsToRewrite;
        std::vector<AstThisRef*> thisRefsToRewrite;
        std::vector<AstNodeFTaskRef*> ftaskRefsToRewrite;
        const auto scan = [&](AstNode* rootp) {
            rootp->foreach([&](AstVarRef* refp) {
                if (invalidp) return;
                const AstVar* const varp = refp->varp();
                if (!isEnclosingInstanceVar(varp) || ownVars.count(varp)) return;
                if (!enclosingVars.count(varp)) {
                    invalidp = refp;
                    return;
                }
                refsToRewrite.push_back(refp);
                if (!offenderp) offenderp = refp;
            });
            if (invalidp) return;
            rootp->foreach([&](AstThisRef* refp) {
                const AstClassRefDType* const refDTypep
                    = VN_CAST(refp->dtypep()->skipRefp(), ClassRefDType);
                if (refDTypep && refDTypep->classp() == m_covergroupp) {
                    thisRefsToRewrite.push_back(refp);
                    if (!offenderp) offenderp = refp;
                }
            });
            rootp->foreach([&](AstNodeFTaskRef* refp) {
                if (!VN_IS(refp, FuncRef) && !VN_IS(refp, TaskRef)) return;
                const AstNodeFTask* const taskp = refp->taskp();
                if (!taskp || !taskp->classMethod() || taskp->isStatic()) return;
                const AstClass* const classp = VN_CAST(refp->classOrPackagep(), Class);
                if (!classp || !AstClass::isClassExtendedFrom(m_enclosingClassp, classp)) return;
                ftaskRefsToRewrite.push_back(refp);
                if (!offenderp) offenderp = refp;
            });
        };
        for (AstCoverpoint* const cpp : m_coverpoints) scan(cpp);
        for (AstCoverCross* const crossp : m_coverCrosses) scan(crossp);
        if (invalidp || !offenderp) return invalidp;

        UASSERT_OBJ(m_embeddedVarp, m_covergroupp, "Embedded covergroup variable not found");
        // Commit: add the back-pointer member, rewrite the references, initialize the handle.
        FileLine* const fl = m_covergroupp->fileline();
        AstClassRefDType* const enclDTypep = new AstClassRefDType{fl, m_enclosingClassp, nullptr};
        enclDTypep->rawPointer(true);
        v3Global.rootp()->typeTablep()->addTypesp(enclDTypep);
        AstVar* const handleVarp
            = new AstVar{fl, VVarType::MEMBER, "__Vcg_enclosingp", enclDTypep};
        handleVarp->isStatic(false);
        m_covergroupp->addMembersp(handleVarp);
        m_enclosingHandlep = handleVarp;

        // Route each enclosing-member reference through the back-pointer: 'm' -> 'h.m'.
        for (AstVarRef* const refp : refsToRewrite) { rewriteVarRef(refp, handleVarp); }
        for (AstThisRef* const refp : thisRefsToRewrite) { rewriteThisRef(refp, handleVarp); }
        for (AstNodeFTaskRef* const refp : ftaskRefsToRewrite) {
            rewriteFTaskRef(refp, handleVarp);
        }

        // Pass the enclosing object as a hidden constructor argument.  Initializing the pointer
        // at the start of the covergroup constructor lets generated per-instance bin setup use
        // enclosing members before any coverpoint or cross runtime is initialized.
        AstVar* const enclosingArgp
            = new AstVar{fl, VVarType::BLOCKTEMP, "__Vcg_enclosing_arg", enclDTypep};
        enclosingArgp->funcLocal(true);
        enclosingArgp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        enclosingArgp->direction(VDirection::INPUT);
        AstAssign* const initp = new AstAssign{fl, new AstVarRef{fl, handleVarp, VAccess::WRITE},
                                               new AstVarRef{fl, enclosingArgp, VAccess::READ}};
        static_cast<AstNode*>(enclosingArgp)->addNext(initp);
        if (m_constructorp->stmtsp()) {
            m_constructorp->stmtsp()->addHereThisAsNext(enclosingArgp);
        } else {
            m_constructorp->addStmtsp(enclosingArgp);
        }
        for (AstNodeAssign* const constructp : constructps) {
            FileLine* const cfl = constructp->fileline();
            AstNew* const newp = VN_AS(constructp->rhsp(), New);
            AstCExpr* const thisp = new AstCExpr{cfl, "this"};
            thisp->dtypep(enclDTypep);
            AstArg* const argp = new AstArg{cfl, "", thisp};
            if (newp->argsp()) {
                newp->argsp()->addHereThisAsNext(argp);
            } else {
                newp->addArgsp(argp);
            }
        }
        return nullptr;
    }

    void visit(AstClass* nodep) override {
        UINFO(9, "Visiting class: " << nodep->name() << " isCovergroup=" << nodep->isCovergroup());
        if (nodep->isCovergroup()) {
            VL_RESTORER(m_covergroupp);
            VL_RESTORER(m_embeddedVarp);
            VL_RESTORER(m_sampleFuncp);
            VL_RESTORER(m_constructorp);
            VL_RESTORER_CLEAR(m_coverpoints);
            VL_RESTORER_CLEAR(m_coverpointMap);
            VL_RESTORER_CLEAR(m_coverCrosses);
            m_covergroupp = nodep;
            m_embeddedVarp = findEmbeddedCovergroupVar();
            m_sampleFuncp = nullptr;
            m_constructorp = nullptr;
            m_enclosingHandlep = nullptr;
            std::vector<EmbeddedEventTrigger> embeddedEventTriggers;
            AstSenTree* embeddedEventForkp = nullptr;

            // Extract and store the clocking event from AstCovergroup node
            // The parser creates this node to preserve the event information
            bool hasUnsupportedEvent = false;
            for (AstNode* itemp = nodep->membersp(); itemp;) {
                AstNode* const nextp = itemp->nextp();
                if (AstCovergroup* const cgp = VN_CAST(itemp, Covergroup)) {
                    // Store the event in the global map for V3Active to retrieve later
                    // V3LinkParse only creates this sentinel AstCovergroup node when a clocking
                    // event exists, so cgp->eventp() is always non-null here.
                    UASSERT_OBJ(cgp->eventp(), cgp,
                                "Sentinel AstCovergroup in class must have non-null eventp");
                    if (hasEnclosingEventRef(cgp)) {
                        UASSERT_OBJ(m_embeddedVarp, cgp,
                                    "Embedded covergroup event has no instance variable");
                        // IEEE 1800-2023 19.4 permits assignment to an embedded covergroup
                        // variable only in the enclosing class's new method.
                        if (AstNodeAssign* const invalidp
                            = findInvalidEmbeddedCovergroupAssignment()) {
                            invalidp->v3error(
                                "Embedded covergroup variable "
                                << m_embeddedVarp->prettyNameQ()
                                << " may only be assigned in the enclosing class's 'new' method "
                                   "(IEEE 1800-2023 19.4).");
                            hasUnsupportedEvent = true;
                            VL_DO_DANGLING(pushDeletep(cgp->unlinkFrBack()), cgp);
                            itemp = nextp;
                            continue;
                        }
                        if (v3Global.opt.timing().isSetTrue()) {
                            embeddedEventForkp = cgp->eventp()->unlinkFrBack();
                        } else {
                            embeddedEventTriggers = collectEmbeddedEventTriggers(cgp);
                            if (embeddedEventTriggers.empty()) {
                                cgp->v3warn(COVERIGN,
                                            "Unsupported: 'covergroup' clocking event on complex "
                                            "member expression; use --timing for full support.");
                                hasUnsupportedEvent = true;
                            }
                        }
                        VL_DO_DANGLING(pushDeletep(cgp->unlinkFrBack()), cgp);
                        itemp = nextp;
                        continue;
                    }
                    // V3Active handles events that do not depend on an enclosing instance.
                    UINFO(4, "Keeping covergroup event node for V3Active: " << nodep->name());
                    itemp = nextp;
                    continue;
                }
                itemp = nextp;
            }

            // If covergroup has unsupported clocking event, skip processing it
            // but still clean up coverpoints so they don't reach downstream passes
            if (hasUnsupportedEvent) {
                iterateChildren(nodep);
                deleteCoverageItems();
                return;
            }

            // Find the sample() method and constructor
            m_sampleFuncp = VN_CAST(m_memberMap.findMember(nodep, "sample"), Func);
            // V3LinkParse always synthesizes a sample() method for every covergroup, and the
            // sampling-code generation below dereferences m_sampleFuncp unconditionally.
            UASSERT_OBJ(m_sampleFuncp, nodep, "Covergroup missing synthesized sample() method");
            m_sampleFuncp->isCovergroupSample(true);
            m_constructorp = VN_CAST(m_memberMap.findMember(nodep, "new"), Func);
            UINFO(9, "Found sample() method: " << (m_sampleFuncp ? "yes" : "no"));
            UINFO(9, "Found constructor: " << (m_constructorp ? "yes" : "no"));

            iterateChildren(nodep);

            if (AstNode* const offenderp = findUnsupportedFormalRef()) {
                offenderp->v3warn(COVERIGN, "Unsupported: 'covergroup' coverpoint dereferencing a "
                                            "non-class constructor argument; ignoring covergroup "
                                                << nodep->prettyNameQ());
                deleteCoverageItems();
                if (embeddedEventForkp) {
                    VL_DO_DANGLING(pushDeletep(embeddedEventForkp), embeddedEventForkp);
                }
                return;
            }

            const std::vector<AstNodeAssign*> constructps = findCovergroupConstructions();

            // Embedded covergroups (IEEE 1800-2023 19.4): coverpoints, iff expressions, and
            // crosses may reference members of the enclosing class. The covergroup is lowered
            // into a sibling class with no implicit handle to the enclosing instance. Install
            // an explicit back-pointer and route the references through it.
            if (AstVarRef* const invalidp = installEnclosingBackPointer(constructps)) {
                invalidp->v3error("Non-static member "
                                  << invalidp->varp()->prettyNameQ()
                                  << " of an outer class requires an explicit "
                                     "object handle (IEEE 1800-2023 8.23).");
                deleteCoverageItems();
                if (embeddedEventForkp) {
                    VL_DO_DANGLING(pushDeletep(embeddedEventForkp), embeddedEventForkp);
                }
                return;
            }
            installEmbeddedEventTriggers(embeddedEventTriggers, constructps);
            if (embeddedEventForkp) installEmbeddedEventFork(embeddedEventForkp, constructps);
            processCovergroup();
            // Remove lowered coverpoints/crosses from the class - they have been
            // fully translated into C++ code and must not reach downstream passes
            deleteCoverageItems();
        } else {
            // Track the lexically enclosing class so a nested covergroup can resolve
            // references to the enclosing object's members (installEnclosingBackPointer).
            VL_RESTORER(m_enclosingClassp);
            m_enclosingClassp = nodep;
            iterateChildren(nodep);
        }
    }

    void visit(AstCoverpoint* nodep) override {
        UINFO(9, "Found coverpoint: " << nodep->name());
        m_coverpoints.push_back(nodep);
        m_coverpointMap.emplace(nodep->name(), nodep);
        iterateChildren(nodep);
    }

    void visit(AstCoverCross* nodep) override {
        UINFO(9, "Found cross: " << nodep->name());
        m_coverCrosses.push_back(nodep);
        iterateChildren(nodep);
    }

    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit FunctionalCoverageVisitor(AstNetlist* nodep) { iterate(nodep); }
    ~FunctionalCoverageVisitor() override = default;
};

//######################################################################
// Functional coverage class functions

void V3Covergroup::covergroup(AstNetlist* nodep) {
    UINFO(4, __FUNCTION__ << ": ");
    { FunctionalCoverageVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("coveragefunc", 0, dumpTreeEitherLevel() >= 3);
}
