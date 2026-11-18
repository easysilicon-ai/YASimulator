// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
//
// Code available from: https://verilator.org
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2001-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//=========================================================================
///
/// \file
/// \brief Verilated randomization implementation code
///
/// This file must be compiled and linked against all Verilated objects
/// that use randomization features.
///
/// See the internals documentation docs/internals.rst for details.
///
//=========================================================================

#include "verilated_random.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <streambuf>

// Diversity: scalar rand vars use a random XOR coordinate transform in the
// primary solve, followed by at most two focused hash attempts. This avoids a
// solver call per conflicting bit while still changing correlated variables.
// Array and queue variables use a small, bounded set of focused XOR rounds.
#define _VL_SOLVER_HASH_LEN 1
static constexpr int VL_SOLVER_ARRAY_DIVERSITY_ROUNDS = 4;
static constexpr int VL_SOLVER_MAX_HASH_TERMS = 8;
static constexpr int VL_SOLVER_SCALAR_HASH_BITS = 8;

// clang-format off
#if defined(__unix__) || defined(__unix) || (defined(__APPLE__) && defined(__MACH__))
# define _VL_SOLVER_PIPE  // Allow pipe SMT solving.  Needs fork()
#endif

#ifdef _VL_SOLVER_PIPE
# include <sys/wait.h>
# include <fcntl.h>
#endif

#if defined(_WIN32) || defined(__MINGW32__)
# include <io.h>  // open, read, write, close
#endif
// clang-format on

class VlRProcess final : private std::streambuf, public std::iostream {
    static constexpr int BUFFER_SIZE = 4096;
    const char* const* m_cmd = nullptr;  // fork() process argv
#ifdef _VL_SOLVER_PIPE
    pid_t m_pid = 0;  // fork() process id
#else
    int m_pid = 0;  // fork() process id - always zero as disabled
#endif
    bool m_pidExited = true;  // If subprocess has exited and can be opened
    int m_pidStatus = 0;  // fork() process exit status, valid if m_pidExited
    int m_writeFd = -1;  // File descriptor TO subprocess
    int m_readFd = -1;  // File descriptor FROM subprocess
    char m_readBuf[BUFFER_SIZE];
    char m_writeBuf[BUFFER_SIZE];

    std::unique_ptr<std::ofstream> m_logfp;  // Log file stream
    uint64_t m_logLastTime = ~0ULL;  // Last timestamp for logfile

public:
    typedef std::streambuf::traits_type traits_type;

protected:
    int overflow(int c = traits_type::eof()) override {
        const char c2 = static_cast<char>(c);
        if (pbase() == pptr()) return 0;
        const size_t size = pptr() - pbase();
        log("  ", std::string(pbase(), size));
        const ssize_t n = ::write(m_writeFd, pbase(), size);
        if (VL_UNLIKELY(n == -1)) perror("write");
        if (n <= 0) {
            wait_report();
            return traits_type::eof();
        }
        if (n == size)
            setp(m_writeBuf, m_writeBuf + sizeof(m_writeBuf));
        else
            setp(m_writeBuf + n, m_writeBuf + sizeof(m_writeBuf));
        if (c != traits_type::eof()) sputc(c2);
        return 0;
    }
    int underflow() override {
        sync();
        const ssize_t n = ::read(m_readFd, m_readBuf, sizeof(m_readBuf));
        if (VL_UNLIKELY(n == -1)) perror("read");
        if (n <= 0) {
            wait_report();
            return traits_type::eof();
        }
        log("< ", std::string(m_readBuf, n));
        setg(m_readBuf, m_readBuf, m_readBuf + n);
        return traits_type::to_int_type(m_readBuf[0]);
    }
    int sync() override {
        overflow();
        return 0;
    }

public:
    explicit VlRProcess(const char* const* const cmd = nullptr)
        : std::streambuf{}
        , std::iostream{this}
        , m_cmd{cmd} {
        logOpen();
        open(cmd);
    }

    void wait_report() {
        if (m_pidExited) return;
#ifdef _VL_SOLVER_PIPE
        if (waitpid(m_pid, &m_pidStatus, WNOHANG) != m_pid) m_pidStatus = 0;
        if (m_pidStatus) {
            std::stringstream msg;
            msg << "Subprocess command `" << m_cmd[0];
            for (const char* const* arg = m_cmd + 1; *arg; ++arg) msg << ' ' << *arg;
            msg << "' failed: ";
            if (WIFSIGNALED(m_pidStatus))
                msg << strsignal(WTERMSIG(m_pidStatus))
                    << (WCOREDUMP(m_pidStatus) ? " (core dumped)" : "");
            else if (WIFEXITED(m_pidStatus))
                msg << "exit status " << WEXITSTATUS(m_pidStatus);
            const std::string str = msg.str();
            VL_WARN_MT("", 0, "VlRProcess", str.c_str());
        }
#endif
        m_pidExited = true;
        m_pid = 0;
        closeFds();
    }

    void closeFds() {
        if (m_writeFd != -1) {
            close(m_writeFd);
            m_writeFd = -1;
        }
        if (m_readFd != -1) {
            close(m_readFd);
            m_readFd = -1;
        }
    }

    bool open(const char* const* const cmd) {
        setp(std::begin(m_writeBuf), std::end(m_writeBuf));
        setg(m_readBuf, m_readBuf, m_readBuf);
#ifdef _VL_SOLVER_PIPE
        if (!cmd || !cmd[0]) return false;
        m_cmd = cmd;
        int fd_stdin[2];  // Can't use std::array
        int fd_stdout[2];  // Can't use std::array
        constexpr int P_RD = 0;
        constexpr int P_WR = 1;

        if (VL_UNLIKELY(pipe(fd_stdin) != 0)) {
            perror("VlRProcess::open: pipe");
            return false;
        }
        if (VL_UNLIKELY(pipe(fd_stdout) != 0)) {
            perror("VlRProcess::open: pipe");
            close(fd_stdin[P_RD]);
            close(fd_stdin[P_WR]);
            return false;
        }

        if (fd_stdin[P_RD] <= 2 || fd_stdin[P_WR] <= 2 || fd_stdout[P_RD] <= 2
            || fd_stdout[P_WR] <= 2) {
            // We'd have to rearrange all of the FD usages in this case.
            // Too unlikely; verilator isn't a daemon.
            fprintf(stderr, "stdin/stdout closed before pipe opened\n");
            close(fd_stdin[P_RD]);
            close(fd_stdin[P_WR]);
            close(fd_stdout[P_RD]);
            close(fd_stdout[P_WR]);
            return false;
        }

        log("", "# Open: "s + cmd[0]);
        const pid_t pid = fork();
        if (VL_UNLIKELY(pid < 0)) {
            perror("VlRProcess::open: fork");
            close(fd_stdin[P_RD]);
            close(fd_stdin[P_WR]);
            close(fd_stdout[P_RD]);
            close(fd_stdout[P_WR]);
            return false;
        }
        if (pid == 0) {
            // Child
            close(fd_stdin[P_WR]);
            dup2(fd_stdin[P_RD], STDIN_FILENO);
            close(fd_stdin[P_RD]);
            close(fd_stdout[P_RD]);
            dup2(fd_stdout[P_WR], STDOUT_FILENO);
            close(fd_stdout[P_WR]);
            execvp(cmd[0], const_cast<char* const*>(cmd));
            std::stringstream msg;
            msg << "VlRProcess::open: execvp(" << cmd[0] << ")";
            const std::string str = msg.str();
            perror(str.c_str());
            _exit(127);
        }
        // Parent
        m_pid = pid;
        m_pidExited = false;
        m_pidStatus = 0;
        m_readFd = fd_stdout[P_RD];
        m_writeFd = fd_stdin[P_WR];

        close(fd_stdin[P_RD]);
        close(fd_stdout[P_WR]);

        return true;
#else
        return false;
#endif
    }

private:
    void logOpen() {
        const std::string filename = Verilated::threadContextp()->solverLogFilename();
        if (filename.empty()) return;
        m_logfp = std::make_unique<std::ofstream>(filename);
        if (m_logfp.get() && m_logfp.get()->fail()) m_logfp = nullptr;
        if (!m_logfp) {
            const std::string msg = "%Error: Can't write '"s + filename + "'";
            VL_FATAL_MT("", 0, "", msg.c_str());
            return;
        }
        *m_logfp << "# Verilator solver log\n";
    }
    void log(const std::string& prefix, const std::string& text) {
        if (VL_LIKELY(!m_logfp.get()) || text.empty()) return;
        if (m_logLastTime != Verilated::threadContextp()->time()) {
            m_logLastTime = Verilated::threadContextp()->time();
            *m_logfp << "# [" << Verilated::threadContextp()->timeWithUnitString() << "]\n";
        }
        std::size_t startPos = 0;
        while (1) {
            const std::size_t endPos = text.find('\n', startPos);
            if (endPos == std::string::npos) break;
            *m_logfp << prefix << text.substr(startPos, endPos - startPos) << '\n';
            startPos = endPos + 1;
        }
        if (startPos < text.length()) *m_logfp << prefix << text.substr(startPos) << '\n';
    }
};

