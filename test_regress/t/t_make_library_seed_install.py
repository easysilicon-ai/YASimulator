#!/usr/bin/env python3
# DESCRIPTION: Verilator: Install large UVM seed caches without oversized commands
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import hashlib
import os
from pathlib import Path
import shutil

import vltest_bootstrap

test.scenarios('dist')

repo = Path(os.environ['VERILATOR_ROOT'])
makefile = repo / 'Makefile'
make = shutil.which('make')
if not make or not makefile.is_file():
    test.skip('Configured Makefile and make required')

root = Path(test.obj_dir).resolve() / 'install'
shutil.rmtree(root, ignore_errors=True)
source = root / 'source'
build = root / 'build'
seed = source / 'cache/library/uvm-1.2'
seed.mkdir(parents=True)
build.mkdir()
(source / 'src').mkdir()
shutil.copyfile(repo / 'src/mkinstalldirs', source / 'src/mkinstalldirs')
for name in ['README', 'UVM-LICENSE.txt', 'UVM-NOTICE.txt']:
    (seed / name).write_text(name + '\n', encoding='utf8')
for name in ['verilator.pc', 'verilator-config.cmake', 'verilator-config-version.cmake']:
    (build / name).write_text('# install fixture\n', encoding='utf8')

# Expanding all these filenames into one recipe exceeds Linux's per-argument limit.
owned = []
for index in range(2000):
    key = hashlib.sha256(str(index).encode('ascii')).hexdigest()
    directory = seed / key[:2]
    directory.mkdir(exist_ok=True)
    for suffix in ['.json', '.o']:
        path = directory / (key[2:] + suffix)
        path.write_bytes(str(index).encode('ascii'))
        owned.append(path.relative_to(seed))


def run_target(target, stage, tag):
    test.run(cmd=[
        'cd',
        str(build), '&&', make, '-f',
        str(makefile), target, 'srcdir=' + str(source), 'DESTDIR=' + str(stage),
        'pkgdatadir=/share/yvs', 'pkgconfigdir=/lib/pkgconfig', 'VL_INST_INC_BLDDIR_FILES=',
        'VL_INST_INC_SRCDIR_FILES=', 'VL_INST_DATA_SRCDIR_FILES='
    ],
             logfile=str(root / (tag + '.log')),
             tee=False)


stage = root / 'stage'
installed = stage / 'share/yvs/cache/library/uvm-1.2'
# Source-only distributions do not need to carry prebuilt objects or seed metadata.
absent = root / 'absent_source'
absent.mkdir()
shutil.copytree(source / 'src', absent / 'src')
test.run(cmd=[
    make, '-f',
    str(makefile), 'installdata-uvm-cache', 'srcdir=' + str(absent),
    'DESTDIR=' + str(root / 'absent_stage'), 'pkgdatadir=/share/yvs'
],
         logfile=str(root / 'absent_install.log'),
         tee=False)
if (root / 'absent_stage/share/yvs/cache').exists():
    test.error('A source-only installation created an empty seed cache')

run_target('installdata', stage, 'large_install')
for name in owned:
    if (installed / name).read_bytes() != (seed / name).read_bytes():
        test.error('Installed seed contents differ: ' + str(name))

# Uninstall must remove only source-owned entries, preserving locally added files,
# even when those files use the same suffixes as the shipped cache entries.
custom = [installed / owned[0].parent / name for name in ['custom.json', 'custom.o']]
for path in custom:
    path.write_text('preserve\n', encoding='utf8')
run_target('uninstall', stage, 'large_uninstall')
if any((installed / name).exists() for name in owned):
    test.error('Uninstall left a shipped seed entry')
if any(path.read_text(encoding='utf8') != 'preserve\n' for path in custom):
    test.error('Uninstall modified a locally added seed file')

# With no object entries, unmatched shell globs must not become literal files.
for name in owned:
    (seed / name).unlink()
empty_stage = root / 'empty_stage'
run_target('installdata', empty_stage, 'empty_install')
empty_seed = empty_stage / 'share/yvs/cache/library/uvm-1.2'
if sorted(path.name for path in empty_seed.rglob('*')
          if path.is_file()) != ['README', 'UVM-LICENSE.txt', 'UVM-NOTICE.txt']:
    test.error('Unexpected files in metadata-only seed installation')
run_target('uninstall', empty_stage, 'empty_uninstall')
if empty_seed.exists():
    test.error('Uninstall left an empty seed directory')

test.passes()
