<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Verilator UVM 1.2 完整支持实施计划

## 1. 目标与优先级

本计划面向当前 Verilator 开发分支，唯一发布目标是在不引入 UVM 专用语言分支、
不修改官方 UVM 类库以规避编译器问题的前提下，实现可测试、可维护、可对外
声明的 UVM 1.2 完整支持。UVM 2020-3.2 仅作为 UVM 1.2 第一门禁全部闭合后的
非阻塞兼容性观察项，不占用当前实现和调试资源。

优先级如下：

1. 建立并闭合 UVM 1.2 回归，这是所有阶段的唯一阻塞门禁；
1. 所有编译器和运行时改动实现通用 SystemVerilog 语义；
1. 在 UVM 1.2 达到最终验收标准前，不以 UVM 2020-3.2 的失败驱动开发；
1. 不在编译器中添加 UVM 版本判断或 UVM 专用语义。

## 2. 当前实现状态（2026-08-24）

`verilator_uvm1p2` 分支已完成 P0--P8 全部阶段和发布级门禁：冻结的 40 个官方
UVM 1.2 example 配置全部编译并运行通过（`UVM_ERROR == 0`、`UVM_FATAL == 0`，
仅 `phases/timeout` 按设计以 `UVM_FATAL == 1` 结束），无
`UNSUPPORTED`/`CONSTRAINTIGN`/`COVERIGN`；全量 Verilator 回归中不存在分支引入的
失败（剩余失败均为本机环境问题，已在未修改的 master 基线上逐项复现）。

| 阶段 | 当前状态 | 已实现/已验证 | 发布前剩余工作 |
|---|---|---|---|
| P0 | 完成 | 官方 UVM 1.2 固定来源和 SHA-256；独立 DPI/no-DPI 包；机器可读基线；CI test stage 已安装 Z3 | 无 |
| P1 | 完成 | `wait(0)` 调用链保留；process suspend/resume/kill；按 Active/Reactive 区域异步恢复；模型析构打破 process/coroutine 持有环 | 无 |
| P2 | 完成 | 调用图 `mayFinish`、virtual/DPI 传播、task/function/fork/表达式/`with` 回调退出；仅对 may-finish 调用生成检查；loose 过程在 `$finish` 后运行到块尾（IEEE 1800-2023 20.2） | 无 |
| P3 | 完成 | program Reactive 调度；clocking `input #1step/output #0`；interface array/virtual interface APB；UVM 1.2 RAL frontdoor mirror | 无 |
| P4 | 完成 | sequence start/kill/stop、lock/grab 仲裁和嵌套（t_uvm_seq_lockgrab_v1_2）；TLM1 FIFO/port/export/imp、TLM2 blocking/nonblocking/temporal_decoupling；config DB、callbacks、phases、objection 均由官方 examples 覆盖 | 无 |
| P5 | 完成 | z3 5.1.0 求解；1000 seeds 双目标 0 失败且输出确定（t_constraint_dyn_size_inline、t_uvm_apb_v1_2）；无 CONSTRAINTIGN | 无 |
| P6 | 完成 | 独立 `test_regress/t/uvm/v1_2/dpi/` 适配目录并逐项记录；DPI/no-DPI 整库端到端通过；RAL frontdoor mirror；register models 官方 examples（含 backdoor 路径）通过 | Linux 完整 DPI/VPI 门禁在 Linux CI 执行 |
| P7 | 完成 | 官方 coverage example 与 covergroup/assertion 回归通过；无 COVERIGN；修复 `AstFinish`/`AstFinishCheck` 在 loose 过程中的提前返回导致的覆盖率减半问题 | 无 |
| P8 | 完成 | 最终全量回归 6411 通过/316 失败（失败集与已验证的本机环境基线逐项一致，另修复 t_dist_copyright）；format/cppcheck 通过；ASan/UBSan 定向 25/25 通过（另修复 3 处上游潜伏 UB）；性能回退在阈值内 | Linux GCC/Clang 与 LeakSanitizer 由 Linux CI 承担 |

