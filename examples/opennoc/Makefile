# DESCRIPTION: Verilator: Run the external OpenNoC testbenches with YAS
# SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

.PHONY: all clean
all:
ifdef OPENNOC_ROOT
	python3 run.py "$(OPENNOC_ROOT)" $(RUN_FLAGS)
else
	@echo "OpenNoC example skipped. Set OPENNOC_ROOT to the OpenNoC checkout."
endif

clean:
	rm -rf obj_dir