static VlRProcess& getSolver() {
    static VlRProcess s_solver;
    static bool s_done = false;
    if (s_done) return s_solver;
    s_done = true;

    static std::vector<const char*> s_argv;
    static std::string s_program = Verilated::threadContextp()->solverProgram();
    s_argv.emplace_back(&s_program[0]);
    for (char* arg = &s_program[0]; *arg; ++arg) {
        if (*arg == ' ') {
            *arg = '\0';
            s_argv.emplace_back(arg + 1);
        }
    }
    s_argv.emplace_back(nullptr);

    const char* const* const cmd = &s_argv[0];
    s_solver.open(cmd);
    s_solver << "(set-logic QF_ABV)\n";
    s_solver << "(check-sat)\n";
    s_solver << "(reset)\n";
    std::string s;
    getline(s_solver, s);
    if (s == "sat") return s_solver;

    std::stringstream msg;
    msg << "Unable to communicate with SAT solver, please check its installation or specify a "
           "different one in VERILATOR_SOLVER environment variable.\n";
    msg << " ... Tried: $";
    for (const char* const* arg = cmd; *arg; ++arg) msg << ' ' << *arg;
    msg << '\n';
    const std::string str = msg.str();
    VL_WARN_MT("", 0, "randomize", str.c_str());

    while (getline(s_solver, s)) {}
    return s_solver;
}

static std::string readUntilBalanced(std::istream& stream) {
    std::string result;
    std::string token;
    int parenCount = 1;
    while (stream >> token) {
        for (const char c : token) {
            if (c == '(') {
                ++parenCount;
            } else if (c == ')') {
                --parenCount;
            }
        }
        result += token + " ";
        if (parenCount == 0) break;
    }
    return result;
}

static std::string parseNestedSelect(const std::string& nested_select_expr,
                                     std::vector<std::string>& indices) {
    std::istringstream nestedStream(nested_select_expr);
    std::string name;
    std::string idx;
    nestedStream >> name;
    if (name == "(select") {
        const std::string further_nested_expr = readUntilBalanced(nestedStream);
        name = parseNestedSelect(further_nested_expr, indices);
    }
    std::getline(nestedStream, idx, ')');
    indices.push_back(idx);
    return name;
}

//======================================================================
// VlRandomizer:: Methods

void VlRandomVar::emitGetValue(std::ostream& s) const { s << ' ' << m_name; }
void VlRandomVar::emitExtract(std::ostream& s, int i) const {
    s << " ((_ extract " << i << ' ' << i << ") " << m_name << ')';
}
void VlRandomVar::emitElementSelect(std::ostream&, int) const {
    VL_FATAL_MT(__FILE__, __LINE__, "randomize", "emitElementSelect called on scalar variable");
}
void VlRandomVar::emitType(std::ostream& s) const { s << "(_ BitVec " << width() << ')'; }
// Serialize the current runtime value as an SMT-LIB binary literal. Binary
// (#b) rather than hex (#x) sidesteps SMT-LIB's hex-width-multiple-of-4 rule.
void VlRandomVar::emitConcreteValue(std::ostream& s, int index) const {
    const int w = width();
    const void* const dp = datap(index);
    s << "#b";
    for (int i = w - 1; i >= 0; --i) {
        int bit = 0;
        if (w <= VL_BYTESIZE) {
            bit = (*static_cast<const CData*>(dp) >> i) & 1;
        } else if (w <= VL_SHORTSIZE) {
            bit = (*static_cast<const SData*>(dp) >> i) & 1;
        } else if (w <= VL_IDATASIZE) {
            bit = (*static_cast<const IData*>(dp) >> i) & 1;
        } else if (w <= VL_QUADSIZE) {
            bit = (*static_cast<const QData*>(dp) >> i) & 1;
        } else {
            const WDataInP wp = WDataInP::external(static_cast<const EData*>(dp));
            bit = (wp[VL_BITWORD_E(i)] >> VL_BITBIT_E(i)) & 1;
        }
        s << (bit ? '1' : '0');
    }
}
int VlRandomVar::totalWidth() const { return m_width; }
static bool parseSMTNum(int obits, WDataOutP owp, const std::string& val) {
    int i;
    for (i = 0; val[i] && val[i] != '#'; ++i) {}
    if (val[i++] != '#') return false;
    switch (val[i++]) {
    case 'b': _vl_vsss_based(owp, obits, 1, &val[i], 0, val.size() - i); break;
    case 'o': _vl_vsss_based(owp, obits, 3, &val[i], 0, val.size() - i); break;
    case 'h':  // FALLTHRU
    case 'x': _vl_vsss_based(owp, obits, 4, &val[i], 0, val.size() - i); break;
    default:
        VL_WARN_MT(__FILE__, __LINE__, "randomize",
                   "Internal: Unable to parse solver's randomized number");
        return false;
    }
    return true;
}
bool VlRandomVar::set(const std::string& idx, const std::string& val) const {
    VlWide<VL_WQ_WORDS_E> qowp;
    VL_SET_WQ(qowp, 0ULL);
    WDataOutP owp = qowp;
    const int obits = width();
    VlWide<VL_WQ_WORDS_E> qiwp;
    VL_SET_WQ(qiwp, 0ULL);
    if (!idx.empty() && !parseSMTNum(64, qiwp, idx)) return false;
    const int nidx = qiwp[0];
    if (obits > VL_QUADSIZE) owp = WDataOutP::external(reinterpret_cast<EData*>(datap(nidx)));
    if (!parseSMTNum(obits, owp, val)) return false;

    if (obits <= VL_BYTESIZE) {
        CData* const p = static_cast<CData*>(datap(nidx));
        *p = VL_CLEAN_II(obits, obits, owp[0]);
    } else if (obits <= VL_SHORTSIZE) {
        SData* const p = static_cast<SData*>(datap(nidx));
        *p = VL_CLEAN_II(obits, obits, owp[0]);
    } else if (obits <= VL_IDATASIZE) {
        IData* const p = static_cast<IData*>(datap(nidx));
        *p = VL_CLEAN_II(obits, obits, owp[0]);
    } else if (obits <= VL_QUADSIZE) {
        QData* const p = static_cast<QData*>(datap(nidx));
        *p = VL_CLEAN_QQ(obits, obits, VL_SET_QW(owp));
    } else {
        _vl_clean_inplace_w(obits, owp);
    }
    return true;
}

void VlRandomizer::randomConstraint(std::ostream& os, VlRNG& rngr, int bits) {
    std::vector<const VlRandomVar*> vars;
    vars.reserve(m_vars.size());
    for (const auto& var : m_vars) vars.push_back(var.second.get());
    randomConstraint(os, rngr, bits, vars);
}

void VlRandomizer::randomConstraint(std::ostream& os, VlRNG& rngr, int bits,
                                    const std::vector<std::string>& varNames) {
    std::vector<const VlRandomVar*> vars;
    vars.reserve(varNames.size());
    for (const std::string& name : varNames) {
        const auto it = m_vars.find(name);
        if (it != m_vars.end()) vars.push_back(it->second.get());
    }
    randomConstraint(os, rngr, bits, vars);
}