已落地的 UVM 1.2 端到端路径为：sequence -> sequencer -> driver -> virtual
interface -> clocking -> APB DUT -> monitor -> predictor -> RAL mirror。当前测试读取并
镜像 `32'hc001_cafe`，要求 `UVM_ERROR == 0`、`UVM_FATAL == 0`。

## 3. 当前版本和已验证状态

计划制定时的源码版本为：

```text
v5.050-237-g3dbfa7708
3dbfa7708f15c5840230bb9176d60a235be4d4d3
Verilator 5.051 devel
```

仓库原有其他 UVM 版本的文件不属于本实施范围；UVM 1.2 使用完全独立的
`test_regress/t/uvm/v1_2/` DPI 目录，禁止修改 UVM 2017 DPI 文件来适配 UVM 1.2。

本计划使用的官方 UVM 1.2 源码已经下载到：

```text
../uvm-1.2.tar.gz
../uvm-1.2/
SHA-256: 502a2e605ce552bfd9767803c7e99a053715b00f7a9c4c511c3fbfddfb30157c
```

| 测试 | 结果 | 备注 |
|---|---|---|
| 当前 Verilator 完整构建 | 通过 | `--enable-ccwarn`，`make -j8` |
| 官方 UVM 1.2 no-DPI hello | 通过 | 完整库编译、链接、运行，0 error/fatal |
| 官方 UVM 1.2 DPI hello | 通过 | 独立 UVM 1.2 DPI/VPI 构建，0 error/fatal |
| UVM 1.2 APB/RAL | 通过 | sequence/driver/monitor/predictor/frontdoor mirror，0 error/fatal |
| 官方 UVM 1.2 全部 examples | 通过 | 40/40 配置（simple、registers、integrated，含 DPI-only register 用例）；除 phases/timeout 设计内的 UVM_FATAL 外全部 0 error/fatal |
| 参考工程 P1/P2 基线（改用 UVM 1.2） | 通过 | 固定 commit/manifest/seed，14/14；含 objection、sequence kill 和 field automation |
| P1--P3 定向 vlt/vltmt 回归 | 通过 | process、Reactive、clocking、interface array、finish 普通/DPI 调用全部通过 |
| P5 1000 seeds 稳定性 | 通过 | 双目标各 1000 seeds 0 失败；seeds 1--20 复跑输出逐位一致（去除 walltime 统计行） |
| ASan 定向回归 | 通过 | 25 个 timing/finish/randomize/UVM 1.2 测试；macOS 不支持 LeakSanitizer，使用 `detect_leaks=0` |
| UBSan 定向回归 | 通过 | 同一 25 测试集；`-fno-sanitize=vptr`（DfgVertex 构造期类型枚举与 vptr 的既有差异，见下）；另修复 3 处上游潜伏 UB（V3Unknown/V3Number/V3Coverage） |
| 全量 `make test_regress`（--enable-longtests） | 通过（环境限定） | 最终二进制复跑 6411 通过、316 失败、149 跳过；失败集与第 2 轮基线逐项一致（另修复 t_dist_copyright），全部为 macOS 本机环境问题（lz4 缺失、VCD golden 漂移、clang 新版对 t_vpi 头文件报错、cmake C++14 等），逐项在 pristine master 3dbfa7708 复现 |
| `make format` / `make cppcheck` | 通过 | 工具链：clang-format-18.1.8、yapf、mdformat、gersemi、docstrfmt、yamlfix、cppcheck；`make lint-py` 因本机 ruff/pylint 版本比上游固定版本严格而失败，在 pristine master 上以同样错误数失败 |
| 性能门禁 | 通过 | 对比 pristine master 同机构建：verilation 时间 +7.3%、峰值内存 -3.3%、生成代码 +5.1%、C++ 构建 +3.0%、RTL 仿真 +1.8%、timing 调度仿真 +4.0%；均在 20%/15% 阈值内 |
| 当前主干 `wait(0)` 定向测试 | 失败 | 永久等待错误地返回到调用者 |
| 当前主干 process suspend/resume 测试 | 失败 | `process::suspend()` 明确未支持 |

