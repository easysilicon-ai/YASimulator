// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: --build-model-cflags user C++ test
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#ifndef VM_USER_FLAG
# error "VM_USER_FLAG not passed to user C++"
#endif

#ifdef VM_MODEL_ONLY_FLAG
# error "VM_MODEL_ONLY_FLAG leaked into user C++"
#endif

int t_flag_build_model_cflags_user_value() { return VM_USER_FLAG; }
