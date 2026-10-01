<!-- SPDX-FileCopyrightText: 2026-2026 ranxii
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# YVS 功能验证记录(SVA/UVM)

本文档记录使用外部开源项目 [chipsalliance/sv-tests](https://github.com/chipsalliance/sv-tests)
对 YVS 进行功能验证的结果与发现的问题。

## 验证环境

| 项目 | 值 |
|---|---|
| YVS 版本 | `Verilator 5.051 devel rev vUNKNOWN-built20260907-d8643374e`(本地 `install/` 目录,autotools 构建,与 conda/`~/.local` 中的旧版本互不影响) |
| 被测项目 | sv-tests(下载于 `/data/xiangshan/toolchain/sv-tests`,ISC 许可证) |
| 测试范围 | `tests/chapter-16/`(IEEE 1800-2023 第 16 章 Assertions,共 52 个用例,其中 26 个为 UVM 仿真用例,使用 YVS 内置 UVM 1.2 `uvm_pkg_all_v1_2_nodpi.svh`);以及散落于其他章节的 SVA 相关用例:`tests/chapter-9/9.4.2.4--event_sequence.sv`(命名 sequence + `##` 延迟,运行时用例)、`tests/chapter-11/11.10.3--empty_string.sv`(立即断言)、`tests/testbenches/`(11 个 UVM 组件用例,agent/env/scoreboard/sequencer 等,含立即断言) |
| 运行方式 | `sv-tests/run_yvs_tests.sh <pattern> 8`(该脚本调用 sv-tests 官方 Verilator runner,`PATH` 指向 `yvs/install/bin`) |

## 总体结果

**chapter-16 共 52 个用例:49 通过,3 失败**;补充的 13 个 SVA 相关用例(chapter-9 一个、
chapter-11 一个、testbenches 十一个)**全部通过**。

chapter-16 的 3 个失败中,2 个确认为 YVS 的 SVA 特性缺口(见下文),
1 个为 sv-tests 测试自身的缺陷(非 YVS 问题)。

通过的用例覆盖:立即/并发断言、property/sequence(含 `and`/`or`/`intersect`/
`throughout` 固定延迟形式)、local variable、`disable iff`、蕴含(`|->`/`|=>`、
`|=`/`#=`)、`$rose`/`$fell`/`$stable`/`$past`/`$changed`、`assume`/`cover`/`expect`、
多时钟 linear property、以及 26 个 UVM 1.2 环境下的 SVA 仿真用例(运行时断言检查 +
UVM_ERROR/FATAL 计数均为 0)。

补充用例结果:`chapter-9` 的 event sequence 用例以 simulation 模式运行并打印
`:assert:(True)` 自校验通过;`chapter-11` 的立即断言用例 elaboration 通过;
`testbenches` 11 个 UVM 组件用例全部以 UVM_ERROR/FATAL 为 0 通过(顺带验证了
agent/env/scoreboard/sequencer/monitor/resource_db 等 UVM 1.2 组件)。

______________________________________________________________________

## 已确认的问题

### 1. property `and` 组合子的操作数中不支持带范围周期延迟(`##[m:n]`)

- **现象**:`%Error-UNSUPPORTED: Unsupported: ranged cycle delay in an operand of property 'and'`

- **源码位置**:`src/V3AssertNfa.cpp:1438`(combiner 无法把分支内的 range 延迟
  mid-window 源折入 latch 的 match-now 信号,代码注释已说明)

- **最小复现**:

  ```systemverilog
  module top;
    logic clk, req, gnt0, gnt1, gnt2;
    sequence seq;
      @(posedge clk) ((req ##[1:6] gnt0) and (req ##[1:9] gnt1)) ##0 gnt2;
    endsequence
    assert property (seq);
  endmodule
  ```

  `verilator --lint-only repro.sv` 即报错。固定延迟形式(`##1`/`##2`)的 `and`
  操作数可以正常通过。

- **上游用例**:sv-tests `tests/chapter-16/16.7--sequence-and-range-uvm.sv`

- **影响**:含范围延迟的 `and` 分支属常见 SVA 写法(如多路 grant 仲裁的
  "任一条件成立"检查),建议按 commit `eddcb3a1f`/`0fb2e56bf` 系列(first-match
  范围后缀支持)的思路补齐。

### 2. 多时钟 `throughout` 包裹含 `intersect` 的 sequence 被拒绝

- **现象**:`%Error-UNSUPPORTED: Unsupported: non-linear multiclocked sequence or property (IEEE 1800-2023 16.13)`

- **源码位置**:`src/V3AssertPre.cpp:11532`

- **最小复现**:

  ```systemverilog
  module top;
    logic clk, req, gnt0, gnt1, gnt2;
    sequence seq;
      @(posedge clk) (req ##5 gnt0) intersect (req ##[1:9] gnt1);
    endsequence
    assert property (@(posedge clk) gnt2 throughout seq);
  endmodule
  ```

  触发条件:sequence 自带 leading clock、property 再加一层 clock(构成
  multiclock spec),且 `throughout` 的操作数内含 `intersect`。
  单时钟 `throughout`(操作数为普通 sequence 或 `and`)工作正常。

- **上游用例**:sv-tests `tests/chapter-16/16.7--sequence-throughout-uvm.sv`

- **附加观察(诊断信息不准确)**:当内外时钟相同时(如本例均为 `@(posedge clk)`),
  该结构语义上等价于单时钟属性,仍被报成 "non-linear multiclocked";
  且报错文案指向 IEEE 16.13 多时钟章节,容易误导用户。若能先做同钟归一化
  (hoistLeadingClock 已具备类似能力)再判定线性,可消除此误报。

______________________________________________________________________

## 分析后排除的问题(非 YVS bug)

### sv-tests `16.10--sequence-local-var-fail.sv` 失败 —— 测试自身缺陷

该用例 `should_fail: 1`,正确仿真的行为是断言触发、以非零码退出——YVS 正是如此
(日志:`Assertion failed ... sequence check failed :assert: (False)`),即 **YVS 对
带 local variable 的 sequence 运行时检查行为正确**。

失败原因是该测试在 `$error` 文案里硬编码了 `:assert: (False)`,而 sv-tests 的
logparser(`tools/logparser.py`)会对输出中所有 `:assert: (expr)` 行求值并要求
全部为真,与 `should_fail` 语义冲突。其姊妹用例 `16.10--property-local-var-fail.sv`
在 `$error` 文案中写的是 `:assert: (True)`,因此能通过——两相对比可确认是
sv-tests 该用例的书写问题。其他工具(VCS 等)在运行时正确触发断言时同样会"失败"。

______________________________________________________________________

## 第二轮验证:真实 RTL 项目 common_cells

第二个项目选用 [pulp-platform/common_cells](https://github.com/pulp-platform/common_cells)
(Apache-2.0,Solderpad 0.51),下载于 `/data/xiangshan/toolchain/common_cells`,另克隆其依赖
[pulp-platform/tech_cells_generic](https://github.com/pulp-platform/tech_cells_generic)。
这是工业界广泛使用的标准单元库,FIFO、仲裁器、CDC、流控等 82 个模块中 39 个内嵌了并发断言
(lowRISC 风格的 `assertions.svh` 宏,启用 `INC_ASSERT` 后展开为
`assert/assume property (@(posedge clk) disable iff ((rst) !== '0) prop)`,
注意 `disable iff` 使用 `!==`,是 X 感知的)。

### 2.1 全量编译(elaboration)验证:82 文件全部通过

```bash
verilator --lint-only --assert --timing -Wno-fatal \
  -I/data/xiangshan/toolchain/common_cells/include \
  src/*_pkg.sv(在前) src/*.sv \
  tech_cells_generic/src/rtl/tc_sync.sv tc_clk.sv
```

结果:0 错误。所有模块中的 `assert property` / `assume property` /
`disable iff` / `$isunknown` / `$stable` / `$onehot0` / `|->` / `|=>` / `$past`
等断言形态均被 YVS 前端接受并 elaborates。

### 2.2 运行时断言语义验证:全部符合预期

在 `/data/xiangshan/toolchain/yvs-sva-tb/` 编写了两个 testbench,
用 `verilator --binary --assert --timing` 编译运行:

| 场景 | 期望 | 结果 |
|---|---|---|
| `cc_fifo` 合法推流/弹流(clean) | 无断言触发 | ✅ 0 触发 |
| `cc_fifo` 满时继续 push | `full_write`(`full_o \|-> ~push_i`)触发 | ✅ 精准触发于违约拍 |
| `cc_fifo` 空时 pop | `empty_read`(`empty_o \|-> ~pop_i`)触发 | ✅ 精准触发于违约拍 |
| `cc_rr_arb_tree`(LockIn)随机+定向激励 200+ 拍 | `lock`(`req_o && !gnt_i \|=> idx_o == $past(idx_o)`)、`$onehot0`、`gnt0` 不触发 | ✅ 0 触发,且 TB 自检 idx 锁存期间未变化 |
| (对照)LockIn 协议下提前撤请求 | `lock_req` **assume** 触发 | ✅ assume property 在仿真中同样被检查 |
| 复位起始 rst_n=X 阶段 | X 感知 `disable iff ((rst) !== '0)` 不得误触发 | ✅ 无误触发 |

**本轮未发现新的 YVS 问题。** 结论:YVS 对真实 RTL 中常见的 SVA 写法
(协议断言 + X 感知 disable iff + assume + $past/|=>)前端 elaboration 和
运行时语义均正确。

______________________________________________________________________

## 第三轮验证:OpenTitan prim 库(断言宏体系最复杂的开源 RTL 之一)

第三个项目选用 [lowRISC OpenTitan](https://github.com/lowRISC/opentitan) 的
`hw/ip/prim` 基础库(Apache-2.0),sparse checkout 于
`/data/xiangshan/toolchain/opentitan`。其 `prim_assert.sv` 宏体系
(`ASSERT`/`ASSUME`/`COVER`/`ASSERT_INIT`/`ASSERT_FINAL`/`ASSERT_KNOWN`/
`ASSERT_KNOWN_IF`/`ASSERT_NEVER`/`ASSERT_PULSE`/`ASSERT_STABLE`/`ASSERT_MUTEX`/
`ASSERT_VALID_DATA`/`ASSERT_IF` 及 FPV 变体)是开源项目中最复杂的 SVA 宏系统;
**上游 Verilator 下该宏系统展开为空**(prim_assert.sv 中 `ifdef VERILATOR → dummy_macros`),而 YVS 的完整 SVA 支持使其可以真正启用。通过补丁
`yvs-sva-tb/ot_includes/prim_assert.sv`(仅去掉 `VERILATOR` 分支)启用标准宏。

### 3.1 全量编译(elaboration):155 文件全部通过

```bash
verilator --lint-only --assert --timing -Wno-fatal \
  -I yvs-sva-tb/ot_includes(在前) -I hw/ip/prim/rtl -I hw/ip/prim_generic/rtl \
  <全部 prim_pkg + 155 个 RTL 文件>
```

0 错误。排除的 5 个文件均依赖 prim 之外的包(`lc_ctrl_pkg`/`top_racl_pkg`/
`edn_pkg`),与 YVS 无关。6 个 warning 均为 lint 风格类(MULTITOP/IMPLICIT 等)。

### 3.2 运行时断言语义验证:全部符合预期

| 场景 | 涉及属性 | 结果 |
|---|---|---|
| `prim_fifo_async` 双时钟随机推流 155 拍(读写时钟 10ns/14ns) | `GrayWptr_A`/`GrayRptr_A`(`##1 $countones(ptr ^ $past(ptr)) <= 1`,**双时钟并发断言**) | ✅ 0 误触发,数据校验无 mismatch |
| `prim_lfsr`(LfsrDw=8, MaxLenSVA)随机使能+多次重种子 300 拍 | `NextStateCheck_A`(`##1 ... \|=> q == $past(...)`)、`NoLockups_A`、`ExtDefaultSeedInputCheck_A`(`\|=> q == $past(seed_i)`)、`MaximalLengthCheck0/1`、`CoeffCheck_A`、`OutputCheck_A` | ✅ 0 误触发 |
| `prim_fifo_sync` 随机推流 400 拍 | `ASSERT_KNOWN_IF`(rdata 已知当 rvalid)、`ASSERT_KNOWN` 全套输出 | ✅ 0 误触发 |
| (负向)非法参数 `LfsrDw=3` | `ASSERT_INIT(InputWidth_A)` | ✅ t=0 精准触发,证明断言宏确实激活 |

**本轮未发现 SVA 相关的新 YVS 问题。**

### 3.3 记录一个非 SVA 的已知限制(继承自上游 Verilator)

`prim_keccak.sv` 使用 generate 块内 `localparam int Offset = RhoOffset[x][y] % W;`(genvar 索引 unpacked localparam 数组)报错
"Expecting expression to be constant"。最小复现(`/tmp/yvs_repro/keccak_gen.sv`)
在 YVS 新旧两个构建上表现一致,属于上游 Verilator 对 unpacked 参数数组常量求值的
长期限制(参见 [verilator#1052](https://github.com/verilator/verilator/issues/1052)
及 [verilator#6283](https://github.com/verilator/verilator/issues/6283)),
非 fork 回归,建议从上游合入修复。

______________________________________________________________________

## 第四轮验证:Ibex RISC-V 核长时间仿真(真实程序数亿周期 + 全核断言激活)

第四个项目选用 [lowRISC Ibex](https://github.com/lowRISC/ibex)
(RISC-V RV32IMC 处理器核,Apache-2.0),克隆于 `/data/xiangshan/toolchain/ibex`。
这是迄今复杂度最高的验证对象:33 个 RTL 文件 + lowRISC prim 依赖,
全部模块内嵌 `prim_assert.sv` 并发断言(`ASSERT`/`ASSERT_KNOWN`/
`ASSERT_NEVER`/`ASSERT_INIT` 等,经第三轮补丁启用),在真实程序长时间
执行(数亿周期)中持续激活。

仿真平台(`/data/xiangshan/toolchain/yvs-sva-tb/`):

- `ibex_sw/`:`main.c` 双独立递推(LCG + xorshift/popcount)交叉校验,
  迭代 1\<<27 次,结束时向 MAGIC 地址写 0xC0FFEE01(自检失败写 0xDEADBEEF),
  `riscv64-linux-gnu-gcc -march=rv32im -mabi=ilp32 -O2 -nostdlib` 编译;
- `tb_ibex_top.sv`:ibex_top(SecureIbex=0/ICache=0/MemECC=0/RV32M=Fast)+
  512KB 统一 RAM,OBI 接口固定 3 拍响应延迟(读写均回 rvalid),
  收到 MAGIC 写即 $finish,200 亿周期看门狗。

### 4.1 本轮新发现并确认的 YVS 问题

#### 问题 3:包文件未在命令行显式给出时,迟加载的包触发 "Reference to X before declaration" 误报

- **现象**:编译 lowRISC 风格代码(模块头 `import pkg::*` 引用包内 typedef)
  时,若包文件(如 `ibex_pkg.sv`)**没有**列在命令行上、仅靠 `-I` 目录被
  YVS 按文件名自动加载,则报 50 个
  `%Error: Reference to 'xxx' before declaration (IEEE 1800-2023 6.18)`,
  指向 `ibex_dummy_instr.sv` 的 `lfsr_seed_t`、`ibex_decoder.sv` 的
  `cheriot_op_t` 等。把包文件**显式列在命令行最前**即全部消失(elaboration
  0 错误)。
- **机理**:`src/V3LinkDot.cpp:3610 checkDeclOrder()` 用 tokenNum 比较
  引用与声明的先后;包被迟加载时声明的 tokenNum 晚于已解析模块中的引用,
  跨文件的"先后"比较失去意义。
- **对比验证**:旧构建(conda,`a70be274f`)与新构建(`d8643374e`)行为
  完全一致,均为误报——**fork 长期存在的缺陷**,非近期回归。上游 Verilator
  编译 Ibex 无此问题(lowRISC CI 长期跑 Verilator lint)。
- **规避**:包文件一律显式前置列出。建议修复:`checkDeclOrder` 对
  `classOrPackagep()` 为空(经 wildcard import 解析)的引用直接跳过,
  或迟加载的包将其符号 declTokenNum 置 0。

#### 问题 4:`-O1`/`-O3` 下 EmitCConstPool 段错误(const pool 变量 valuep 为空)

- **现象**:`verilator --binary/--cc -O1/-O3` 编译 Ibex 时
  `%Error: Verilator internal fault`(SIGSEGV,rc=139);gdb 回溯:
  `V3EmitCConstPool.cpp:80 iterateConst(varp->valuep())`,某个
  `CONST_h*` 常量池变量的 `valuep()` 为 null
  (实例:`CONST_h2f97c5b1_0`,来自 `ibex_alu.sv:305` 的 `unique case`,
  4096-bit 位图掩码,即 V3Case 的 case→mask 表)。
  `-O0` 正常;`--lint-only` 也正常(崩溃发生在 emit 阶段)。
- **引入提交**:对 `a70be274f..d8643374e` 共 20 个提交做构建级二分
  (`git worktree` + 仅构建 `src/obj_opt/verilator_bin`,每步约 1 分钟),
  定位到 **`f2ae367c5` "Support SVA and experimental four-state simulation"**
  (该巨型提交重写了 V3Unknown(+3018 行)并新增 V3Fourstate(+4411 行);
  二分路径:d8643374e✗→eb8546b94✗→10d087a0b✗→9bcfb3a5d✗→5d0d96c2c✗
  →f2ae367c5✗,a70be274f✓)。
- **观察**:崩溃变量的值在最后一个 `--dump-tree` 阶段
  (096_variableorder)仍完好,推测在 variableOrder 之后、emit 之前
  被某个 -O 相关 pass 清空,精确 pass 待进一步定位。
- **影响**:任何使用 `unique case`/大位图掩码表的项目在 -O1+ 下无法
  编译;`-O0` 可规避但仿真速度下降约 5-10 倍。

### 4.2 长时间仿真结果

1\<<16 短程自检已通过:程序正确执行双递推交叉校验并写出
0xC0FFEE01(`TB_RESULT PASS`),全程 prim_assert 并发断言 0 误触发。
1\<<27 长程(约百亿周期量级)曾后台运行至 75.5 亿周期(每 5000 万周期
心跳:取指 37.7 亿次、CPI≈2、PC 稳定于循环体、断言 0 误触发),因会话
中断终止,未跑到 MAGIC 写。长程 PASS 结论以将来重跑为准。

### 4.3 其他记录

- **TB 排障备注(非 YVS 问题)**:`$time` 在 `timescale 1ns/1ps` 的
  TB 中返回 ps 数值(如周期 10 处打印 105000),新旧构建行为一致;
  仅为显示单位差异,不影响延迟语义(隔离流水线测试确认 NBA 3 级延迟
  精确为 3 拍)。
- **OBI 协议备注**:Ibex LSU 的写事务同样需要 `data_rvalid` 应答,
  TB 内存模型初版漏掉写响应导致核在首次 store 后挂死,属 TB 缺陷,
  修复后核全速运行。

______________________________________________________________________

## 复测记录(2026-09-08,新构建 `built20260908-a21e21453`)

拉入另一 AI Agent 的 7 个提交(`d8643374e..a21e21453`,主要修随机化偏置/
驱动强度合并/SVA attempt 清理性能等,见其 `docs/yas_improve.md`)后,
用本地 `install/` 重新构建并复测本文记录的全部 4 个问题:

| 问题 | 复测结果 |
|---|---|
| 问题1 `and` 操作数 `##[m:n]` | ❌ 未修复,仍报 `Unsupported: ranged cycle delay in an operand of property 'and'`(V3AssertNfa.cpp) |
| 问题2 多时钟 `throughout`+`intersect` | ❌ 未修复,仍报 `Unsupported: non-linear multiclocked sequence or property`(V3AssertPre.cpp) |
| 问题3 包迟加载 `before declaration` 误报 | ❌ 未修复,Ibex 文件集仍 50 个误报;**对方新增的 `t_package_late_import` 回归测试在本构建上同样失败**(官方 driver 确认) |
| 问题4 `-O1/-O3` EmitCConstPool SIGSEGV | ❌ 未修复,Ibex `--cc -O3` 仍 rc=139;**对方新增的 `t_sampled_const_pool` 回归测试 -O3 下功能失败**(`got=0 exp=2`,cover 未触发) |

回归检查(确认新提交未破坏既有能力):
sv-tests chapter-16 仍为 **49/52**(同样 3 个失败,含上述问题 1、2);
common_cells 全量 lint 仍 0 错误。

复测脚本:`yvs-sva-tb/retest/retest_all.sh`(一键跑 4 个问题的复现 +
对方 2 个新增回归测试)。

______________________________________________________________________

## 复现方法

```bash
# 1. 本地构建(不影响 conda / ~/.local 中的旧版本)
cd /data/xiangshan/toolchain/yvs
./configure --prefix=/data/xiangshan/toolchain/yvs/install
make -j16 && rm -rf install && make install

# 2. 运行 chapter-16(SVA)全部用例
/data/xiangshan/toolchain/sv-tests/run_yvs_tests.sh chapter-16 8

# 2. common_cells 运行时验证
cd /data/xiangshan/toolchain/yvs-sva-tb
export PATH=/data/xiangshan/toolchain/yvs/install/bin:$PATH
CC=/data/xiangshan/toolchain/common_cells
verilator --binary --assert --timing -Wno-fatal -I$CC/include \
  $CC/src/cc_pkg.sv $CC/src/cc_fifo.sv tb_cc_fifo.sv --top-module tb_cc_fifo -o sim_fifo --Mdir obj_fifo
./obj_fifo/sim_fifo +PHASE=clean   # 期望:无 [ASSERT FAILED]
./obj_fifo/sim_fifo +PHASE=full    # 期望:触发 full_write
./obj_fifo/sim_fifo +PHASE=empty   # 期望:触发 empty_read
verilator --binary --assert --timing -Wno-fatal -I$CC/include \
  $CC/src/cc_pkg.sv $CC/src/cc_lzc.sv $CC/src/cc_rr_arb_tree.sv \
  tb_cc_rr_arb_tree.sv --top-module tb_cc_rr_arb_tree -o sim_arb --Mdir obj_arb
./obj_arb/sim_arb                   # 期望:TB_ARB_DONE,无 [ASSERT FAILED]

# 3. 单条最小复现
export PATH=/data/xiangshan/toolchain/yvs/install/bin:$PATH
verilator --lint-only repro1.sv   # 问题1
verilator --lint-only repro2.sv   # 问题2

# 4. 第四轮(Ibex):包文件须显式前置,否则误报 before-declaration(问题3)
IBEX=/data/xiangshan/toolchain/ibex/rtl
VNP=$IBEX/../vendor/lowrisc_ip/ip/prim/rtl
VND=$IBEX/../vendor/lowrisc_ip/ip/prim_generic/rtl
OTG=/data/xiangshan/toolchain/opentitan/hw/ip/prim_generic/rtl
verilator --lint-only --assert --timing -Wno-fatal -Wno-TIMESCALEMOD \
  -I/data/xiangshan/toolchain/yvs-sva-tb/ot_includes -I$IBEX \
  -I/data/xiangshan/toolchain/ibex/vendor/lowrisc_ip/dv/sv/dv_utils -I$VNP \
  $OTG/prim_ram_1p_pkg.sv $VNP/prim_util_pkg.sv $VNP/prim_count_pkg.sv \
  $VNP/prim_mubi_pkg.sv $VNP/prim_cipher_pkg.sv $VNP/prim_secded_pkg.sv \
  $VNP/prim_alert_pkg.sv $VNP/prim_esc_pkg.sv $VNP/prim_pad_wrapper_pkg.sv \
  $VNP/prim_subreg_pkg.sv $VNP/prim_sha2_pkg.sv $VNP/prim_ascon_pkg.sv \
  $VNP/prim_trivium_pkg.sv \
  $(ls $IBEX/*.sv | grep -vE 'top_tracing|ibex_tracer|ibex_lockstep') \
  --top-module ibex_top
# 期望(问题3):50 个 "Reference to ... before declaration";
# 把 $IBEX/ibex_pkg.sv $IBEX/ibex_cheriot_pkg.sv 显式加到文件列表最前则 0 错误。
# 问题4:同一文件集,把 --lint-only 换成 --cc -O3 即 SIGSEGV;-O0 通过。
# 长仿真:
cd /data/xiangshan/toolchain/yvs-sva-tb/ibex_sw && ../obj_ibex/sim_ibex
# 期望:TB_MAGIC data=0xc0ffee01 + TB_RESULT PASS,无 Assertion failed
```

日志位置:`/data/xiangshan/toolchain/sv-tests/out/logs/Verilator/chapter-16/`。

______________________________________________________________________

## 修复与最终验收（2026-09-09）

本文记录的 4 个 YVS 问题均已修复。上文的失败结果和规避方法保留为修复前的
历史证据；当前工作区不再需要这些规避。

| 问题 | 修复 | 新增回归 |
|---|---|---|
| 1. property `and` 的操作数含 `##[m:n]` | `V3AssertNfa` 保存两个分支的 range mid-window 源，并把提前到达的 endpoint 折入 match-now/done 逻辑 | `t_sva_and_range`：左右分支分别先到达，运行时 cover 均命中 |
| 2. 同一时钟被误判为非线性多时钟 | 在 NFA lowering 前仅对 senses 完全相同的嵌套 `AstSClocked` 做归一化；真正的跨时钟 handoff 保持不变 | `t_sva_same_clock_throughout`：带 leading clock 的 `intersect` 被 `throughout` 包裹并正确命中 |
| 3. `-I` 自动加载包产生 declaration-order 误报 | `V3LinkDot` 对 wildcard import 得到的 typedef/class 不做无意义的跨文件 token 顺序检查 | `t_package_late_import`：包只通过 include search path 自动加载，typedef 和 class 均可解析及运行 |
| 4. `-O1/-O3` sampled const-pool 崩溃/错误 | `V3Sampled` 不再为不可变 constant-pool 引用创建 sampled backing variable；同时修正 const-pool emitter 的内部断言 | `t_sampled_const_pool`：`unique case` 表在 `-O3` 下被 SVA 采样，编译和 cover 计数均正确 |

全量回归还发现一个与问题 4 暴露路径相关的多线程生命周期缺陷：process-backed
coroutine 在 worker mtask 结束后可能把已释放的 `VlProcess` 留在 thread-local
context。`V3ExecGraph` 现于 mtask 边界清除该指针；
`vltmt/t_assert_nonconsec_rep` 的普通构建和 ASan 构建均已通过。

### 项目内回归

- 完整执行集合共 **7133 个 scenario：7124 pass、0 fail、9 个条件性 skip**。
  其中 core 为 7093 个（7084 pass、9 skip），UVM 为 29/29，另有 8 个高内存
  SVA 长测、`t_gantt_numa`、`lint-py` 和 dirty-worktree distribution 测试各自通过。
- 9 个 skip 均由当前环境或驱动的既有条件决定：缺少 libclang/compile database
  的 attributes 测试 3 个、Clang 驱动标记的 array-pattern 测试 2 个、未配置
  ccache 1 个、缺少 lcov/genhtml 2 个、当时环境缺少 sarif 1 个；没有跳过失败
  的功能测试。
- `make lint-py`、`make CPPCHECK_JOBS=6 cppcheck`、`format-c`、`format-py` 和
  `git diff --check` 均纳入最终静态检查。

### 外部项目回归

| 项目 | 最终结果 |
|---|---|
| `yvs-sva-tb` | `retest/retest_all.sh` 中问题 1～4 及两个项目内回归全部通过；另跑 common_cells FIFO 和 RR arbiter，均无误触发 |
| `axi4_avip` | master/slave assertion 与打包后的 UVM 1.2 一起 lint 通过，333 个 module、0 error。完整 UVM filelist 继续被项目自身 8 个非法 enum coverage bin（4-bit ID 使用 `[0:16]`）阻塞，不是本次 YVS 改动引入 |
| `axi-matrix-accelerator` | `mac_array_2x2_tb`、`matmul_2x2_kN_tb`（打印 PASS）、`matmul_2x2_k2_tb` 运行通过。其余两个 TB 被项目自身固定为 2x2 的 assertion 与 3x3 参数冲突阻塞；wrapper TB 还缺少 `cfg_m/cfg_n` 连接 |
| `opentitan` | 当前 YVS 且断言启用时，`prim_fifo_async`、`prim_fifo_sync`、`prim_lfsr` 三个运行时测试全部通过，无数据 mismatch 或断言误触发 |
| `ibex` | 不显式前置 `ibex_pkg.sv` 的迟加载 package lint 通过；`--cc -O3` 通过；全核以 `--binary --assert --coverage-user --timing -O3` 构建并运行 1\<<16 次自检，打印 `TB_MAGIC data=0xc0ffee01` 和 `TB_RESULT PASS` |

所有较重命令均在 systemd transient cgroup 中执行，关闭 swap，并设置明确内存硬
上限。core 全量峰值约 5.5 GiB，UVM 全量峰值约 14.6 GiB；本轮硬上限最高为
16 GiB，未超过用户要求的 20 GiB 上限。