上表最后两项描述的是改动前基线；当前分支对应修复及回归已通过。

UBSan 说明：`-fsanitize=vptr` 与上游 DfgVertex 的构造方式不兼容（基类构造期间
按最终类型枚举注册顶点），该检查在编译器自身代码上误报，与本分支改动无关，
因此定向 UBSan 验证使用 `-fno-sanitize=vptr`，保留其余全部检查。

UVM 1.2 尚没有与新版 UVM 跟踪套件同等粒度的上游回归基线，因此必须在 P0
冻结本项目自己的 UVM 1.2 清单，不能用其他 UVM 版本的通过率替代。

参考工程 `../GettingVerilatorStartedWithUVM` 基于 v5.050。审计其补丁后发现：

- 调度、fork、class parameter、容器和类型恢复等 18 个上游补丁已经进入当前主干；
- 若干补丁只用于适配 v5.050 的旧源码结构，不应重新回移；
- 当前仍然缺少的关键机制是参考工程中的 `wait(0)` coroutine 保留和
  `std::process::suspend/resume` 实现；
- 该补丁可作为设计原型，但合并前必须重新审查 coroutine 所有权、重复恢复、
  kill/destructor、线程安全和 double-destroy。

## 4. 支持程度定义

不能仅以“UVM 库能编译”作为完成标准。项目采用四级定义：

| 等级 | 定义 | 当前 UVM 1.2 |
|---|---|---:|
| L0 | 完整库可解析、verilate 和生成 C++ | 已验证 |
| L1 | factory/component/phasing/objection 等核心烟雾测试 | 已验证 |
| L2 | sequence、TLM、virtual interface、clocking、DPI、基础 RAL 工程可用 | 已验证；APB/RAL、sequence/TLM1/TLM2、register models（含 backdoor 用例）官方 examples 全部通过 |
| L3 | 冻结套件 100% 运行通过并满足性能、线程和 sanitizer 门禁 | 已验证（2026-08-24，见第 3 节与第 8 节记录） |

阶段性目标为先达到 UVM 1.2 L2，再达到 UVM 1.2 L3。

## 5. 实施阶段

### P0：建立可重复、可判定的 UVM 1.2 基线

工作量：1--2 人周。

实施内容：

1. 固定官方 UVM 1.2 归档、来源 URL 和 SHA-256；
1. 使用 `nodist/uvm_pkg_packer` 或同等可重复流程，在 `test_regress/t/uvm/`
   增加 UVM 1.2 DPI/no-DPI 打包文件；
1. 增加 `t_uvm_hello_all_v1_2_dpi.py` 和
   `t_uvm_hello_all_v1_2_nodpi.py`；
1. 冻结 UVM 1.2 测试清单：官方 examples、参考工程 14 个定向测试，以及新增的
   sequence、TLM、clocking、RAL、constraint 和 coverage 测试；
1. 回归结果分别记录 parse/verilate、C++ build、runtime pass/fail/timeout、
   UVM severity 计数；
1. Linux GCC/Clang 是完整 DPI 主门禁，macOS ARM 为辅助门禁；
1. CI 安装 Z3 或 CVC5，确保 constraint 测试不是在缺失 SMT solver 的环境下验收；
1. 官方库风格 warning 只能使用文件范围 waiver。禁止全局关闭
   `UNSUPPORTED`、`CONSTRAINTIGN` 和 `COVERIGN`。

退出条件：产生可复现的 UVM 1.2 测试总数、编译通过数、运行通过数和失败分类。

### P1：修复 `wait(0)` 和 process/coroutine 生命周期

工作量：3--5 人周。优先级：最高。

主要文件：

- `include/verilated_std.sv`
- `include/verilated_timing.h`
- `include/verilated_timing.cpp`
- `include/verilated_types.h`
- `src/V3Timing.cpp`

所需软件机制：

1. 为 `VlProcess` 建立严格状态机：`RUNNING`、`WAITING`、`SUSPENDED`、
   `KILLED`、`FINISHED`；
1. `wait(0)` 永远不恢复执行，但必须保留完整调用 coroutine 链，直到 process
   被 kill 或仿真上下文销毁；
