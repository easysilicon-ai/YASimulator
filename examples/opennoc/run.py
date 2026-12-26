#!/usr/bin/env python3
# DESCRIPTION: Verilator: Build and check the external OpenNoC testbenches with YAS
# SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import argparse
import os
import re
import shlex
import statistics
import subprocess
import sys
import time
from collections import Counter, defaultdict, deque
from itertools import zip_longest
from pathlib import Path

HERE = Path(__file__).resolve().parent
YAS = HERE.parents[1]
TOPS = ('tb_hnf', 'tb_rni')


def filter_sources(trace):
    """Serve the original file list to --pipe-filter, preserving source locations."""
    for request in sys.stdin:
        match = re.fullmatch(r'read "(.*)"\n', request)
        if not match:
            sys.exit(f'Unrecognized filter request {request!r}')
        path = Path(match[1])
        data = path.read_bytes()
        if path == Path('tb/tb_rni.sv'):
            data = data.replace(rb'\ERROR TIMEOUT', b'ERROR TIMEOUT')
            data = data.replace(b'$fsdbDumpfile("tb_rni.fsdb");', b'$dumpfile("tb_rni.vcd");')
            data = data.replace(b'$fsdbDumpvars;', b'$dumpvars(0, tb_rni);')
        elif trace and path == Path('tb/tb_hnf.sv'):
            data = data.replace(
                b'module tb_hnf;', b'module tb_hnf; initial begin '
                b'$dumpfile("tb_hnf.vcd"); $dumpvars(0, tb_hnf); end')
        sys.stdout.buffer.write(f'Content-Length: {len(data)}\n'.encode() + data)
        sys.stdout.buffer.flush()


def rn_flit(channel, node, value):
    """Apply the ID edits made by tb_hnf to a case-file flit."""
    if channel == 'TXSNP':
        # The extra 7 bits above the 92-bit snoop carry its destination.
        value = (value & ~((127 << 92) | (127 << 4))) | (node << 92)
        forward = (value >> 23) & 127
        if (node, forward) in ((8, 3), (40, 1)):
            value = (value & ~(127 << 23)) | ((40 if node == 8 else 8) << 23)
    elif (channel, node) != ('RXRSP', 40):
        # RN1's response driver assigns flit[j] directly, without rewriting IDs.
        value = (value & ~(0x3fff << 4)) | (node << (11 if channel.startswith('RX') else 4))
        if channel == 'TXDAT':
            value &= ~(127 << 30)  # HomeNID
    return value


def check_vectors(rtl):
    source = (rtl / 'tb/tb_hnf.sv').read_text()
    cases = [rtl / name for name in re.findall(r'"(\./case/[^"]+\.txt)"', source)]
    if len(cases) != 136 or sorted(cases) != sorted((rtl / 'case').rglob('*.txt')):
        raise ValueError('Expected 136 distinct HNF cases matching the files under rtl/case')
    # RN transfers are listed explicitly. The SN model generates other traffic.
    codes = {}
    for channel, rn, code in re.findall(
            r"`define (RXREQ|RXRSP|RXDAT|TXDAT|TXRSP|TXSNP)[12]?_RN([01])\s+7'b([01]{7})", source):
        codes[code] = (channel, 8 if rn == '0' else 40)
    if len(codes) != 16:
        raise ValueError('Unexpected HNF case encoding')
    vectors = []
    for path in cases:
        expected = defaultdict(list)
        vectors.append(expected)
        # tb_hnf stops at LAST_LINE. Mixed cases have explanatory text after it.
        for line in path.read_text().splitlines()[:50]:
            if line.split()[:1] == ['1111111']:
                break
            if not re.fullmatch(r'[01]{7}\s+[01]+', line.strip()):
                raise ValueError(f'Invalid HNF record in {path}: {line}')
            kind, bits = line.split()
            if kind in codes:
                channel, node = codes[kind]
                expected[channel].append(rn_flit(channel, node, int(bits, 2)))
        else:
            raise ValueError(f'No LAST_LINE within 50 records in {path}')
    return vectors