void VlRandomizer::randomConstraint(std::ostream& os, VlRNG& rngr, int bits,
                                    const std::vector<const VlRandomVar*>& vars) {
    // A parity hash only contributes 'bits' bits of diversity regardless of
    // its fan-in.  Bounding that fan-in prevents wide constrained arrays from
    // turning a diversity-only hash into the dominant SAT problem (notably
    // when every array element also has a population-count constraint).
    const IData hash = VL_RANDOM_RNG_I(rngr) & ((1 << bits) - 1);
    int varBits = 0;
    for (const VlRandomVar* const varp : vars) varBits += varp->totalWidth();
    if (varBits == 0) {
        os << "true";
        return;
    }
    os << "(= #b";
    for (int i = bits - 1; i >= 0; i--) os << (VL_BITISSET_I(hash, i) ? '1' : '0');
    if (bits > 1) os << " (concat";
    for (int i = 0; i < bits; ++i) {
        IData varBitsLeft = varBits;
        IData varBitsWant = std::min<IData>((varBits + 1) / 2, VL_SOLVER_MAX_HASH_TERMS);
        if (varBits > 2) os << " (bvxor";
        for (const VlRandomVar* const varp : vars) {
            for (int j = 0; j < varp->totalWidth(); j++, varBitsLeft--) {
                const bool doEmit = (VL_RANDOM_RNG_I(rngr) % varBitsLeft) < varBitsWant;
                if (doEmit) {
                    emitRandomExtract(os, *varp, j);
                    if (--varBitsWant == 0) break;
                }
            }
            if (varBitsWant == 0) break;
        }
        if (varBits > 2) os << ')';
    }
    if (bits > 1) os << ')';
    os << ')';
}

void VlRandomizer::emitDifferentConstraint(std::ostream& os, const VlRandomVar& var,
                                           int element) const {
    os << "(not (= ";
    const auto flatIt = m_flatArrayElements.find(var.name());
    if (var.dimension() == 0) {
        os << var.name();
    } else if (flatIt != m_flatArrayElements.end()) {
        assert(element >= 0 && static_cast<size_t>(element) < flatIt->second.size());
        os << flatIt->second[static_cast<size_t>(element)];
    } else {
        var.emitElementSelect(os, element);
    }
    const auto diversityIt = m_diversityValues.find(var.name());
    assert(diversityIt != m_diversityValues.end());
    assert(element >= 0 && static_cast<size_t>(element) < diversityIt->second.size());
    os << ' ' << diversityIt->second[static_cast<size_t>(element)] << "))";
}

size_t VlRandomizer::hashConstraints(const std::vector<std::string>& extras) const {
    size_t h = 0;
    for (const auto& c : m_constraints) {
        h ^= std::hash<std::string>{}(c) + 0x9e3779b9 + (h << 6) + (h >> 2);
    }
    for (const auto& c : extras) {
        h ^= std::hash<std::string>{}(c) + 0x9e3779b9 + (h << 6) + (h >> 2);
    }
    return h;
}

void VlRandomizer::emitRandcExclusions(std::ostream& os) const {
    for (const auto& name : m_randcVarNames) {
        const auto usedIt = m_randcUsedValues.find(name);
        if (usedIt != m_randcUsedValues.end()) {
            const int w = m_vars.at(name)->width();
            for (const uint64_t val : usedIt->second) {
                os << "(assert (not (= " << name << " (_ bv" << val << " " << w << "))))\n";
            }
        }
    }
}

static uint64_t readVarValueU64(const void* datap, int width) {
    if (width <= VL_BYTESIZE) return *static_cast<const CData*>(datap);
    if (width <= VL_SHORTSIZE) return *static_cast<const SData*>(datap);
    if (width <= VL_IDATASIZE) return *static_cast<const IData*>(datap);
    if (width <= VL_QUADSIZE) return *static_cast<const QData*>(datap);
    return 0;
}

void VlRandomizer::recordRandcValues() {
    for (const auto& name : m_randcVarNames) {
        const auto varIt = m_vars.find(name);
        if (varIt == m_vars.end()) continue;
        const VlRandomVar& var = *varIt->second;
        m_randcUsedValues[name].insert(readVarValueU64(var.datap(0), var.width()));
    }
}

bool VlRandomizer::next_check_only(VlRNG& rngr) { return nextRandomize(rngr, true); }

bool VlRandomizer::next(VlRNG& rngr) { return nextRandomize(rngr, false); }

bool VlRandomizer::nextRandomize(VlRNG& rngr, bool checkOnly) {
    if (!checkOnly && m_vars.empty() && m_unique_arrays.empty()) return true;
    if (checkOnly && m_vars.empty()) return true;  // No rand members: trivially SAT
    m_checkOnly = checkOnly;
    const std::vector<std::string> uniqueExprs = buildUniqueExprs();
    prepareFlatArrays(uniqueExprs);
    prepareScalarMasks(rngr);
    prepareUniformPins(rngr);
    captureDiversityValues();

    // Randc exclusion-based cycling: exclude previously used values per randc var.
    // When solver returns unsat (all values exhausted), clear history for new cycle.
    if (!m_randcVarNames.empty()) {
        const size_t currentHash = hashConstraints(uniqueExprs);
        // Invalidate history if constraints changed (e.g., constraint_mode toggled)
        if (currentHash != m_randcConstraintHash) {
            m_randcUsedValues.clear();
            m_randcConstraintHash = currentHash;
        }
    }

    // Pinned vars make phase ordering moot; skip phased path in check-only.
    bool result;
    if (!m_checkOnly && !m_solveBefore.empty()) {
        result = nextPhased(rngr, uniqueExprs);
    } else {
        result = nextFlat(rngr, uniqueExprs);
    }
    // A candidate is only an optimization hint. If it conflicts with anything
    // the compiler conservatively missed, retry the original unpinned problem.
    if (!result && !m_uniformPins.empty()) {
        m_uniformPins.clear();
        if (!m_checkOnly && !m_solveBefore.empty()) {
            result = nextPhased(rngr, uniqueExprs);
        } else {
            result = nextFlat(rngr, uniqueExprs);
        }
    }
    m_uniformPins.clear();
    m_checkOnly = false;
    return result;
}

std::vector<std::string> VlRandomizer::buildUniqueExprs() const {
    std::vector<std::string> exprs;
    if (m_unique_arrays.empty()) return exprs;
    const auto arrVarsp = std::make_shared<const ArrayInfoMap>(m_arr_vars);
    for (const std::string& baseName : m_unique_arrays) {
        const auto it = m_vars.find(baseName);
        if (it == m_vars.end()) continue;
        const VlRandomVar& var = *it->second;
        // Select the elements the array actually holds now, by their own index
        // or key, rather than by ordinal position
        var.setArrayInfo(arrVarsp);
        // 'distinct' needs at least two operands; fewer elements are trivially unique
        if (var.countMatchingElements(*arrVarsp, baseName) < 2) continue;
        std::ostringstream os;
        os << "(__Vbv (distinct ";
        var.emitGetValue(os);
        os << "))";
        exprs.push_back(os.str());
    }
    return exprs;
}

static void replaceAll(std::string& text, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

static bool containsIdentifier(const std::string& text, const std::string& identifier) {
    const auto isIdentifierChar = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$';
    };
    size_t pos = 0;
    while ((pos = text.find(identifier, pos)) != std::string::npos) {
        const bool leftBoundary = pos == 0 || !isIdentifierChar(text[pos - 1]);
        const size_t end = pos + identifier.size();
        const bool rightBoundary = end == text.size() || !isIdentifierChar(text[end]);
        if (leftBoundary && rightBoundary) return true;
        pos = end;
    }
    return false;
}

