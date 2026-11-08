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
//  Initial graph dependency builder for ordering
//
//*************************************************************************

#ifndef VERILATOR_V3SCHEDCLASSMEMBER_H_
#define VERILATOR_V3SCHEDCLASSMEMBER_H_

#include "V3Ast.h"

#include <unordered_map>
#include <vector>

namespace V3Sched {
namespace util {

// Object aliases and implicit-this references share a declaration's field domains.
// The index is lookup-only, so unordered iteration cannot reach generated output.
class ClassMemberScopes final {
    std::unordered_map<const AstVar*, std::vector<AstVarScope*>> m_scopes;

public:
    explicit ClassMemberScopes(AstNetlist* const netlistp) {
        netlistp->foreach([&](AstVarScope* const vscp) {
            if (vscp->varp()->isClassMember()) m_scopes[vscp->varp()].push_back(vscp);
        });
    }
    const std::vector<AstVarScope*>* find(const AstVar* const varp) const {
        const auto it = m_scopes.find(varp);
        return it == m_scopes.end() ? nullptr : &it->second;
    }
};

}  // namespace util
}  // namespace V3Sched

#endif  // VERILATOR_V3SCHEDCLASSMEMBER_H_
