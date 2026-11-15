// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Create triggers necessary for scheduling across
//                         virtual interfaces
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
// V3SchedVirtIface's Transformations:
//
// Identify interface members written through virtual interface variables (VIF writes).
// For each such member, collect all VarScopes across all instantiations of that
// interface type. Each VarScope gets its own value-change trigger in the scheduler.
//
// Also disables lifetime optimization for variables in AlwaysPost blocks that
// write through virtual interfaces.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3AstNodeExpr.h"
#include "V3Sched.h"
#include "V3Stats.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace V3Sched {

namespace {

class VirtIfaceVisitor final : public VNVisitor {
private:
    // STATE
    using IfaceMember = std::pair<const AstIface*, std::string>;
    using IfaceCallable = std::pair<AstIface*, AstCFunc*>;

    struct IfaceMemberLess final {
        bool operator()(const IfaceMember& lhs, const IfaceMember& rhs) const {
            if (lhs.first == rhs.first) return lhs.second < rhs.second;
            if (!lhs.first || !rhs.first) {
                return std::less<const AstIface*>{}(lhs.first, rhs.first);
            }
            if (lhs.first->name() != rhs.first->name()) {
                return lhs.first->name() < rhs.first->name();
            }
            return std::less<const AstIface*>{}(lhs.first, rhs.first);
        }
    };

    // Set of (iface, member) pairs written through VIF -- defines which members need triggers
    std::set<IfaceMember, IfaceMemberLess> m_vifWrittenMembers;
    std::set<IfaceMember, IfaceMemberLess> m_vifReadMembers;
    std::set<IfaceMember, IfaceMemberLess> m_concreteWrittenMembers;
    bool m_inStaticInit = false;
    // All candidate VarScopes of interface members (keyed by interface type + member name)
    std::map<IfaceMember, std::vector<AstVarScope*>, IfaceMemberLess> m_candidateVscps;
    std::set<std::pair<IfaceMember, AstVarScope*>> m_seenCandidateVscps;
    // VarScope index and callable worklist for VIF method-body writes.
    std::map<const AstVar*, std::vector<AstVarScope*>> m_vscpsByVar;
    std::vector<IfaceCallable> m_reachableIfaceCallables;
    std::set<IfaceCallable> m_seenReachableIfaceCallables;
    VirtIfaceTriggers m_triggers;

    // METHODS
    // Returns true if statement writes across a virtual interface boundary
    static bool writesToVirtIface(const AstNode* const nodep) {
        return nodep->exists([](const AstMemberSel* const memberSelp) {
            if (!memberSelp->access().isWriteOrRW()) return false;
            AstIfaceRefDType* const dtypep
                = VN_CAST(memberSelp->fromp()->dtypep()->skipRefp(), IfaceRefDType);
            return dtypep && dtypep->isVirtual();
        });
    }