void VlRandomizer::prepareFlatArrays(const std::vector<std::string>& extras) {
    m_flatArrayElements.clear();
    m_flatSelects.clear();
    m_flatVars.clear();

    // A finite array needs the SMT Array theory only if a constraint observes
    // it through something other than an enumerated constant-index select.
    // Replace every such select with an independent bit-vector variable when
    // all occurrences are covered.  A symbolic index or whole-array use leaves
    // the array unchanged and keeps the conservative QF_ABV encoding.
    const auto arrVarsp = std::make_shared<const ArrayInfoMap>(m_arr_vars);
    int nextFlatId = 0;
    for (const auto& varEntry : m_vars) {
        const VlRandomVar& var = *varEntry.second;
        if (var.dimension() == 0) continue;
        var.setArrayInfo(arrVarsp);
        const int count = var.countMatchingElements(m_arr_vars, var.name());
        if (count == 0) continue;

        std::map<std::string, std::string> candidates;
        std::vector<std::string> elementNames;
        for (int index = 0; index < count; ++index) {
            std::ostringstream select;
            var.emitElementSelect(select, index);
            std::string flatName;
            do {
                flatName = "__Vflat"s + std::to_string(nextFlatId++);
            } while (m_vars.count(flatName) || m_flatVars.count(flatName));
            candidates.emplace(select.str(), flatName);
            elementNames.push_back(flatName);
        }

        const auto canRewrite = [&](const std::string& original) {
            std::string rewritten = original;
            for (const auto& replacement : candidates) {
                replaceAll(rewritten, replacement.first, replacement.second);
            }
            return !containsIdentifier(rewritten, var.name());
        };
        bool flatten = true;
        for (const std::string& constraint : m_constraints) {
            if (!canRewrite(constraint)) {
                flatten = false;
                break;
            }
        }
        if (flatten) {
            for (const std::string& constraint : m_softConstraints) {
                if (!canRewrite(constraint)) {
                    flatten = false;
                    break;
                }
            }
        }
        if (flatten) {
            for (const std::string& constraint : extras) {
                if (!canRewrite(constraint)) {
                    flatten = false;
                    break;
                }
            }
        }
        if (!flatten) continue;

        m_flatArrayElements.emplace(var.name(), elementNames);
        m_flatSelects.insert(candidates.begin(), candidates.end());
        for (int index = 0; index < count; ++index) {
            m_flatVars.emplace(elementNames[index], std::make_pair(&var, index));
        }
    }
}

static bool isSyntheticSizeVar(const std::string& name) {
    static constexpr const char* const suffix = "_size";
    static constexpr size_t suffixLen = 5;
    if (name.size() < suffixLen || name.compare(name.size() - suffixLen, suffixLen, suffix)) {
        return false;
    }
    return name.compare(0, 3, "__V") == 0 || name.find(".__V") != std::string::npos;
}

void VlRandomizer::prepareScalarMasks(VlRNG& rngr) {
    m_scalarMasks.clear();
    if (m_checkOnly) return;

    // Rename each scalar and flattened array element through a random XOR bijection.
    // Solver-preferred raw
    // values such as zero and all-ones then map to well-distributed runtime
    // values without changing the solution set or adding solver queries.  For
    // scalar-only problems this also replaces the iterative assumption-pin
    // search, whose cost scales with the number of constrained bits that need
    // to be dropped before a legal value remains.
    int rawIndex = 0;
    const auto addMask = [&](const std::string& name, int width) {
        std::string rawName;
        do {
            rawName = "__Vraw"s + std::to_string(rawIndex++);
        } while (m_vars.count(rawName) || m_flatVars.count(rawName));

        std::string mask = "#b";
        mask.reserve(static_cast<size_t>(width) + 2);
        for (int bit = 0; bit < width; ++bit) { mask += (VL_RANDOM_RNG_I(rngr) & 1) ? '1' : '0'; }
        m_scalarMasks.emplace(name, std::make_pair(std::move(rawName), std::move(mask)));
    };
    for (const auto& var : m_vars) {
        if (var.second->dimension() > 0) {
            const auto flatIt = m_flatArrayElements.find(var.first);
            if (flatIt != m_flatArrayElements.end()) {
                for (const std::string& flatName : flatIt->second) {
                    addMask(flatName, var.second->width());
                }
            }
            continue;
        }
        // Synthetic dynamic-container sizes have allocation consequences and use the
        // bounded pin path below, which preserves its deliberate change-from-current bias.
        if (isSyntheticSizeVar(var.first)) continue;
        addMask(var.first, var.second->width());
    }
}

static uint64_t uniformBelow(VlRNG& rngr, uint64_t bound) {
    assert(bound > 0);
    const uint64_t threshold = -bound % bound;
    uint64_t value;
    do { value = VL_RANDOM_RNG_Q(rngr); } while (value < threshold);
    return value % bound;
}

void VlRandomizer::prepareUniformPins(VlRNG& rngr) {
    m_uniformPins.clear();
    if (m_checkOnly) return;

    for (const auto& entry : m_uniformDomains) {
        const std::string& name = entry.first;
        const UniformDomain& domain = entry.second;
        const auto varIt = m_vars.find(name);
        if (varIt == m_vars.end() || varIt->second->dimension() != 0
            || varIt->second->width() != domain.m_width || m_uniformBlocked.count(name)
            || m_randcVarNames.count(name) || m_disabledVars.count(name)) {
            continue;
        }
        bool ordered = false;
        for (const auto& relation : m_solveBefore) {
            if (relation.first == name || relation.second == name) {
                ordered = true;
                break;
            }
        }
        if (ordered) continue;

        const VlRandomVar& var = *varIt->second;
        if (!var.randModeIdxNone()) {
            const VlQueue<CData>* const modep
                = m_staticVars.count(name) ? m_static_randmodep : m_randmodep;
            if (modep && !modep->at(var.randModeIdx())) continue;
        }

        uint64_t candidate = 0;
        if (domain.m_kind == UniformDomain::Kind::ENUM_VALUES && !domain.m_ranges.empty()) {
            // Uniform over the union of the values and ranges: merge them into
            // disjoint intervals, then pick a position in their total size.
            std::vector<std::pair<uint64_t, uint64_t>> ranges = domain.m_ranges;
            for (const uint64_t value : domain.m_values) ranges.emplace_back(value, value);
            std::sort(ranges.begin(), ranges.end());
            std::vector<std::pair<uint64_t, uint64_t>> merged;
            for (const auto& range : ranges) {
                if (!merged.empty()
                    && (range.first <= merged.back().second
                        || range.first - 1 == merged.back().second)) {
                    merged.back().second = std::max(merged.back().second, range.second);
                } else {
                    merged.push_back(range);
                }
            }
            if (merged.size() == 1 && merged[0].first == 0 && merged[0].second == ~uint64_t{0}) {
                candidate = VL_RANDOM_RNG_Q(rngr);  // Every 64-bit value
            } else {
                uint64_t total = 0;  // Cannot overflow unless the domain is every 64-bit value
                for (const auto& range : merged) total += range.second - range.first + 1;
                uint64_t position = uniformBelow(rngr, total);
                for (const auto& range : merged) {
                    const uint64_t size = range.second - range.first + 1;
                    if (position < size) {
                        candidate = range.first + position;
                        break;
                    }
                    position -= size;
                }
            }
        } else if (domain.m_kind == UniformDomain::Kind::ENUM_VALUES) {
            if (domain.m_values.empty()) continue;
            candidate = domain.m_values[uniformBelow(rngr, domain.m_values.size())];
        } else {
            if (domain.m_count < 0 || domain.m_count > domain.m_width) continue;
            std::vector<int> positions;
            positions.reserve(domain.m_width);
            for (int bit = 0; bit < domain.m_width; ++bit) positions.push_back(bit);
            for (int selected = 0; selected < domain.m_count; ++selected) {
                const size_t pick
                    = static_cast<size_t>(selected)
                      + uniformBelow(rngr, static_cast<uint64_t>(domain.m_width - selected));
                std::swap(positions[static_cast<size_t>(selected)], positions[pick]);
                candidate |= uint64_t{1} << positions[static_cast<size_t>(selected)];
            }
        }
        if (domain.m_width < 64) candidate &= (uint64_t{1} << domain.m_width) - 1;
        m_uniformPins.emplace(name, candidate);
    }
}

void VlRandomizer::captureDiversityValues() {
    m_diversityValues.clear();
    for (const auto& varEntry : m_vars) {
        const VlRandomVar& var = *varEntry.second;
        const int elements = var.dimension() == 0 ? 1 : var.totalWidth() / var.width();
        std::vector<std::string>& values = m_diversityValues[var.name()];
        values.reserve(elements);
        for (int element = 0; element < elements; ++element) {
            std::ostringstream value;
            var.emitConcreteValue(value, element);
            values.push_back(value.str());
        }
    }
}