def check_hnf(log, vectors, events):
    count = len(vectors)
    results = [int(n) for n in re.findall(r'Test case\s+(\d+) pass', log)]
    if (results != list(range(1, count + 1))
            or re.findall(r'Total test cases:\s+(\d+)', log) != [str(count)]
            or log.count('All tests passed') != 1):
        raise ValueError('Incomplete or out-of-order HNF results')
    checks = ('SF status', 'L3 status', 'L3 data', 'SN data')
    cases = log.split('****** Initializing Stage ******')[1:]
    if len(cases) != count:
        raise ValueError('Incomplete HNF comparison log')
    for number, case in enumerate(cases, 1):
        observed = defaultdict(list)
        for channel, bits in re.findall(r'^NOC \d+ (\w+) (\S+)$', case, re.MULTILINE):
            value = int(bits, 2)
            # Exclude the SN (node 32) using SrcID on RX and TgtID on TX.
            shift = 92 if channel == 'TXSNP' else 11 if channel.startswith('RX') else 4
            if (value >> shift) & 127 != 32:
                observed[channel].append(value)
        expected = vectors[number - 1]
        if observed != expected:
            for channel in sorted(observed.keys() | expected.keys()):
                if observed[channel] != expected[channel]:
                    raise ValueError(f'HNF case {number} {channel} differs from its vector')
        for field in checks:
            if len(re.findall(rf'{field}\s+match !', case)) != 1:
                raise ValueError(f'HNF case {number} missing or duplicate {field} comparison')
    counts = Counter(event[1] for event in events)
    if counts != Counter(RXREQ=148, RXRSP=167, RXDAT=156, TXREQ=73, TXRSP=93, TXDAT=126, TXSNP=67):
        raise ValueError(f'Unexpected HNF traffic: {counts}')
    matched = sum(len(words) for case in vectors for words in case.values())
    return (f'{count} cases, {count * len(checks)} comparisons, {matched} RN flits checked '
            f'({counts["RXREQ"]} requests), {len(events)} CHI flits')