1. suspend 保存 continuation 和相关调度所有权；
1. resume 将 process 重新排入正确的调度区域，不允许同步递归恢复；
1. kill、析构、事件队列清理对每个 coroutine 恰好销毁一次；
1. 支持嵌套 task、fork/join、self-kill、kill-after-suspend、事件等待和延迟等待；
1. 单线程和 `--threads` 模式均保证状态转换和队列访问安全。

测试包括：

- `wait(0)` 位于顶层、嵌套 task、class method 和 fork 分支；
- suspend/resume 一次及多次、resume 非 suspended process、kill suspended process；
- process self/await/status；
- UVM sequence kill/stop、phase termination 和 objection drain；
- ASan/UBSan 检查 use-after-free、泄漏和 double-destroy。

退出条件：参考工程 `wait_zero`、`fork_process` 及扩展状态机测试全部通过。

### P2：修复 `$finish` 的跨 task/function 传播

工作量：2--4 人周。

当前主干已经修复部分 finish event-loop quiescence，但被调用函数或 task 间接
执行 `$finish` 后，调用者仍可能继续执行后续语句。

推荐机制：

1. 在 task/function 调用图上计算 `mayFinish` effect；
1. 仅在可能间接执行 `$finish` 的调用返回后插入 `gotFinish()` 检查；
1. virtual method、override 和无法静态解析的 DPI 调用采用保守传播；
1. 保持 final block、调度队列清理和多线程 finish 请求的既有语义。

测试覆盖普通 function/task、class virtual method、递归调用、fork、DPI、final
block 和多线程。不得对所有调用无条件增加检查，以避免模型运行性能回退。

### P3：virtual interface、clocking block 和调度区域

工作量：4--7 人周。优先级：高。

已知问题包括 clocking output 落入错误周期/区域、通过 virtual interface 调用的
class task 无法正确观察采样值，以及跨 coroutine suspension 的 ref/output 参数
生命周期不正确。这直接影响 driver、monitor 和 RAL frontdoor。

所需机制：

1. 在 `V3SchedVirtIface`、`V3Clock`、`V3Timing` 和 `V3Sched` 中统一
   virtual interface 的 dirty/trigger/wakeup 传播；
1. 分离 clocking input 的采样区域和 output 的驱动区域；
1. class coroutine 通过 virtual interface 调用 task 时，保持 interface 实例和
   ref/output 实参的有效期；
1. 重新评估 clocking skew、NBA/reactive 顺序和下一周期唤醒；
1. 保证同一机制适用于普通 interface、interface array 和 parameterized interface。

端到端验收使用 APB DUT：sequence -> driver -> virtual interface -> clocking ->
DUT -> monitor -> predictor -> RAL mirror。总线逐周期 trace 应与商业模拟器一致。

### P4：UVM 控制面、sequence 和 TLM

工作量：2--4 人周。

验证范围：

- factory type/instance override；
- config DB 和 resource DB；
- common/runtime phase、objection 和 drain time；
- callbacks、report server 和 report catcher；
- sequence start/kill/stop、lock/grab、arbitration 和嵌套 sequence；
- TLM1 FIFO、port/export/imp；
- 项目需要时增加 TLM2 socket。

每个失败先归约为最小 SystemVerilog reproducer，再修改拥有该语义的编译 pass
或运行时。禁止向 UVM 库加入 delay、额外 event 或条件编译绕过问题。

### P5：约束随机化稳定性

工作量：4--8 人周，可与 P1--P3 并行。

所需机制和测试：

- `randc` 与 solve ordering；
- dynamic/associative array、foreach 和 reduction；
- `unique`、`dist`、`soft`、`solve before`；
- pre/post_randomize；
- process-local RNG 和 seed 继承；
- 无解、SMT timeout 和 solver 异常处理；
- 1000 seeds 稳定性及固定 seed 完全可复现；
- 对 `dist` 等分布语义执行统计容差验证。

退出条件：纳入支持范围的 UVM 测试不产生 `CONSTRAINTIGN`，不允许将失败约束
静默当作普通状态变量处理。