bool VlRandomizer::hasArrayVars() const {
    for (const auto& var : m_vars) {
        if (var.second->dimension() > 0) return true;
    }
    return false;
}

std::string VlRandomizer::rewriteConstraint(const std::string& constraint) const {
    std::string rewritten = constraint;
    for (const auto& replacement : m_flatSelects) {
        // Keep token boundaries when adjacent selects become scalar identifiers.
        replaceAll(rewritten, replacement.first, " "s + replacement.second + " ");
    }
    return rewritten;
}

const char* VlRandomizer::solverLogic() const {
    for (const auto& var : m_vars) {
        if (var.second->dimension() > 0 && !m_flatArrayElements.count(var.first)) return "QF_ABV";
    }
    return "QF_BV";
}

void VlRandomizer::emitDefines(std::ostream& os) const {
    os << "(define-fun __Vbv ((b Bool)) (_ BitVec 1) (ite b #b1 #b0))\n";
    os << "(define-fun __Vbool ((v (_ BitVec 1))) Bool (= #b1 v))\n";
}

void VlRandomizer::emitDeclares(std::ostream& os, bool pinCurrent) const {
    for (const auto& var : m_vars) {
        if (var.second->dimension() > 0) {
            auto arrVarsp = std::make_shared<const ArrayInfoMap>(m_arr_vars);
            var.second->setArrayInfo(arrVarsp);
        }
        const auto flatIt = m_flatArrayElements.find(var.first);
        if (flatIt != m_flatArrayElements.end()) {
            for (const std::string& flatName : flatIt->second) {
                const auto maskIt = m_scalarMasks.find(flatName);
                if (maskIt != m_scalarMasks.end()) {
                    os << "(declare-fun " << maskIt->second.first << " () (_ BitVec "
                       << var.second->width() << "))\n(define-fun " << flatName << " () (_ BitVec "
                       << var.second->width() << ") (bvxor " << maskIt->second.first << ' '
                       << maskIt->second.second << "))\n";
                    continue;
                }
                os << "(declare-fun " << flatName << " () (_ BitVec " << var.second->width()
                   << "))\n";
            }
            continue;
        }
        const auto maskIt = m_scalarMasks.find(var.first);
        if (maskIt != m_scalarMasks.end()) {
            os << "(declare-fun " << maskIt->second.first << " () ";
            var.second->emitType(os);
            os << ")\n(define-fun " << var.first << " () ";
            var.second->emitType(os);
            os << " (bvxor " << maskIt->second.first << ' ' << maskIt->second.second << "))\n";
            continue;
        }
        os << "(declare-fun " << var.first << " () ";
        var.second->emitType(os);
        os << ")\n";
        // Pin each var to its current value
        if (pinCurrent) {
            assert(var.second->dimension() == 0);
            os << "(assert (= " << var.first << ' ';
            var.second->emitConcreteValue(os);
            os << "))\n";
        }
    }
}

void VlRandomizer::emitUniformPins(std::ostream& os) const {
    for (const auto& pin : m_uniformPins) {
        os << "(assert (= " << pin.first << " (_ bv" << pin.second << ' '
           << m_vars.at(pin.first)->width() << ")))\n";
    }
}

void VlRandomizer::emitGetValues(std::ostream& os, const VlRandomVar& var) const {
    const auto flatIt = m_flatArrayElements.find(var.name());
    if (flatIt == m_flatArrayElements.end()) {
        var.emitGetValue(os);
        return;
    }
    for (const std::string& flatName : flatIt->second) os << ' ' << flatName;
}

void VlRandomizer::emitRandomExtract(std::ostream& os, const VlRandomVar& var, int bit) const {
    const auto maskIt = m_scalarMasks.find(var.name());
    if (var.dimension() == 0 && maskIt != m_scalarMasks.end()) {
        os << " ((_ extract " << bit << ' ' << bit << ") " << maskIt->second.first << ')';
        return;
    }
    const auto flatIt = m_flatArrayElements.find(var.name());
    if (flatIt == m_flatArrayElements.end()) {
        var.emitExtract(os, bit);
        return;
    }
    const int element = bit / var.width();
    const int elementBit = bit % var.width();
    assert(element >= 0 && static_cast<size_t>(element) < flatIt->second.size());
    const std::string& flatName = flatIt->second[static_cast<size_t>(element)];
    const auto flatMaskIt = m_scalarMasks.find(flatName);
    // Hash the same raw coordinates as for scalars, before the XOR is decoded.
    os << " ((_ extract " << elementBit << ' ' << elementBit << ") "
       << (flatMaskIt == m_scalarMasks.end() ? flatName : flatMaskIt->second.first) << ')';
}

void VlRandomizer::emitAsserts(std::ostream& os, const std::vector<std::string>& extras,
                               bool named) const {
    int j = 0;
    for (const std::string& constraint : m_constraints) {
        if (named) {
            os << "(assert (! (= #b1 " << rewriteConstraint(constraint) << ") :named cons" << j++
               << "))\n";
        } else {
            os << "(assert (= #b1 " << rewriteConstraint(constraint) << "))\n";
        }
    }
    for (const std::string& extra : extras) {
        if (named) {
            os << "(assert (! (= #b1 " << rewriteConstraint(extra) << ") :named cons" << j++
               << "))\n";
        } else {
            os << "(assert (= #b1 " << rewriteConstraint(extra) << "))\n";
        }
    }
}

bool VlRandomizer::nextFlat(VlRNG& rngr, const std::vector<std::string>& uniqueExprs) {
    // Randc retry: if unsat due to randc exhaustion, clear history and retry once
    const bool hasRandc = !m_randcVarNames.empty();
    for (int attempt = 0; attempt < (hasRandc ? 2 : 1); ++attempt) {
        std::iostream& os = getSolver();
        if (!os) return false;

        os << "(set-option :produce-models true)\n";
        os << "(set-logic " << solverLogic() << ")\n";
        emitDefines(os);
        emitDeclares(os, m_checkOnly);
        emitAsserts(os, uniqueExprs, false);
        emitUniformPins(os);

        // randc exclusions vs. a pinned current value would make every check
        // trivially UNSAT after the first cycle.
        if (!m_checkOnly) emitRandcExclusions(os);

        relaxSoftConstraints(os);
        os << "(check-sat)\n";
        const bool sat = parseSolution(os);

        if (!sat) {
            os << "(reset)\n";
            if (!m_uniformPins.empty()) return false;
            // If randc vars have used values, this may be cycle exhaustion - retry
            if (hasRandc && !m_randcUsedValues.empty() && attempt == 0) {
                m_randcUsedValues.clear();
                continue;  // Retry without exclusions
            }
            // Skip the unsat-core path in check-only: it re-declares vars
            // without pinning, so parseSolution would clobber user state with
            // the solver's free assignment.
            if (m_checkOnly) return false;
            // Genuine unsat: report via unsat-core
            reportUnsatSetup(os, uniqueExprs);
            os << "(reset)\n";
            return false;
        }

        if (!m_checkOnly) {
            // Compare diversity alternatives with the solver's primary model, not an object's
            // default value (which is often zero for every newly constructed transaction).
            if (!hasArrayVars()) captureDiversityValues();
            solveDiversity(rngr, os);
            // Check-only must not advance randc cycle state.
            recordRandcValues();
        }

        os << "(reset)\n";
        return true;
    }
    return false;  // Should not reach here
}

void VlRandomizer::solveDiversity(VlRNG& rngr, std::iostream& os) {
    if (hasArrayVars()) {
        solveDiversityXor(rngr, os);
    } else {
        solveDiversityScalar(rngr, os);
    }
}

