#!/usr/bin/env python3
# DESCRIPTION: Verilator: Retry generated archive creation after interruption
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import os
from pathlib import Path
import shutil
import sys

import vltest_bootstrap

test.scenarios('dist')

make = shutil.which('make')
ar = shutil.which('ar')
if not make or not ar:
    test.skip('make and ar required')

root = Path(test.obj_dir).resolve()
shutil.rmtree(root, ignore_errors=True)
root.mkdir(parents=True)
verilator_root = Path(os.environ['VERILATOR_ROOT']).resolve()

fake_ar = root / 'fake_ar.py'
fake_ar.write_text(
    '#!/usr/bin/env python3\n'
    'from pathlib import Path\n'
    'import sys\n'
    'mode, archive, *members = sys.argv[1:]\n'
    'if mode == "-rc":\n'
    '    with Path("ar_members.log").open("a", encoding="utf8") as output:\n'
    '        output.writelines(member + "\\n" for member in members)\n'
    'Path(archive).touch()\n',
    encoding='utf8')

(root / 'fixture.mk').write_text(
    'VERILATOR_ROOT := ' + str(verilator_root) + '\n'
    'VM_PARALLEL_BUILDS := 1\n'
    'VM_PREFIX := Vretry\n'
    'VM_DEFAULT_RULES := 0\n'
    'include $(VERILATOR_ROOT)/include/verilated.mk\n'
    'fixture.a: a.o b.o\n',
    encoding='utf8')
for name in ['a.o', 'b.o']:
    (root / name).write_text(name + '\n', encoding='utf8')


def run_retry(tag):
    (root / 'fixture.a').unlink(missing_ok=True)
    (root / 'ar_members.log').unlink(missing_ok=True)
    (root / 'fixture.a.verilator_deplist.tmp').write_text(
        'a.o\nb.o\na.o\nb.o\n', encoding='utf8')
    test.run(cmd=[
        'cd',
        str(root), '&&', make, '-f', 'fixture.mk', 'fixture.a',
        "AR='" + sys.executable + ' ' + str(fake_ar) + "'"
    ],
             logfile=str(root / ('make_' + tag + '.log')),
             tee=False)
    members = (root / 'ar_members.log').read_text(encoding='utf8').splitlines()
    if members != ['a.o', 'b.o']:
        test.error('Archive retry reused stale dependency entries: ' + repr(members))
    if (root / 'fixture.a.verilator_deplist.tmp').exists():
        test.error('Archive retry left its dependency list behind')


run_retry('first')
run_retry('second')

# Also exercise the configured real archiver.  The fake archiver above proves
# the argument list was de-duplicated; this verifies the resulting archive.
(root / 'fixture.a').unlink(missing_ok=True)
(root / 'fixture.a.verilator_deplist.tmp').write_text(
    'a.o\nb.o\na.o\nb.o\n', encoding='utf8')
test.run(cmd=['cd', str(root), '&&', make, '-f', 'fixture.mk', 'fixture.a'],
         logfile=str(root / 'make_real.log'),
         tee=False)
archive_list = root / 'ar_real.log'
test.run(cmd=['cd', str(root), '&&', ar, 't', 'fixture.a'],
         logfile=str(archive_list),
         tee=False)
if archive_list.read_text(encoding='utf8').splitlines() != ['a.o', 'b.o']:
    test.error('Real archive contains duplicate or missing members')

test.passes()