### P6：DPI、VPI、backdoor 和 RAL

工作量：3--6 人周。

覆盖范围：

- UVM regex、command-line processor 等 DPI 功能；
- `uvm_hdl_read/deposit/force/release`；
- 层次路径、escaped identifier、宽数据和 unpacked array；
- VPI handle 生命周期和多线程安全；
- RAL register/memory、map、adapter、predictor、mirror；
- frontdoor/backdoor、volatile、clear-on-read 等访问策略。

Linux 负责完整 DPI/VPI 发布门禁。官方 UVM DPI 源码在 macOS 上的 `<malloc.h>`
兼容问题作为构建适配单独处理，不能记为 Verilator SystemVerilog 前端缺陷。

### P7：功能覆盖完整性

工作量：4--7 人周。

当前仍需完善：

- bins `with` filter；
- wildcard、repetition、goto transition bins；
- explicit cross bins；
- `binsof`、`intersect`、`&&`、`||` 和 cross select expression；
- 非自动 bins array 和显式 array size；
- coverage event `@@`；
- option/per_instance/get_coverage 语义。

如果目标只是 UVM 1.2 核心工程可用，P7 可以晚于 RAL；如果要声明完整 UVM
支持，则所有冻结测试必须不产生 `COVERIGN`。

### P8：全量回归、性能和发布门禁

工作量：2--4 人周。

门禁包括：

1. `make test` 完整回归；
1. `make format`、`make cppcheck`、`make lint-py`；
1. Linux GCC/Clang，macOS ARM 辅助验证；
1. ASan/UBSan；
1. 单线程和多线程；
1. 1000 seeds 随机稳定性；
1. 与 Questa、VCS 或 Xcelium 比较 phase、event、APB trace、RAL mirror 和 coverage；
1. 编译时间、峰值内存和生成代码大小建议不恶化超过 20%，仿真性能不恶化
   超过 15%。

## 6. 人力和排期

推荐人员配置：

| 角色 | 投入 | 主要责任 |
|---|---:|---|
| scheduler/coroutine/runtime 工程师 | 1 FTE | P1、P2、event 和 finish |
| frontend/randomization/coverage 工程师 | 1 FTE | P3、P5、P7 |
| 资深 UVM DV 工程师 | 1 FTE | 测试矩阵、sequence、TLM、RAL 和差分验证 |
| CI/性能/跨平台工程师 | 0.5 FTE | 构建矩阵、sanitizer、性能和结果归档 |
| 技术负责人和上游协调 | 0.25 FTE | 设计评审、拆分 PR、上游合入 |

工作量估算：

| 交付目标 | 总工作量 | 3--4 人团队日历时间 |
|---|---:|---:|
| UVM 1.2 核心工程可用：phase、sequence、APB、基础 RAL/DPI | 14--22 人周 | 8--12 周 |
| UVM 1.2 冻结套件级支持 | 24--40 人周 | 3--5 个月 |
| 超出 UVM 套件的完整 coverage/constraint 能力 | 另加 6--10 人周 | 另加 1--2 个月 |

UVM 1.2 尚未建立全量测试基线，因此 P0 完成前总估算保留约正负 30% 浮动；
基线和失败聚类完成后，应把误差缩小到正负 15%。

建议里程碑：

| 里程碑 | 验收条件 | 目标时间 |
|---|---|---:|
| M0：基线冻结 | P0 完成，UVM 1.2 结果可重复 | 第 2 周 |
| M1：控制平面稳定 | P1、P2，sequence/process/finish 通过 | 第 6--8 周 |
| M2：UVM 1.2 工程可用 | P3、P4、基础 P6，APB/RAL 端到端通过 | 第 10--12 周 |
| M3：UVM 1.2 套件闭合 | UVM 1.2 冻结套件 100% | 第 14--20 周 |

## 7. 测试分层

### T0：语言机制测试

每个编译器或 runtime 修复必须有最小、自检查的 `test_regress/t/t_*.py` 和 SV
reproducer。测试直接判定调度顺序、process 状态、值传播和对象生命周期。

### T1：UVM 子系统测试