void VlRandomizer::solveDiversityScalar(VlRNG& rngr, std::iostream& os) {
    std::vector<const VlRandomVar*> vars;
    for (const auto& var : m_vars) {
        if (var.second->dimension() == 0 && !m_uniformPins.count(var.first)) {
            vars.push_back(var.second.get());
        }
    }
    if (vars.empty()) return;

    // A random XOR alias influences many Z3 models, but it cannot guarantee a
    // semantic value change for correlated equations. Try at most two focused
    // alternatives with a small random hash instead of the old
    // one-query-per-conflicting-bit loop.
    static constexpr size_t attempts = 2;
    for (size_t attempt = 0; attempt < attempts; ++attempt) {
        const VlRandomVar& var = *vars[(m_diversityVarCursor + attempt) % vars.size()];
        const std::vector<const VlRandomVar*> focused{&var};
        const int hashBits = std::min(2, var.width());
        os << "(push 1)\n(assert (and ";
        emitDifferentConstraint(os, var, 0);
        os << ' ';
        randomConstraint(os, rngr, hashBits, focused);
        os << "))\n(check-sat)\n";
        if (parseSolution(os)) {
            ++m_diversityVarCursor;
            return;
        }
        os << "(pop 1)\n";
    }
    ++m_diversityVarCursor;
}

void VlRandomizer::solveDiversityXor(VlRNG& rngr, std::iostream& os) {
    std::vector<const VlRandomVar*> scalarVars;
    std::vector<const VlRandomVar*> arrayVars;
    for (const auto& var : m_vars) {
        if (var.second->dimension() == 0 && !m_uniformPins.count(var.first)) {
            scalarVars.push_back(var.second.get());
        } else if (var.second->totalWidth() > 0) {
            arrayVars.push_back(var.second.get());
        }
    }

    // Wide arrays otherwise swamp small scalars and individual elements in a
    // global hash. Rotate focused rounds across the arrays and their elements,
    // plus one scalar. Requiring the focused value to differ from its current
    // runtime value guarantees an observable change whenever another legal
    // value exists.
    int rounds = 0;
    const int scalarRounds
        = scalarVars.empty() ? 0 : std::min(2, VL_SOLVER_ARRAY_DIVERSITY_ROUNDS);
    const int arrayRounds = std::min<int>(static_cast<int>(arrayVars.size()),
                                          VL_SOLVER_ARRAY_DIVERSITY_ROUNDS - scalarRounds);
    for (int i = 0; i < arrayRounds; ++i) {
        const VlRandomVar& var = *arrayVars[(m_diversityVarCursor + i) % arrayVars.size()];
        const int elements = var.totalWidth() / var.width();
        size_t& nextElement = m_diversityElement[var.name()];
        const int element = static_cast<int>(nextElement++ % static_cast<size_t>(elements));
        os << "(push 1)\n(assert ";
        emitDifferentConstraint(os, var, element);
        os << ")\n\n(check-sat)\n";
        if (!parseSolution(os)) os << "(pop 1)\n";
        ++rounds;
    }
    for (int i = 0; i < scalarRounds; ++i) {
        os << "(push 1)\n(assert ";
        randomConstraint(os, rngr, VL_SOLVER_SCALAR_HASH_BITS, scalarVars);
        os << ")\n\n(check-sat)\n";
        if (!parseSolution(os)) os << "(pop 1)\n";
        ++rounds;
    }
    for (; rounds < VL_SOLVER_ARRAY_DIVERSITY_ROUNDS; ++rounds) {
        os << "(push 1)\n(assert ";
        randomConstraint(os, rngr, _VL_SOLVER_HASH_LEN);
        os << ")\n\n(check-sat)\n";
        if (!parseSolution(os)) os << "(pop 1)\n";
    }
    ++m_diversityVarCursor;
}

// False once the solver is gone, so no reply loop can spin forever
static bool readNonBlankLine(std::istream& is, std::string& liner) {
    do {
        if (!std::getline(is, liner)) return false;
    } while (liner.empty());
    return true;
}

bool VlRandomizer::checkSat(std::iostream& os) {
    std::string result;
    if (!readNonBlankLine(os, result)) return false;
    return result == "sat";
}

void VlRandomizer::selectSoftRange(std::iostream& os, std::vector<bool>& selected, size_t begin,
                                   size_t end) {
    os << "(check-sat-assuming (";
    for (size_t i = 0; i < selected.size(); ++i) {
        if (selected[i] || (i >= begin && i < end)) os << " __VsoftAssume" << i;
    }
    os << "))\n";
    if (checkSat(os)) {
        for (size_t i = begin; i < end; ++i) selected[i] = true;
        return;
    }
    if (end - begin <= 1) return;
    const size_t middle = begin + (end - begin) / 2;
    selectSoftRange(os, selected, middle, end);  // Later declarations have higher priority.
    selectSoftRange(os, selected, begin, middle);
}

void VlRandomizer::relaxSoftConstraints(std::iostream& os) {
    const size_t nSoft = m_softConstraints.size();
    if (nSoft == 0) return;

    // Add soft constraints in priority order, but try compatible ranges as a
    // batch.  If a range conflicts, split it and process the higher-priority
    // half first.  This is exactly the reverse greedy result, while a large
    // compatible range needs only one solver query instead of one per soft.
    std::vector<bool> selected(nSoft, false);
    for (size_t i = 0; i < nSoft; ++i) {
        os << "(declare-fun __VsoftAssume" << i << " () Bool)\n"
           << "(assert (=> __VsoftAssume" << i << " (= #b1 "
           << rewriteConstraint(m_softConstraints[i]) << ")))\n";
    }

    selectSoftRange(os, selected, 0, nSoft);

    for (size_t i = 0; i < nSoft; ++i) {
        if (selected[i]) {
            os << "(assert (= #b1 " << rewriteConstraint(m_softConstraints[i]) << "))\n";
        }
    }
}

// Every complete run of digits in the reply, in order
static std::vector<int> scanIntRuns(const std::string& reply) {
    std::vector<int> idxs;
    std::string num;
    for (const char c : reply) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            num += c;
        } else if (!num.empty()) {
            idxs.push_back(std::stoi(num));
            num.clear();
        }
    }
    if (!num.empty()) idxs.push_back(std::stoi(num));
    return idxs;
}

// Re-solve with named asserts so an unsat core can name the failing constraints
void VlRandomizer::reportUnsatSetup(std::iostream& os,
                                    const std::vector<std::string>& uniqueExprs) {
    os << "(set-option :produce-unsat-cores true)\n";
    os << "(set-logic " << solverLogic() << ")\n";
    emitDefines(os);
    emitDeclares(os, false);
    emitAsserts(os, uniqueExprs, true);
    os << "(check-sat)\n";
    std::string status;
    if (!readNonBlankLine(os, status)) return;
    if (status == "unsat") reportUnsatCore(os);
}

void VlRandomizer::reportUnsatCore(std::iostream& os) {
    os << "(get-unsat-core)\n";
    std::string reply;
    std::getline(os, reply);
    std::vector<int> numbers = scanIntRuns(reply);
    std::sort(numbers.begin(), numbers.end());
    if (Verilated::threadContextp()->warnUnsatConstr()) {
        for (const int n : numbers) {
            if (static_cast<size_t>(n) < m_constraints_line.size()) {
                const std::string& constraint_info = m_constraints_line[n];
                // Parse "filename:linenum   source" format, parts optional
                std::string filename;
                int linenum = 0;
                std::string source = constraint_info;
                const size_t colon_pos = constraint_info.find(':');
                if (colon_pos != std::string::npos) {
                    filename = constraint_info.substr(0, colon_pos);
                    const size_t space_pos = constraint_info.find("   ", colon_pos);
                    const size_t num_end
                        = space_pos == std::string::npos ? constraint_info.size() : space_pos;
                    linenum = std::atoi(
                        constraint_info.substr(colon_pos + 1, num_end - colon_pos - 1).c_str());
                    source = space_pos == std::string::npos
                                 ? ""
                                 : constraint_info.substr(space_pos + 3);
                }
                std::string msg = "UNSATCONSTR: Unsatisfied constraint";
                const size_t start = source.find_first_not_of(" \t");
                if (start != std::string::npos) msg += ": '" + source.substr(start) + "'";
                VL_WARN_MT(filename.c_str(), linenum, "", msg.c_str());
            }
        }
    }
}