    // VISITORS
    void visit(AstMemberSel* nodep) override {
        if (const AstIfaceRefDType* const dtypep
            = VN_CAST(nodep->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
            if (dtypep->isVirtual()) {
                const IfaceMember member{dtypep->ifacep(), nodep->varp()->name()};
                if (nodep->access().isWriteOrRW()) m_vifWrittenMembers.insert(member);
                if (nodep->access().isReadOrRW()) m_vifReadMembers.insert(member);
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstInitialStatic* nodep) override {
        VL_RESTORER(m_inStaticInit);
        m_inStaticInit = true;
        iterateChildren(nodep);
    }
    void visit(AstNodeVarRef* nodep) override {
        // A DUT/concrete interface writer can also change a virtual reader's payload.
        if (!m_inStaticInit && nodep->access().isWriteOrRW()) {
            if (const AstIface* const ifacep = nodep->varp()->sensIfacep())
                m_concreteWrittenMembers.emplace(ifacep, nodep->varp()->name());
        }
        iterateChildren(nodep);
    }
    void visit(AstCMethodCall* nodep) override {
        if (const AstIfaceRefDType* const dtypep
            = VN_CAST(nodep->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
            if (VL_UNCOVERABLE(!dtypep->isVirtual())) {
                // Concrete interface method calls are lowered before this pass.
            } else {
                addReachableIfaceCallable(dtypep->ifaceViaCellp(), nodep->funcp());
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstVarScope* nodep) override {
        // Collect candidate VarScopes. sensIfacep() is set on interface members
        // accessed via any MemberSel (virtual or non-virtual).
        AstVar* const varp = nodep->varp();
        if (varp->isTemp()) return;
        m_vscpsByVar[varp].push_back(nodep);
        if (const AstIface* const ifacep = varp->sensIfacep()) {
            addCandidateVscp(ifacep, nodep);
            if (varp->isPrimaryInish() || varp->isSigUserRWPublic() || varp->isWrittenByDpi())
                m_concreteWrittenMembers.emplace(ifacep, varp->name());
        }
    }
    void visit(AstNodeProcedure* nodep) override {
        // Disable lifetime optimization for variables in AlwaysPost blocks
        // that write to virtual interface members, as VIF reads may observe them
        if (VN_IS(nodep, AlwaysPost) && writesToVirtIface(nodep)) {
            nodep->foreach([](AstVarRef* refp) { refp->varScopep()->optimizeLifePost(false); });
        }
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

    void addCandidateVscp(const AstIface* const ifacep, AstVarScope* const vscp) {
        const IfaceMember member{ifacep, vscp->varp()->name()};
        if (m_seenCandidateVscps.emplace(member, vscp).second)
            m_candidateVscps[member].push_back(vscp);
    }

    void addReachableIfaceCallable(AstIface* const ifacep, AstCFunc* const funcp) {
        const IfaceCallable callable{ifacep, funcp};
        if (m_seenReachableIfaceCallables.emplace(callable).second) {
            m_reachableIfaceCallables.push_back(callable);
        }
    }

    // Build final trigger list by intersecting VIF writes with candidate VarScopes
    void buildTriggers() {
        std::set<IfaceMember, IfaceMemberLess> observedMembers = m_vifWrittenMembers;
        size_t concreteReadMembers = 0;
        for (const auto& read : m_vifReadMembers) {
            if (m_concreteWrittenMembers.count(read) && observedMembers.insert(read).second)
                ++concreteReadMembers;
        }
        V3Stats::addStat("Scheduling, virtual interface read members with concrete writers",
                         concreteReadMembers);
        for (const auto& written : observedMembers) {
            const auto it = m_candidateVscps.find(written);
            if (it == m_candidateVscps.end()) continue;
            for (AstVarScope* const vscp : it->second) {
                const AstIface* const ifacep = written.first;
                m_triggers.addTrigger(ifacep, vscp->varp(), vscp);
            }
        }
    }

public:
    // CONSTRUCTORS
    explicit VirtIfaceVisitor(AstNetlist* nodep) {
        iterate(nodep);
        for (size_t i = 0; i < m_reachableIfaceCallables.size(); ++i) {
            const IfaceCallable callable = m_reachableIfaceCallables[i];
            callable.second->foreach([this, callable](AstNodeExpr* const nodep) {
                if (AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
                    // Only persistent interface storage is observable through a VIF read.
                    UASSERT_OBJ(refp->varScopep(), refp, "No var scope");
                    AstVar* const varp = refp->varp();
                    if (!refp->access().isWriteOrRW() || varp->isFuncLocal() || varp->isTemp()
                        || varp->isEvent() || !VN_IS(refp->varScopep()->scopep()->modp(), Iface)) {
                        return;
                    }
                    varp->sensIfacep(callable.first);
                    m_vifWrittenMembers.emplace(callable.first, varp->name());
                    const auto it = m_vscpsByVar.find(varp);
                    UASSERT_OBJ(it != m_vscpsByVar.end(), varp,
                                "No VarScope for interface member");
                    for (AstVarScope* const vscp : it->second)
                        addCandidateVscp(callable.first, vscp);
                } else if (AstNodeCCall* const callp = VN_CAST(nodep, NodeCCall)) {
                    addReachableIfaceCallable(callable.first, callp->funcp());
                }
            });
        }
        buildTriggers();
    }
    ~VirtIfaceVisitor() override = default;

    // METHODS
    VirtIfaceTriggers take_triggers() { return std::move(m_triggers); }
};

}  //namespace

VirtIfaceTriggers VirtIfaceTriggers::referencedBy(const std::vector<const LogicByScope*>& lbsps,
                                                  const std::string& tag) const {
    std::set<const AstIface*> referencedIfaces;
    std::set<const AstVarScope*> referencedVscps;
    const util::LogicCallTree callTree{v3Global.rootp()};
    for (const LogicByScope* const lbsp : lbsps) {
        for (const auto& pair : *lbsp) {
            callTree.foreach(pair.second, [&](AstNode* const nodep, bool) {
                if (const AstMemberSel* const memberp = VN_CAST(nodep, MemberSel)) {
                    if (!memberp->access().isReadOrRW()) return;
                    if (const AstIfaceRefDType* const dtypep
                        = VN_CAST(memberp->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
                        if (dtypep->isVirtual()) referencedIfaces.emplace(dtypep->ifacep());
                    }
                } else if (const AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef)) {
                    if (!refp->access().isReadOrRW()) return;
                    AstVarScope* const vscp = refp->varScopep();
                    AstVar* const varp = vscp->varp();
                    if (varp->isVirtIface()) {
                        const AstIfaceRefDType* const dtypep
                            = VN_AS(varp->dtypep()->skipRefp(), IfaceRefDType);
                        referencedIfaces.emplace(dtypep->ifacep());
                    } else if (varp->sensIfacep()) {
                        referencedVscps.emplace(vscp);
                    }
                }
            });
        }
    }

    VirtIfaceTriggers result;
    for (const TriggerEntry& entry : m_triggers) {
        if (referencedIfaces.count(entry.m_ifacep) || referencedVscps.count(entry.m_vscp)) {
            result.addTrigger(entry.m_ifacep, entry.m_memberp, entry.m_vscp);
        }
    }
    V3Stats::addStat("Scheduling, '" + tag + "' virtual interface triggers",
                     result.m_triggers.size());
    V3Stats::addStat("Scheduling, '" + tag + "' virtual interface triggers pruned",
                     m_triggers.size() - result.m_triggers.size());
    return result;
}

VirtIfaceTriggers makeVirtIfaceTriggers(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    VirtIfaceTriggers triggers{};
    if (v3Global.hasVirtIfaces()) {
        triggers = VirtIfaceVisitor{nodep}.take_triggers();
        // Dump after destructor so VNDeleter runs
        V3Global::dumpCheckGlobalTree("sched_vif", 0, dumpTreeEitherLevel() >= 6);
    }
    return triggers;
}

}  //namespace V3Sched