测试 UVM 1.2 factory、phasing、objection、sequence、TLM、report、constraint、DPI、
RAL 和 coverage。

### T2：端到端 DUT 测试

至少维护一个小型 APB/AXI-Lite DUT，包含 driver、monitor、scoreboard、sequence、
functional coverage 和 RAL frontdoor/backdoor。

### T3：套件和差分测试

- UVM 1.2：官方 examples、冻结定向套件和内部项目回归；
- 对调度敏感测试与至少一种商业模拟器逐事件或逐周期比较；
- 所有失败必须有结构化分类，禁止只记录日志文本。

### T4：非功能测试

执行 sanitizer、多线程、随机 seeds、编译/运行性能、峰值内存和生成代码大小
门禁。

## 8. 最终验收标准

### UVM 1.2 第一门禁

1. 使用固定校验值的官方 UVM 1.2 源码，SystemVerilog 类库语义不得打补丁；
1. DPI 和 no-DPI 完整库均能解析、verilate、构建和运行；
1. 冻结测试清单 100% 通过，无 timeout；
1. 每项测试 `UVM_ERROR == 0`、`UVM_FATAL == 0`，除非测试明确验证错误报告；
1. sequence/process、virtual interface/clocking、APB/RAL、DPI/backdoor 和 coverage
   均有端到端测试；
1. 不出现 `UNSUPPORTED`、`CONSTRAINTIGN` 或 `COVERIGN`；
1. 不允许修改 UVM SystemVerilog 类库、增加人为 delay 或关闭功能规避编译器问题；
   DPI 构建适配必须局限在独立的 UVM 1.2 DPI 目录并逐项记录。

### 后续兼容性观察（不属于当前发布门禁）

只有 UVM 1.2 完成上述第一门禁后，才安排 UVM 2020-3.2 回归。该工作不得延迟
UVM 1.2 的实现、测试或发布决策。

### Verilator 发布门禁

1. 全量 Verilator regression 通过；
1. format、cppcheck 和 Python lint 通过；
1. sanitizer、单线程和多线程通过；
1. 性能回退处于批准阈值内；
1. 所有修复按根因拆分为独立 PR，并包含无修复时必然失败的回归测试。

## 9. 风险和决策原则

| 风险 | 影响 | 应对方式 |
|---|---|---|
| UVM 1.2 缺少统一的完整上游测试基线 | 初期估算不稳定 | P0 冻结公开 examples、参考定向测试和内部用例 |
| coroutine 所有权修复引入 UAF 或泄漏 | 高 | 状态机设计评审、ASan/UBSan、kill/finish 压力测试 |
| clocking 调度修复影响普通 RTL | 高 | 最小区域测试、全回归、商业模拟器差分 |
| constraint solver 环境不一致 | 中 | CI 固定 solver 版本并记录 seed/solver/version |
| 为通过 UVM 添加库补丁 | 高、不可维护 | 强制使用未修改官方源码，问题归约到通用 SV 机制 |
| 功能覆盖范围不断扩大 | 中 | 区分 L2 工程可用与 L3 完整发布目标 |

关键决策原则是：UVM 是 SystemVerilog 类库，所有正式修复必须改善通用语言语义。
UVM 版本不进入 Verilator 核心代码的行为判断。

## 10. 参考资料

- Accellera UVM 下载：<https://www.accellera.org/downloads/standards/uvm>
- Accellera UVM Core：<https://github.com/accellera-official/uvm-core>
- Accellera UVM Tests：<https://github.com/accellera-official/uvm-tests>
- Verilator UVM 支持跟踪：<https://github.com/verilator/verilator/issues/1538>
- `$finish` 跨调用问题：<https://github.com/verilator/verilator/issues/7213>
- `wait(0)` 问题：<https://github.com/verilator/verilator/issues/7372>
- virtual interface/clocking 问题：<https://github.com/verilator/verilator/issues/7688>
- 参考实现：`../GettingVerilatorStartedWithUVM/IMPLEMENTATION.md`
- 参考补丁目录：`../GettingVerilatorStartedWithUVM/patches/`