bool VlRandomizer::parseSolution(std::iostream& os) {
    std::string sat;
    if (!readNonBlankLine(os, sat)) return false;
    if (sat == "unsat") return false;
    if (sat != "sat") {
        std::stringstream msg;
        msg << "Internal: Solver error: " << sat;
        const std::string str = msg.str();
        VL_WARN_MT(__FILE__, __LINE__, "randomize", str.c_str());
        return false;
    }

    std::stringstream getValueStr;
    for (const auto& var : m_vars) {
        if (var.second->dimension() > 0) {
            auto arrVarsp = std::make_shared<const ArrayInfoMap>(m_arr_vars);
            var.second->setArrayInfo(arrVarsp);
        }
        emitGetValues(getValueStr, *var.second);
    }
    if (getValueStr.str() == "") {
        // Mark as m_checkOnly to skip generation of any subsequent solver calls
        m_checkOnly = true;
        return true;
    }
    os << "(get-value (" << getValueStr.str() << "))\n";
    // Quasi-parse S-expression of the form ((x #xVALUE) (y #bVALUE) (z #xVALUE))
    char c;
    if (!(os >> c) || c != '(') {
        VL_WARN_MT(__FILE__, __LINE__, "randomize",
                   "Internal: Unable to parse solver's response: invalid S-expression");
        return false;
    }
    while (true) {
        if (!(os >> c)) return false;
        if (c == ')') break;
        if (c != '(') {
            VL_WARN_MT(__FILE__, __LINE__, "randomize",
                       "Internal: Unable to parse solver's response: invalid S-expression");
            return false;
        }
        std::string name;
        std::string idx;
        std::string value;
        std::vector<std::string> indices;
        os >> name;
        indices.clear();
        if (name == "(select") {
            const std::string selectExpr = readUntilBalanced(os);
            name = parseNestedSelect(selectExpr, indices);
        }
        std::getline(os, value, ')');
        const auto flatIt = m_flatVars.find(name);
        const auto it = m_vars.find(name);
        if (flatIt == m_flatVars.end() && it == m_vars.end()) continue;
        const VlRandomVar& varr = flatIt != m_flatVars.end() ? *flatIt->second.first : *it->second;
        const std::string& baseName = varr.name();
        if (!varr.randModeIdxNone()) {
            // Static rand vars have their rand_mode in a class-package shared queue,
            // not the per-instance one.
            const VlQueue<CData>* const modep
                = m_staticVars.count(baseName) ? m_static_randmodep : m_randmodep;
            if (modep && !modep->at(varr.randModeIdx())) continue;
        }
        if (m_disabledVars.count(baseName)) continue;
        if (flatIt != m_flatVars.end()) {
            std::ostringstream ss;
            ss << "#x" << std::hex << std::setw(8) << std::setfill('0') << flatIt->second.second;
            idx = ss.str();
        } else if (!indices.empty()) {
            std::ostringstream oss;
            oss << varr.name();
            for (const auto& hex_index : indices) {
                const size_t start = hex_index.find_first_not_of(" ");
                if (start == std::string::npos || hex_index.substr(start, 2) != "#x") {
                    VL_FATAL_MT(__FILE__, __LINE__, "randomize",
                                "hex_index contains invalid format");
                    continue;
                }
                std::string trimmed_hex = hex_index.substr(start + 2);

                if (trimmed_hex.size() <= 8) {  // Small numbers: <= 32 bits
                    // Convert to decimal and output directly
                    oss << "[" << std::to_string(std::stoll(trimmed_hex, nullptr, 16)) << "]";
                } else {  // Large numbers: > 32 bits
                    // Trim leading zeros and handle empty case
                    trimmed_hex.erase(0, trimmed_hex.find_first_not_of('0'));
                    oss << "[" << (trimmed_hex.empty() ? "0" : trimmed_hex) << "]";
                }
            }
            const std::string indexed_name = oss.str();

            const auto iti = std::find_if(m_arr_vars.begin(), m_arr_vars.end(),
                                          [&indexed_name](const auto& entry) {
                                              return entry.second->m_name == indexed_name;
                                          });
            if (iti != m_arr_vars.end()) {
                std::ostringstream ss;
                ss << "#x" << std::hex << std::setw(8) << std::setfill('0')
                   << iti->second->m_index;
                idx = ss.str();
            } else {
                VL_FATAL_MT(__FILE__, __LINE__, "randomize",
                            "indexed_name not found in m_arr_vars");
            }
        }
        varr.set(idx, value);
    }
    return true;
}

void VlRandomizer::hard(std::string&& constraint, const char* filename, uint32_t linenum,
                        const char* source) {
    m_constraints.emplace_back(std::move(constraint));
    // Format constraint location: "filename:linenum   source"
    if (filename[0] != '\0' || source[0] != '\0') {
        std::string line;
        if (filename[0] != '\0') {
            line = std::string(filename) + ":" + std::to_string(linenum);
            if (source[0] != '\0') line += "   " + std::string(source);
        } else {
            line = source;
        }
        m_constraints_line.emplace_back(std::move(line));
    }
}

void VlRandomizer::soft(std::string&& constraint, const char* /*filename*/, uint32_t /*linenum*/,
                        const char* /*source*/) {
    m_softConstraints.emplace_back(std::move(constraint));
}

void VlRandomizer::disable_soft(const std::string& varName) {
    // IEEE 1800-2023 18.5.13: Remove all soft constraints referencing the variable
    m_softConstraints.erase(
        std::remove_if(m_softConstraints.begin(), m_softConstraints.end(),
                       [&](const std::string& c) { return c.find(varName) != std::string::npos; }),
        m_softConstraints.end());
}

void VlRandomizer::clearConstraints() {
    m_constraints.clear();
    m_constraints_line.clear();
    m_solveBefore.clear();
    m_softConstraints.clear();
    m_unique_arrays.clear();  // Re-registered by constraint setup
    m_uniformDomains.clear();
    m_uniformBlocked.clear();
    m_uniformPins.clear();
    // Keep m_vars for class member randomization
}

void VlRandomizer::clearAll() {
    m_constraints.clear();
    m_softConstraints.clear();
    m_vars.clear();
    m_diversityElement.clear();
    m_diversityValues.clear();
    m_diversityVarCursor = 0;
    m_randcVarNames.clear();
    m_randcUsedValues.clear();
    m_randcConstraintHash = 0;
    m_uniformDomains.clear();
    m_uniformBlocked.clear();
    m_uniformPins.clear();
}

void VlRandomizer::uniformPopcount(const std::string& name, int width, int count) {
    if (width <= 0 || width > 64 || count < 0 || count > width) return;
    const auto found = m_uniformDomains.find(name);
    if (found != m_uniformDomains.end()
        && (found->second.m_kind != UniformDomain::Kind::POPCOUNT || found->second.m_width != width
            || found->second.m_count != count)) {
        m_uniformBlocked.insert(name);
        return;
    }
    UniformDomain& domain = m_uniformDomains[name];
    domain.m_kind = UniformDomain::Kind::POPCOUNT;
    domain.m_width = width;
    domain.m_count = count;
}

void VlRandomizer::uniformValue(const std::string& name, int width, uint64_t value, bool first) {
    if (width <= 0 || width > 64) return;
    const auto found = m_uniformDomains.find(name);
    if (first && found != m_uniformDomains.end()) {
        m_uniformBlocked.insert(name);
        return;
    }
    if (found != m_uniformDomains.end()
        && (found->second.m_kind != UniformDomain::Kind::ENUM_VALUES
            || found->second.m_width != width)) {
        m_uniformBlocked.insert(name);
        return;
    }
    UniformDomain& domain = m_uniformDomains[name];
    domain.m_kind = UniformDomain::Kind::ENUM_VALUES;
    domain.m_width = width;
    if (width < 64) value &= (uint64_t{1} << width) - 1;
    if (std::find(domain.m_values.begin(), domain.m_values.end(), value)
        == domain.m_values.end()) {
        domain.m_values.push_back(value);
    }
}