def read_beats(length, address_fields):
    """Predict the AXI lanes from the two fixed CompData flits in tb_rni."""
    banks = (0xCCCCCCCCCCCCCCCC0123456789ABCDEF, 0xFFFFFFFFFFFFFFFF1111111111111111,
             0x000000000000000002468ACE13579BDF, 0xEEEEEEEEEEEEEEEE3333333333333333)
    address = int(address_fields[:-5], 2)
    size = 1 << int(address_fields[-5:-2], 2)
    burst = int(address_fields[-2:], 2)
    span = size * (length + 1)
    if burst == 3:
        raise ValueError('Reserved AXI burst type')
    for beat in range(length + 1):
        current = address
        if burst == 1 and beat:  # INCR, align after the first transfer
            current = (address // size + beat) * size
        elif burst == 2:  # WRAP
            current = address // span * span + (address + beat * size) % span
        yield banks[(current // 16) % 4], beat == length


def check_rni_chi(events):
    """Match OpenNoC's 11-bit node IDs, transaction IDs and data beat positions."""
    pending = {}
    write_data = deque()
    requests = Counter()
    credits = Counter()
    for cycle, channel, *fields in events:
        if not channel.startswith(('TX', 'RX')):
            continue
        value = int(fields[0], 2)
        if channel == 'TXREQ':
            opcode = (value >> 62) & 127
        elif channel.endswith('DAT'):
            opcode = (value >> 49) & 15
        else:
            opcode = (value >> 38) & 31
        if not opcode:  # L-Credit return
            credits[channel] += 1
            continue

        src = (value >> 15) & 2047
        dst = (value >> 4) & 2047
        txn = (value >> 26) & 4095
        if (src, dst) != ((6, 0) if channel.startswith('TX') else (0, 6)):
            raise ValueError(f'Unexpected {channel} nodes {src} -> {dst} at cycle {cycle}')
        error = f'Unexpected {channel} opcode {opcode}, TxnID {txn} at cycle {cycle}'
        if channel == 'TXREQ':
            size = (value >> 69) & 7
            if txn in pending:
                raise ValueError(f'Reused pending TxnID {txn} at cycle {cycle}')
            requests[opcode] += 1
            if opcode == 3 and txn < 2048 and size == 6:  # ReadOnce, two CompData flits
                pending[txn] = deque([('RXDAT', 4, 0), ('RXDAT', 4, 2)])
            elif opcode == 24 and txn >= 2048:  # WriteUniquePtl, DBIDResp then Comp
                address = value >> 72
                beats = [0, 2] if size == 6 else [2 if address & 32 else 0]
                pending[txn] = deque([('RXRSP', 6, beats), ('RXRSP', 4, None)])
            else:
                raise ValueError(error)
        elif channel == 'TXDAT':  # NonCopyBackWrData follows DBIDResp order in this test.
            if opcode != 3 or not write_data or write_data.popleft() != (txn, (value >> 79) & 3):
                raise ValueError(error)
        elif channel == 'TXRSP':
            if opcode != 2:  # CompAck
                raise ValueError(error)
        else:
            if txn not in pending:
                raise ValueError(error)
            kind, expected, data = pending[txn].popleft()
            if (channel, opcode) != (kind, expected):
                raise ValueError(error)
            if channel == 'RXDAT' and (value >> 79) & 3 != data:
                raise ValueError(error)
            if opcode == 6:
                dbid = (value >> 54) & 4095
                write_data.extend((dbid, beat) for beat in data)
            if not pending[txn]:
                del pending[txn]
    if credits != Counter(TXREQ=4, TXRSP=4, TXDAT=4, RXRSP=15, RXDAT=15):
        raise ValueError(f'Unexpected RNI L-Credit returns {credits}')
    if requests != {3: 36, 24: 36} or pending or write_data:
        raise ValueError(f'Incomplete RNI CHI traffic, request counts by opcode {requests}')


def check_rni(log, events):
    """Check AXI bursts by ID, including LAST position and OKAY responses."""
    if log.count('test_result:PASSED') != 1:
        raise ValueError('RNI did not complete')
    reads = defaultdict(deque)
    writes = deque()
    responses = Counter()
    counts = Counter()
    for cycle, channel, *fields in events:
        counts[channel] += 1
        if channel.startswith(('TX', 'RX')):
            continue
        # The last field of AR/AW/W/R is a binary payload for trace comparison.
        values = list(map(int, fields if channel == 'B' else fields[:-1]))
        if channel == 'AR':
            ident, length = values
            reads[ident].extend(read_beats(length, fields[-1]))
        elif channel == 'AW':
            ident, length = values
            writes.append([ident, length + 1])
        elif channel == 'R':
            ident, status, last = values
            if status or not reads[ident] or (int(fields[-1], 2), last) != reads[ident].popleft():
                raise ValueError(f'Unexpected R beat at cycle {cycle}: {fields}')
        elif channel == 'W':
            (last, ) = values
            data = ('1111' if last else '0001') * 32
            if not writes or last != (writes[0][1] == 1) or fields[-1][16:] != data:
                raise ValueError(f'Unexpected W beat at cycle {cycle}: {fields}')
            writes[0][1] -= 1
            if last:
                responses[writes.popleft()[0]] += 1
        elif channel == 'B':
            ident, status = values
            if status or not responses[ident]:
                raise ValueError(f'Unexpected B response at cycle {cycle}: {fields}')
            responses[ident] -= 1
    expected = Counter(AR=27,
                       AW=27,
                       R=241,
                       W=242,
                       B=27,
                       TXREQ=76,
                       TXRSP=15,
                       TXDAT=54,
                       RXRSP=87,
                       RXDAT=87)
    if any(reads.values()) or writes or any(responses.values()) or counts != expected:
        raise ValueError(f'Incomplete RNI bursts or unexpected traffic: {counts}')
    check_rni_chi(events)
    return '27 reads, 27 writes, 241 R and 242 W beats, 319 CHI flits'


def validate(path, top, vectors):
    log = path.read_text(errors='replace')
    try:
        if re.search(
                r'%(Error|Fatal)|NOT match|NOT FOUND|TIMEOUT|test_result:FAILED|Assertion failed|^Error[-:]',
                log, re.MULTILINE):
            raise ValueError('Simulation reported a failure')
        events = [line.split()[1:] for line in log.splitlines() if line.startswith('NOC ')]
        summary = check_hnf(log, vectors, events) if top == 'tb_hnf' else check_rni(log, events)
        return summary, events
    except (ValueError, IndexError) as exc:
        raise ValueError(f'{exc}. See {path}') from exc


def compare(reference, events, path):
    for index, (expected, actual) in enumerate(zip_longest(reference, events), 1):
        if expected != actual:
            raise ValueError(f'First mismatch at transfer {index}. See {path}\n'
                             f'  reference {expected}\n  actual    {actual}')


def run_logged(command, cwd, log, env, timeout=None):
    # A pipe lets communicate() wait for EOF directly. The polling delay of
    # wait(timeout=...) can exceed the duration of a short RNI simulation.
    with log.open('wb') as stream:
        start = time.perf_counter()
        try:
            result = subprocess.run(command,
                                    cwd=cwd,
                                    env=env,
                                    stderr=subprocess.STDOUT,
                                    stdout=subprocess.PIPE if timeout else stream,
                                    timeout=timeout,
                                    check=False)
        except subprocess.TimeoutExpired as exc:
            stream.write(exc.output or b'')
            sys.exit(f'{command[0]} exceeded {timeout} s. See {log}')
        elapsed = time.perf_counter() - start
        if result.stdout:
            stream.write(result.stdout)
    if result.returncode:
        sys.exit(f'{command[0]} exited with {result.returncode}. See {log}')
    return elapsed


def run_top(args, top, rtl, env):
    config = [top, '4state' if args.fourstate else '2state', f't{args.threads}']
    options = [
        '+define+TB_INFO' if top == 'tb_hnf' else '+define+ASSERT_CHECKER_ON',
        str(HERE / f'{top[3:]}_monitor.sv')
    ]
    if args.serial_axi and top == 'tb_rni':
        config.append('serial')
        options.append('+define+AW_AFTER_AR_EN')
    if args.fourstate:
        options.extend(['--fourstate', '-Wno-FUTURE'])
    if args.native:
        config.append('native')
        options.extend(['-CFLAGS', '-O3 -march=native'])
    if args.trace:
        config.append('trace')
        options.extend(['--trace-vcd', '--trace-depth', '2'])
    out = args.work_dir.resolve() / '-'.join(config)
    out.mkdir(parents=True, exist_ok=True)
    print(f'{top}  {out}', flush=True)
    vectors = []
    if top == 'tb_hnf':
        vectors = check_vectors(rtl)
        case = out / 'case'
        if not case.is_symlink():
            case.symlink_to(rtl / 'case', target_is_directory=True)
        if case.resolve() != (rtl / 'case').resolve():
            raise ValueError(f'{case} points at another checkout. Choose a separate --work-dir')

    reference = None
    if args.compare:
        reference_path = args.compare / f'{top}.log'
        _, reference = validate(reference_path, top, vectors)
        print(f'  Comparing transfers with {reference_path}', flush=True)

    # Include the filter revision in the command tracked by --skip-identical.
    script = Path(__file__).resolve()
    filter_cmd = shlex.join([
        sys.executable,
        str(script), '--filter',
        str(int(args.trace)),
        str(script.stat().st_mtime_ns)
    ])
    command = [
        str(YAS / 'bin/verilator'), '--binary', '-j',
        str(args.jobs), '--threads',
        str(args.threads), '--timing', '--assert', '--top-module', top, '-Wno-fatal',
        '+incdir+include+misc', '+incdir+src+misc', '--pipe-filter', filter_cmd, '-f',
        'file_list_tb.f', '--Mdir',
        str(out), *options
    ]
    (out / 'command.txt').write_text(shlex.join(command) + '\n')
    # Keep the diagnostics from the last translation across --skip-identical builds.
    build_log = out / 'build.log'
    build = run_logged(command, rtl, build_log, env)
    report = build_log.read_bytes()
    if b'in 0 modules' not in report:
        (out / 'verilation.log').write_bytes(report)
    waveform = out / f'{top}.vcd'
    times = []
    for index in range(args.repeat):
        path = out / f'run-{index + 1}.log'
        prev_trace = waveform.stat().st_mtime_ns if args.trace and waveform.exists() else None
        times.append(run_logged([str(out / f'V{top}')], out, path, env, args.timeout))
        if args.trace:
            trace = waveform.stat()
            if not trace.st_size or trace.st_mtime_ns == prev_trace:
                raise ValueError(f'Missing or stale trace {waveform}')
        summary, events = validate(path, top, vectors)
        if reference is None:
            reference = events
        else:
            compare(reference, events, path)
    print(
        f'  PASS  {summary}\n  Build {build:.3f} s, median wall time '
        f'{statistics.median(times) * 1000:.2f} ms over {args.repeat} run(s)',
        flush=True)


def positive(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError('Expected a positive integer')
    return number


def main():
    parser = argparse.ArgumentParser(description='Run OpenNoC using this YAS checkout')
    parser.add_argument('opennoc', type=Path, help='OpenNoC checkout containing rtl/')
    parser.add_argument('--work-dir', type=Path, default=HERE / 'obj_dir')
    parser.add_argument('--top', choices=TOPS, help='Default runs both testbenches')
    parser.add_argument('-j', '--jobs', type=positive, default=min(os.cpu_count() or 1, 8))
    parser.add_argument('--threads', type=positive, default=1, help='Simulation threads')
    parser.add_argument('--repeat', type=positive, default=1)
    parser.add_argument('--timeout', type=positive, default=60, help='Seconds per simulation')
    parser.add_argument('--fourstate',
                        action='store_true',
                        help='Use experimental four-state mode')
    parser.add_argument('--serial-axi',
                        action='store_true',
                        help='Enable AW_AFTER_AR_EN in tb_rni')
    parser.add_argument('--native', action='store_true', help='Compile C++ with -O3 -march=native')
    parser.add_argument('--trace', action='store_true', help='Write a VCD at depth two')
    parser.add_argument('--compare',
                        type=Path,
                        help='Compare transfers with monitored <top>.log files in this directory')
    args = parser.parse_args()
    rtl = args.opennoc.resolve() / 'rtl'
    if not (rtl / 'file_list_tb.f').is_file():
        parser.error(f'Cannot find {rtl / "file_list_tb.f"}')
    binary = YAS / 'bin/verilator_bin'
    if not os.access(binary, os.X_OK):
        parser.error(f'Build YAS first. Cannot execute {binary}')
    env = dict(os.environ, VERILATOR_ROOT=str(YAS), VERILATOR_BIN=str(binary))
    version = subprocess.check_output([str(binary), '--version'], env=env, text=True).strip()
    print(f'{binary}  {version}', flush=True)
    for top in ([args.top] if args.top else TOPS):
        run_top(args, top, rtl, env)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--filter']:
        filter_sources(sys.argv[2] == '1')
    else:
        try:
            main()
        except (ValueError, OSError, subprocess.SubprocessError) as error:
            sys.exit(str(error))
