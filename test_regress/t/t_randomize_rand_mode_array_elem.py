#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition

import vltest_bootstrap

test.scenarios('simulator')

test.compile()

test.execute()

test.passes()