void VlRandomizer::uniformRange(const std::string& name, int width, uint64_t low, uint64_t high,
                                bool first) {
    if (width <= 0 || width > 64) return;
    const uint64_t mask = width < 64 ? (uint64_t{1} << width) - 1 : ~uint64_t{0};
    const auto found = m_uniformDomains.find(name);
    // The compiler only describes ranges that are exact intervals of bit patterns
    if ((first && found != m_uniformDomains.end()) || low > high || high > mask
        || (found != m_uniformDomains.end()
            && (found->second.m_kind != UniformDomain::Kind::ENUM_VALUES
                || found->second.m_width != width))) {
        m_uniformBlocked.insert(name);
        return;
    }
    UniformDomain& domain = m_uniformDomains[name];
    domain.m_kind = UniformDomain::Kind::ENUM_VALUES;
    domain.m_width = width;
    domain.m_ranges.emplace_back(low, high);
}

void VlRandomizer::markRandc(const char* name) { m_randcVarNames.insert(name); }

void VlRandomizer::solveBefore(const std::string& beforeName, const std::string& afterName) {
    m_solveBefore.emplace_back(beforeName, afterName);
}

bool VlRandomizer::buildSolveLayers(std::vector<std::vector<std::string>>& layersr) {
    std::map<std::string, std::set<std::string>> graph;
    std::map<std::string, int> inDegree;
    std::set<std::string> solveBeforeVars;

    for (const auto& pair : m_solveBefore) {
        const std::string& before = pair.first;
        const std::string& after = pair.second;
        // Only consider variables that are actually registered
        if (m_vars.find(before) == m_vars.end() || m_vars.find(after) == m_vars.end()) continue;
        graph[before].insert(after);
        solveBeforeVars.insert(before);
        solveBeforeVars.insert(after);
        if (inDegree.find(before) == inDegree.end()) inDegree[before] = 0;
        if (inDegree.find(after) == inDegree.end()) inDegree[after] = 0;
    }

    // "solve x before y": edge x -> y, in-degree of y increases
    for (const auto& entry : graph) {
        for (const auto& to : entry.second) { inDegree[to]++; }
    }

    std::set<std::string> remaining = solveBeforeVars;
    while (!remaining.empty()) {
        std::vector<std::string> currentLayer;
        for (const auto& var : remaining) {
            if (inDegree[var] == 0) currentLayer.push_back(var);
        }
        if (currentLayer.empty()) {
            VL_WARN_MT("", 0, "randomize", "Circular dependency in solve-before constraints");
            return false;
        }
        std::sort(currentLayer.begin(), currentLayer.end());
        for (const auto& var : currentLayer) {
            remaining.erase(var);
            if (graph.count(var)) {
                for (const auto& to : graph[var]) { inDegree[to]--; }
            }
        }
        layersr.push_back(std::move(currentLayer));
    }
    return true;
}

const char* VlRandomizer::phasedLogic() const {
    for (const auto& var : m_vars) {
        if (var.second->dimension() == 0 || m_flatArrayElements.count(var.first)) continue;
        if (!var.second->hasMatchingElements(m_arr_vars, var.second->name())) return "ALL";
    }
    return solverLogic();
}

bool VlRandomizer::nextPhased(VlRNG& rngr, const std::vector<std::string>& uniqueExprs) {
    // Solve layer by layer with ALL constraints, pinning earlier layers
    std::vector<std::vector<std::string>> layers;
    if (!buildSolveLayers(layers)) return false;

    // One layer: all solve_before vars are independent, no ordering required
    if (layers.size() <= 1) return nextFlat(rngr, uniqueExprs);

    if (solvePhases(rngr, layers, uniqueExprs)) return true;
    if (!m_uniformPins.empty()) return false;
    // Retry once with the randc cycle cleared, as nextFlat does
    if (m_randcUsedValues.empty()) return false;
    m_randcUsedValues.clear();
    return solvePhases(rngr, layers, uniqueExprs);
}

bool VlRandomizer::solvePhases(VlRNG& rngr, const std::vector<std::vector<std::string>>& layers,
                               const std::vector<std::string>& uniqueExprs) {
    std::map<std::string, std::string> solvedValues;  // varName -> SMT value literal
    const char* const logicp = phasedLogic();

    for (size_t phase = 0; phase < layers.size(); phase++) {
        const bool isFinalPhase = (phase == layers.size() - 1);

        std::iostream& os = getSolver();
        if (!os) return false;

        os << "(set-option :produce-models true)\n";
        os << "(set-logic " << logicp << ")\n";
        emitDefines(os);
        emitDeclares(os, false);

        for (const auto& entry : solvedValues) {
            os << "(assert (= " << entry.first << " " << entry.second << "))\n";
        }
        emitAsserts(os, uniqueExprs, false);
        emitUniformPins(os);

        // Randc: exclude previously used values
        emitRandcExclusions(os);

        // Soft constraints participate in every phase, priority-ordered.
        relaxSoftConstraints(os);

        // Initial check-sat WITHOUT diversity (guaranteed sat if constraints are consistent)
        os << "(check-sat)\n";

        if (isFinalPhase) {
            // Final phase: use parseSolution to write ALL values to memory
            const bool sat = parseSolution(os);
            if (!sat) {
                os << "(reset)\n";
                return false;
            }
            if (!hasArrayVars()) captureDiversityValues();
            solveDiversity(rngr, os);
            // Record solved randc values for future exclusion
            recordRandcValues();
            os << "(reset)\n";
        } else {
            if (!checkSat(os)) {
                os << "(reset)\n";
                return false;
            }
            if (!solvePhaseValues(os, rngr, layers[phase], solvedValues)) {
                os << "(reset)\n";
                return false;
            }
            os << "(reset)\n";
        }
    }

    return true;
}

// Intermediate phase: extract this layer's values, then try one diversity round
bool VlRandomizer::solvePhaseValues(std::iostream& os, VlRNG& rngr,
                                    const std::vector<std::string>& layerVars,
                                    std::map<std::string, std::string>& solvedValuesr) {
    const auto emitGetValueCmd = [&]() {
        os << "(get-value (";
        for (const auto& varName : layerVars) {
            const auto it = m_vars.find(varName);
            if (it->second->dimension() > 0) {
                auto arrVarsp = std::make_shared<const ArrayInfoMap>(m_arr_vars);
                it->second->setArrayInfo(arrVarsp);
                // Enumerable arrays: query each element for a QF_ABV-safe pin.
                if (it->second->hasMatchingElements(m_arr_vars, it->second->name())) {
                    emitGetValues(os, *it->second);
                    continue;
                }
            }
            os << varName << " ";
        }
        os << "))\n";
    };
    // Get baseline values (deterministic, always valid)
    emitGetValueCmd();
    if (!parsePhaseValues(os, solvedValuesr)) return false;

    // Try diversity: add random constraint, re-check. If sat, get
    // updated (more diverse) values. If unsat, keep baseline values.
    os << "(assert ";
    randomConstraint(os, rngr, _VL_SOLVER_HASH_LEN, layerVars);
    os << ")\n";
    os << "(check-sat)\n";
    if (checkSat(os)) {
        emitGetValueCmd();
        (void)parsePhaseValues(os, solvedValuesr);
    }
    return true;
}

bool VlRandomizer::parsePhaseValues(std::istream& is,
                                    std::map<std::string, std::string>& solvedValuesr) {
    // Parse ((name value) ...): one paren-depth counter drives every match.
    char c = 0;
    is >> c;  // outer '('
    if (c != '(') return false;
    int depth = 1;
    std::string tokens[2];
    std::string cur;
    int fields = 0;
    const auto flush = [&]() {
        if (cur.empty()) return;
        if (fields < 2) tokens[fields] = cur;
        ++fields;
        cur.clear();
    };
    while (depth > 0 && is.get(c)) {
        if (c == '(') {
            ++depth;
            if (depth >= 3) cur += c;
        } else if (c == ')') {
            --depth;
            if (depth >= 2) {
                cur += c;
            } else if (depth == 1) {
                flush();
                if (fields == 2) solvedValuesr[tokens[0]] = tokens[1];
                fields = 0;
            }
        } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (depth >= 3) {
                cur += c;
            } else {
                flush();
            }
        } else {
            cur += c;
        }
    }
    return true;
}

#ifdef VL_DEBUG
void VlRandomizer::dump() const {
    for (const auto& var : m_vars) {
        VL_PRINTF("Variable (%d): %s\n", var.second->width(), var.second->name().c_str());
    }
    for (const std::string& c : m_constraints) VL_PRINTF("Constraint: %s\n", c.c_str());
}
#endif
