// -*- mode: C++; c-file-style: "cc-mode" -*-
// DESCRIPTION: Scheduling dependencies of direct and dynamically dispatched calls.
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
#ifndef VERILATOR_V3SCHEDCALLTREE_H_
#define VERILATOR_V3SCHEDCALLTREE_H_
#include "V3Ast.h"
#include <unordered_map>
#include <unordered_set>
#include <vector>
namespace V3Sched {
namespace util {
// Build sparse nearest-override edges once per scheduling traversal. Walking a call visits
// each reachable function/dispatch edge once; unrelated same-name methods remain separate.
class LogicCallTree final {
    std::unordered_map<const AstCFunc*, std::vector<AstCFunc*>> m_overrides;
    std::unordered_set<const AstCFunc*> m_virtualMethods;
public:
    explicit LogicCallTree(AstNetlist* netlistp);
    bool isDynamicCall(const AstNodeCCall* const callp) const {
        return m_virtualMethods.count(callp->funcp()) && !callp->superReference();
    }
    template <typename T_Callback>
    void foreachOverride(const AstCFunc* const funcp, const T_Callback& callback) const {
        const auto it = m_overrides.find(funcp);
        if (it != m_overrides.end()) {
            for (AstCFunc* const overridep : it->second) callback(overridep);
        }
    }
    template <typename T_Callback>
    void visitCall(const AstNodeCCall* callp, std::unordered_set<const AstCFunc*>& visited,
                   std::unordered_set<const AstCFunc*>& expanded,
                   const T_Callback& callback) const {
        AstCFunc* const rootp = callp->funcp();
        if (!rootp) return;
        const bool dispatch = isDynamicCall(callp);
        std::vector<AstCFunc*> workps{rootp};
        while (!workps.empty()) {
            AstCFunc* const funcp = workps.back();
            workps.pop_back();
            if (dispatch && expanded.emplace(funcp).second) {
                const auto it = m_overrides.find(funcp);
                if (it != m_overrides.end())
                    for (AstCFunc* const overridep : it->second) workps.push_back(overridep);
            }
            if (visited.emplace(funcp).second) callback(funcp);
        }
    }
    template <typename T_Callback>
    void foreach(AstNode* nodep, const T_Callback& callback) const {
        std::vector<std::pair<AstNode*, bool>> workps{{nodep, false}};
        std::unordered_set<const AstCFunc*> visited;
        std::unordered_set<const AstCFunc*> expanded;
        while (!workps.empty()) {
            const auto item = workps.back();
            workps.pop_back();
            item.first->foreach([&](AstNode* const currentp) {
                callback(currentp, item.second);
                if (const AstNodeCCall* const callp = VN_CAST(currentp, NodeCCall))
                    visitCall(callp, visited, expanded, [&](AstCFunc* const funcp) {
                        workps.emplace_back(funcp, true);
                    });
            });
        }
    }
};
}  // namespace util
}  // namespace V3Sched
#endif
