<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Ranxi 分支功能／性能审查与改进建议

审查／验收日期：2026-09-08。状态：**YAS-001～005 已修复并完成回归验收；
YAS-006 按原建议保留延期。提交／推送状态以 Git 记录为准。**

最新验收版本的编译器 SHA256：
`0a26ef0efe89ec8a6f6a985852fe1074dfa6a78edfdd1ce7fe4984250963ff61`。
随机组完整重跑 **314 pass／0 fail／1 skip**（macOS 无 numactl，
`random_checkpoint_accept.log`）；AXI4 write_read **233.87 s，130/130 pass**，
读写各 65，UVM_ERROR/UVM_FATAL 均为 0（`axi_checkpoint_run.log`）。
全量 `make test` 已完成，开启 longtests、SystemC 和属性检查：
**7096 pass／0 fail／32 skip，Failed-First 3**，全部 7128 个初始选择项均已结束，
driver 耗时 117:44，整个 make 命令 real 7072.21 s，返回 0。
日志 `full_make_checkpoint.log`。首轮的 3 个问题均已修正并在本轮末尾自动重跑通过。
另有全量启动后新增的 CMake 配置入口（4 种选择情况）单独通过；
补装 GNU Make 4.4.1 后，原先因旧 Make 跳过的 6 项也全部通过
（`csplit_gmake_accept.log`），因此仍未执行的是其余 26 个平台／工具场景。
本轮约 38 分钟时出现 2 个 SystemC/CMake 失败：手工库路径分支丢失了库导出的
C++17 要求。已修正同库元数据传递，两个入口单独复测及全量末尾重跑均通过。
约 91 分钟时另发现 `t_timing_debug2` 参考日志少了 4 条新增空析构入口；
逐行核对其余日志完全一致后，由 harness 重新生成参考输出，相关 5 项复测通过。
此前 `full_make_latest.log` 因结构体对象回调反例在 32 pass／0 fail／2 skip、
Left 7090 时主动中止，不能算通过；下文 234.04 s 是那一阶段的 AXI4 数据。

### 验收范围与跳过清单

本轮新增 13 个测试入口；先跑新增反例、随机组、四态／SVA／类相关组及外部项目，
通过后再跑全量，没有注释或排除失败的功能测试。
静态检查方面，修改文件已使用对应 formatter 处理，`make lint-py` 通过；
`make cppcheck CPPCHECK_JOBS=2` 完成，最新 C++ 改动另做增量检查。
cppcheck 与属性工具并非零诊断，既有报告的复核说明见下文，未增加 suppression。
最后的分发／规范检查为 **53 pass／0 fail／0 skip**（`dist_final_accept.log`），
包含补齐依赖后的属性检查和新增 CMake 配置测试。

| 全量跳过原因 | 场景数 | 处理／限制 |
|---|---:|---|
| GNU Make 低于 4.1 | 6 | 安装 4.4.1 后补跑，6/6 通过 |
| 现有 Clang 驱动排除 | 13 | array_pattern_enum 2、sys_sformat_noopt 2、SystemC timing 4、timing_cmake 2、UVM regex 警告 3；未在本轮强制绕过排除 |
| numactl／glibc 专用功能 | 7 | numactl 2、依赖 GMON_OUT_PREFIX 的 profiling 5；本机为 macOS |
| 未配置 ccache | 1 | ccache 报告工具场景，不是仿真失败 |
| 缺少 lcov／genhtml | 2 | C++ 行覆盖率报告工具场景 |
| 缺少 gdb | 3 | 调试器／回溯场景 |

表中计数包含 vlt/vltmt 场景，合计 32；其中 6 项已补跑通过，余 26 项不能称为已验证。
部分现有 Clang 排除信息提到 Ubuntu，但驱动按 Clang 类型统一跳过，
并不表示本轮已在 macOS 复现了相同编译器缺陷。
根 make 的独立 SystemC 冒烟入口因未向 compiler build 导出 SystemC 而先跳过；
同一 `t_a2_first_sc` 在启用 SystemC 的主回归里实际通过，不属于上述 32 项。

全量命令使用 `make test -j1 DRIVER_FLAGS='-j 4 --quiet --rerun'`，
通过 make 的 `PYTHON3` 变量仅为 driver 设置 SystemC、SDK 和头文件搜索环境，
避免改变已构建 compiler PCH 的配置宏。具体本机路径为：

- Python：`/Users/yachting/develop/chip_toolchains/verilator/.venv/bin/python3`；
- `SYSTEMC=/opt/homebrew/opt/systemc`，`SYSTEMC_LIBDIR=/opt/homebrew/opt/systemc/lib`；
- `SDKROOT=/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk`；
- `CPLUS_INCLUDE_PATH` 依次为 SDK 的 `usr/include/c++/v1`、
  `/Library/Developer/CommandLineTools/usr/lib/clang/16/include`、
  `/opt/homebrew/include`、`/opt/homebrew/opt/systemc/include`。

这些环境设置只解决本机工具配置，不改变 SV 测试输入或预期的功能行为。
AXI4 性能使用重新生成的 `--assert --binary --timing --CFLAGS -O0` 模型，
同一份 UVM 1.2 NO-DPI 源码，seed 1，在其他编译／检查任务结束后单独运行。
Fastfwd 外部源码未修改，正确性及性能限制见下面的实现记录。

### 工作区实现进度（2026-09-08）

以下是审查后的实现记录；后文的 HEAD/原型数据保留为修复前证据。

- YAS-001：已将 XOR 掩码及 raw 坐标 diversity 扩展到 flatten 数组。
  新测试 `t_randomize_array_mask` 用 3 个固定 seed，各进行 512 次随机化，
  检查每位边际计数、跨调用翻转计数和总体计数，已通过。
- YAS-002/003：已修复隐式驱动位宽，普通整网驱动延迟到 scoped 阶段解析；
  常量数组元素选中写仍保留早期路径。非内联 net 端口必须合并实际存储/驱动别名，
  不能只添加符号别名或生成一个默认 strong 的赋值。
  同时阻止旧 tristate 流程重复为 A/B 平面添加隐式 pull 或分别进行强度裁剪。
  `t_fourstate_strength_hierarchy` 的 512 组状态在 Icarus、默认内联和不内联路径通过；
  两种优化设置的 `t_fourstate_pull_width` 及原有 strength 测试通过。
  补充“同一个模块的两个实例共同驱动同一网线”后发现，内联 clone 会保留原驱动 ID，
  使 scoped 收集器把不同实例的 A/B 平面交叉配对。现于 `V3Inline` 复制实例时为
  原 A/B 对统一分配新的 ID；复用最后一个实例不需复制或重新编号，二态路径不受影响。
  同一个层级测试现已增加共享网线、全部 0/1/X/Z 组合及独立逐位 oracle；两种内联设置通过。
- 随上述验证另发现条件优化缺陷：把 `en ? 1 : Z` 改为逻辑 OR 会将选中的 Z 变为 X。
  因而此前 mixed-strength 原型的失败不能全部归因于强度摘要；它同时受这个独立问题影响。
  已限制四条 Boolean conditional 改写的阶段，并补 `t_fourstate_cond_z`。
  四态条件可让两个已知 integral 分支合并出 X，类型传播也须考虑 condition；
  修改函数返回的 A/B 接口后还需失效已有 purity cache。
- 四态扩展组首次为 68/72 通过；4 个失败是本轮发现的交互回归，不是可忽略的旧失败。
  修复数组选中写路径及条件类型传播后，这 4 个及条件新增测试复跑 5/5 通过。
  随后已完成四态组及全量复验，不能仅以当时的分批结果冒充最终全绿。
- YAS-005：注册表封装了 exact-attempt 引用计数；覆盖注册替换和所有 erase 路径。
  只读迭代器防止调用者绕过索引修改字段；debug 构建逐次用完整扫描核对计数。
  `t_assert_process_registry` 与 debug 版通过，覆盖重复注册、替换、共享/独立 attempt、
  过期引用的四条清理入口、reset 和 state 注销。
  C++14、VM_ASSERT=1、VM_TIMING=0、VM_VPI=0 的当前运行库微基准：
  2k/4k/8k/16k 注销分别为 0.179/0.372/0.915/1.683 ms（单次测量，不作通用倍数承诺）。
  早期未处理重复注册的临时计数原型已被反例否定，未照搬到工作区。
  另校正了 release 测试入口：harness 默认添加 `-DVL_DEBUG=1`，须在驱动中显式
  `-UVL_DEBUG` 才能真正覆盖 16000-attempt 分支；确认运行库亦重新编译后，
  release 与 debug 两个入口均通过（`registry_release_debug_final.log`）。
- YAS-004：新测试 `t_randomize_failed_resize` 在尚未修复的编译器上已复现失败；
  已实现字段级回滚备选方案，保存点在 pre_randomize 之后，不复制整个用户对象。
  保存随机字段、容器形状和 randc 历史，按存储地址／对象身份去重；失败时逆序恢复，
  不恢复 RNG 消耗，不抹去非随机字段的用户副作用，成功后才调用本次 post_randomize。
  覆盖空／非空数组、单独 size 失败、静态字段、基类句柄指向派生类、共享子对象、
  容器遍历及 8 轮 randc 周期中交替成功／失败的测试已通过。
  同时修复了继承约束复用时丢失 size 阶段、第二处 inline size 调用漏生成 resize、
  跨类静态字段注册到错误构造函数、普通随机化与双阶段求解顺序等相关缺陷。
- Fastfwd 新模型曾暴露端口临时变量丢失 A/B 配对的本轮回归；修复后，
  两百万周期输出数 2856675、checksum `fde89ba3ef948b85`、两项 unknown 计数均为 0。
  同为 O3 的二态／四态交替运行，去掉一轮预热后的 7 轮中位数分别为
  2.506730375 s／18.718067625 s，比值 7.4671；每轮都检查上述输出。
  这通过了正确性检查，但没有达到原 5x 门槛。
  后续修正内联驱动身份后再次重建，单次复测 real 19.41 s，输出仍完全符合预期
  （`fastfwd_identity_run.log`）；不将单次测量混入此前的中位数。
  YAS-006 按原建议继续保留为已接受延期的性能专项，没有引入新的推测性 fast-path。
- 扩展随机组中间检查为 313 pass／0 fail／1 skip；skip 是 macOS 缺少 numactl 的
  CPU 绑定基准。选择脚本匹配了 324 个驱动，其中 314 个属于本次 vlt 场景。
  四态／assertion-control 非重叠组为 97 pass／1 个诊断文本差异；更新 golden 时
  新增显式 string 分支条件，以同时覆盖 packed-to-string 与 string 条件的 unsupported。
  `t_constraint_dyn_size_class` 的旧 oracle 在数组为空时仍要求条件约束的结果；
  改为交替构造空／非空数组并条件检查，而不是排除测试。
  随后的随机验收组为 313 pass／0 fail／1 skip，完整 SVA 非重叠组 222 pass／0 fail，
  新增和修改的直接相关入口 13 pass／0 fail。
- AXI4 write_read 的阶段模型实测 real 234.04 s，130/130 transactions 通过，
  其中读写各 65，UVM_ERROR=0、UVM_FATAL=0，低于 270 s 门槛。
  日志 `axi_latest_run.log`；此前 233.51 s 属于较早版本，未沿用其数值验收新代码。
  该阶段编译器 SHA256 为 `b21ff4f9a67732451552bde7c69eb1049a9f1103e854503e8500e2f47adbd71d`。
  Python 静态检查通过；`make cppcheck CPPCHECK_JOBS=2` 已完成，返回 0，
  但包含现有代码的报告，不能仅按命令返回码声称无告警。最新改动另作增量检查。
- 开启 longtests 的全量 `make test` 已启动一次，在 331 pass／0 fail／11 skip、
  **Left 6780** 时主动中止，不能当成完整通过。harness 在收到 SIGINT 后依然返回 0
  并打印 PASSED，验收必须同时确认 Left 为 0。
  中止原因是补充反例发现 YAS-004 的失败短路会漏掉对象数组的 pre 回调；
  基线为 `rc=0,size=2,pres=1,stamp=随机值`，中间版为 `rc=0,size=0,pres=0,stamp=3`，
  两者均不正确。当前修正将直接／数组子对象的 pre 与求解分开，内部子求解不重复
  pre/post，整次成功才发布 post；用户在 pre 内主动 randomize 则仍独立执行。
  新增 `t_randomize_nested_callbacks` 覆盖固定／动态／关联数组、队列、多维数组、
  派生对象回调和 pre 内独立调用，已通过；后续随机组及 AXI4 复测结果见本节。
  回调与失败语义亦对照了 Accellera 原始
  [SystemVerilog 3.1a LRM](https://courses.cs.washington.edu/courses/cse371/references/SystemVerilog_Reference_Manual.pdf)
  12.5.2/12.5.3：pre 先于取值计算；失败保留原随机值且不执行 post。
- 回调修正后的随机组两次均为 314 pass／0 fail／1 skip；后一次日志为
  `random_frozen_accept.log`。后续只增加上述四态内联驱动身份修正，另跑四态相关组，
  不把它算作一次新的随机化算法变更。最终完整 `make test` 结果见本文顶部。
  分发规范组曾为 47 pass／2 fail／3 skip：两个失败分别是检查宏内调用 randomize，
  以及新增中文报告被 ASCII 检查拒绝。前者改为保存返回值再检查；后者只将此文档加入
  现有中文文档白名单。单独复跑均通过，没有排除任何功能测试。
  本机安装 SystemC 3.0.2 后，带正确 lib 路径的 SystemC 冒烟测试通过；
  更新后四态相关组为 80 pass／0 fail（`fourstate_identity_accept.log`）。
  2026-09-08 11:16（Asia/Shanghai）启动的新一轮全量在 driver 环境启用了 SystemC，
  共 7128 个测试项，日志 `full_make_latest.log`，后来因结构体反例中止，未完成。
- 对象嵌在 unpacked struct 中的反例确认了另一处本轮回归：在叶对象类型也被独立
  randomize 的情况下，基线 `rc=1,pres=1`，中间版 `rc=1,pres=0`。
  现用共同类型遍历处理类、数组、结构体及其混合嵌套，供随机类型标记、回调和 checkpoint
  选择使用；同时对整体 rand_mode 进行保护。原来的标记器还会漏掉仅出现在结构体中的类。
  生成 foreach 的索引需跨递归调用唯一，并在转成循环后将局部声明放到任务作用域。
  扩展后的 `t_randomize_nested_callbacks` 保留分文件编译，覆盖结构体内数组、数组内结构体、
  仅经结构体访问的叶类型，以及整体 `rand_mode(0)`，已通过。
  它还暴露了类头文件中内联 clone/析构访问未完整定义子对象的问题：现将实现移至 `.cpp`，
  保留 embedded-covergroup 的复制后清理逻辑，没有通过合并头文件或删减测试绕开。
- 动态结构体数组的额外 AddressSanitizer 复核：扩容通过，但 512 项缩至 1 项后
  求解失败，回滚中的逐元素快照触发 `container-overflow`（`aggregate_shrink_run.log`）。
  原因是外围容器已保存，又保存了其结构体元素和内部数组，后者引用的存储可能被 resize
  销毁。修正为存储快照只取外围 aggregate；递归仅为句柄所指对象保存独立字段，
  对象仍通过持有引用保持存活。扩展 `t_randomize_failed_resize_nested` 检查 512→1
  失败、512→1024 失败和随后缩容成功，逐项核对内容、对象身份与 pre/post 副作用。
  修正后的 ASan 日志为 `aggregate_shrink_fixed2_run.log`；正式直接测试 2/2 通过，
  `checkpoint_opt_direct.log`。修正前扩展后的正式测试亦失败（无需 ASan），
  随机组为 313 pass／1 fail／1 skip，不能当作验收；最新重跑结果见本文顶部。
- 类／covergroup 非重叠扩展组 256 pass／0 fail（`class_nonoverlap_accept.log`）；
  分发检查 49 pass／0 fail／3 skip。补装 libclang 18.1.1 并从实际 make dry-run
  生成 compilation database 后，发现这 3 个属性检查还有 SDK 搜索路径及过期
  `-fcoroutines-ts` 的环境／入口问题，甚至会把解析失败误当成 unsafe 计数为 0。
  运行库入口改用 C++20，两个成功路径入口均增加解析失败检查；配置 macOS SDK、
  Clang 内建头文件、Homebrew 和 SystemC include 搜索路径后，3/3 实际通过
  （`attributes_sdk_accept.log`）。未修改 negative golden，没有增加跳过条件。
  仍保留原测试的 unsafe-function 计数判定：现有 coverage/trace/AST 的
  declaration-definition annotation 差异另有打印，不等同于发现 unsafe 调用，
  本轮没有藉机更改这些原有声明，也不声称属性工具零诊断。
- 全量新启用 SystemC 3.0.2 后，`t_flag_make_cmake_sc` 在 vlt/vltmt 两个场景失败：
  `_verilator_find_systemc` 的手工库路径分支只传递库文件，不保留官方导出目标的
  `cxx_std_17` 要求。这是额外发现的原有 CMake 集成问题，不归因于本轮编译器改动。
  修正查询所选库旁的 package，并逐个检查 imported configuration 的真实库路径，
  只有全部已提供的库路径都与显式选择相同才链接导出目标；不匹配或无元数据时保留
  原来的手工选择，防止 Debug/Release 切换后偷偷改用另一份库。
  新增 `t_cmake_systemc_import` 配置测试覆盖匹配、不同库、多配置及 legacy 四种路径；
  实际 SystemC 3.0.2 的 vlt/vltmt 入口复测 2/2 通过
  （`cmake_systemc_sameenv.log`）。不对测试硬编码 C++17，也不提高普通二态运行库的
  C++14 最低要求。复跑时保持相同 SDK 搜索环境，避免已有 CMake 缓存中的
  implicit include 路径与实际环境不一致。
  多配置反例在初版修正上失败（`cmake_multiconfig_before.log`），加强选择保护后，
  配置测试及实际 vlt/vltmt 入口再次通过（`cmake_multiconfig_accept.log`）。
- `t_timing_debug2` 的全量首轮差异来自前述析构实现移出头文件：现在会记录
  ForkDelayClass、ForkClass、AssignDelayClass、ClkClass 的空析构入口。
  将线程／序号及哈希按 harness 规则归一化后，去除这 4 条新增入口，其余 1708 行
  与原参考逐行相同，没有删除、移动任何原来的调度记录。使用
  `HARNESS_UPDATE_GOLDEN=1` 重新生成 `.out`，git diff 仅为新增 4 行；没有放宽
  驱动的全日志比较。`t_timing_debug1/2` 与 `t_timing_class` 共 5 个场景复测通过
  （`timing_debug_accept.log`），随后全量的自动重跑也通过。

静态检查报告复核（没有新增 suppression）：既有 `VlNBACommitQueue::Entry` 模板
特化被误认为 ODR 冲突；`fdNew` 的文件句柄转交 context 持有；RNG state 大小有
static_assert 约束；`VL_RESTORER` 恢复局部指针；`v3fatalSrc` 为不返回路径。
`V3Param` 的 map 迭代器使用受 `it != end` 保护，`V3DfgBreakCycles` 的非空项由
此前位集合与追加循环保证；`std::string[size()]` 的读取亦是合法的终止字符访问。
这些是逐条源码判断，不是删除报告或把全套 cppcheck 宣称为零告警。

以上保留了修复过程中的反例、失败和阶段结果；最终状态以顶部验收汇总为准。
只有在全量及补充检查结束后才提交、推送，不以中止的回归或局部通过替代验收。

## 1. 范围与结论

- 分叉点：`3dbfa7708f15c5840230bb9176d60a235be4d4d3`。
- 审查 HEAD：`d8643374e705d120d2f329d15423c65c126bcd26`。
- 分叉后 51 个提交，作者均为 Ranxi；共 853 个文件、150638 行新增、2647 行删除。
  其中 `src/` 与 `include/` 涉及 95 个文件、32898 行新增、1591 行删除。
- 本轮确认 **5 项可复现问题**，另列 **1 项已有测量记录的性能遗留问题**。
- 分支实现并非“全是取巧”：例如标量 XOR 坐标变换本身是保持解集的双射；
  但数组遗漏这一处理、驱动强度在合并中丢失、失败路径缺少事务式提交，均有具体问题。
- **不能据本轮审查宣称所有修改均已验证无缺陷。** 初始审查是按风险选取路径的源码审查、
  最小复现和局部实验，不是 853 个文件的逐行完备证明；后续实现与回归进度见首节。

| ID | 优先级 | 问题 | 证据 | 状态 |
|---|---|---|---|---|
| YAS-001 | P1 | constrained unpacked array 随机值严重偏向 0 | 3 seeds，packed 对照及修正原型 | Fixed |
| YAS-002 | P1 | 跨层级多驱动合并丢失 strength，产生错误 X | Icarus 对照；同强度元数据原型 | Fixed |
| YAS-003 | P1 | 多位隐式驱动／pull 阵列位宽错误 | 默认编译 ICE；关闭 DFG 后静默错值；原型修正 | Fixed |
| YAS-004 | P1 | 随机化失败仍改变动态数组 | 普通调用和 inline 调用均复现 | Fixed |
| YAS-005 | P2 | SVA attempt 注销反复扫描全局表，最坏平方级 | 当前运行库微基准与索引原型对照 | Fixed |
| YAS-006 | P2 | Fastfwd 四态 known-value 路径超出原性能门槛 | 既有仓库测量及本轮交替复测，见首节 | Open／已接受延期 |

P1 表示优先解决的功能／验证质量问题；P2 表示需要处理的扩展性或性能问题。

### 实验环境与可追溯性

本机 macOS/Darwin 24.3.0、arm64，Z3 5.1.0。使用工作区编译器及工作区运行库；
执行了增量 `make -C src -j4 opt`，版本为
`Verilator 5.051 devel rev v5.050-288-gd8643374e`。
原来二进制显示前一提交加 `(mod)`；增量构建更新版本后重现了四态问题，
并再次通过 10 个相关回归。未用系统安装版本冒充本分支。

本轮临时复现、日志及原型统一位于 `/private/tmp/yas-audit.pqcyeR`，
未更改外部 RTL/UVM 项目；初始审查阶段未更改 `src/` 或 `include/`，后续实现见首节。
临时路径不是长期测试入口；关键复现与原型思路保留在本文中。

## 2. YAS-001：数组随机化有明显统计偏置

### 位置和原因

[include/verilated_random.cpp](../include/verilated_random.cpp)：

- 690–718：`prepareScalarMasks()` 在 713 行跳过全部数组；
- 764–801：flatten 后的数组元素仅声明成 `__Vflat*`，没有随机坐标变换；
- 435–473、957–1007：有限个、有限 fan-in 的 hash/diversity 轮次不能代替所有自由位的随机化。

相关 Ranxi 提交：`a70be274f`。这是当前改动路径中的缺陷；本轮没有构建分叉点
进行统计 A/B，因此不声称上游旧求解策略绝无偏置。

### 最小复现

保存为 `diversity.sv`：

```systemverilog
class C;
  rand bit a[128];
  constraint c { foreach (a[i]) a[i] inside {0, 1}; }
endclass
module t;
  C c;
  int minones=128, maxones=0, count, total;
  initial begin
    c=new;
    repeat (1000) begin
      if (!c.randomize()) $fatal(1, "randomize failed");
      count=0;
      foreach (c.a[i]) count+=int'(c.a[i]);
      if (count<minones) minones=count;
      if (count>maxones) maxones=count;
      total+=count;
    end
    $display("min=%0d max=%0d total=%0d", minones, maxones, total);
    $finish;
  end
endmodule
```

构建及运行：

```sh
# 从仓库根目录执行，AUDIT_DIR 指向存放复现源码的目录。
export VERILATOR_ROOT="$PWD"
./bin/verilator --binary --timing -Wno-fatal --top-module t \
  --Mdir "$AUDIT_DIR/diversity_obj" "$AUDIT_DIR/diversity.sv"
"$AUDIT_DIR/diversity_obj/Vt" +verilator+seed+1
```

| Seed | HEAD：每次 1 的个数 min/max | HEAD：平均个数 | packed 对照：平均个数 | 最终数组掩码原型：平均个数 |
|---:|---:|---:|---:|---:|
| 1 | 9 / 19 | 15.748 | 64.087 | 63.893 |
| 2 | 10 / 19 | 15.806 | 64.242 | 64.174 |
| 3 | 10 / 19 | 15.740 | 63.775 | 64.398 |

对照用 `rand bit [127:0] a`，约束为
`a inside {[128'b0:128'hffffffffffffffffffffffffffffffff]}`，
以 `$countones(a)` 统计，也各调用 1000 次。

这不是违反显式约束：每次求出的值都合法。问题是大量自由 bit 没有得到合理随机探索。
当前样本集中在远低于自由独立 bit 的典型计数区间，能让 UVM 回归“满足约束但覆盖不足”。
有限 seed 实验不证明某个合法组合永远不可达，也不要求不同模拟器逐笔产生相同随机数。

### 推荐方案和证明实验

推荐把标量的双射编码推广到 **可枚举、已 flatten 的数组元素**：

```text
element_i = raw_i XOR mask_i
constraint(element_i) -> constraint(raw_i XOR mask_i)
get-value(element_i)   -> 实际写回值
diversity 的位提取     -> 从 raw_i 提取，与标量保持一致
```

每个 mask 独立生成。固定 mask 时该变换可逆，因此不改变 SAT/UNSAT 或合法解集，
也不需要为“还原 XOR”额外增加 check-sat。但这不等于对任意相关约束证明了均匀抽样。

原型在临时副本中修改 `prepareScalarMasks()`、`emitDeclares()` 和
`emitRandomExtract()`，只替换生成模型链接的随机化运行库，不改 SV 激励。

- 只加数组 mask、却继续在还原值上做 diversity，平均值仍为 64.939／65.179／65.478。
  因而没有把第一版原型当成完成。
- 同时将数组 diversity 位提取改到 raw 坐标后，结果为上表最后一列；
  min/max 分别为 48/84、48/81、42/83。
- 同一运行中的 packed 对照输出逐 seed 保持不变。
- 将最终原型重新链接到 6 个现有测试，均退出 0 并打印 `All Finished`：
  `t_randomize_queue_constraints`、`t_constraint_solve_before_array`、
  `t_constraint_randc_solve_before`、`t_randomize_soft_relaxation`、
  `t_randomize_queue_wide`、`t_randomize_solve_before_foreach`。
  这是局部原型执行验证，不是原型的全套回归。

取舍：增加 RNG 和 SMT 文本开销，原型没有增加求解轮次；不应改回无界逐 bit 试探。
为避免优化选项不同误导性能比较，另将 baseline 和最终原型的随机化运行库都用
`-O3` 编译，保持其余 model 对象相同，按 seed 1/2/3 交替执行。
每次 workload 包括 1000 次 unpacked 与 1000 次 packed randomize：

| Seed | HEAD 运行库 | 最终原型 |
|---:|---:|---:|
| 1 | 10.634 s | 11.146 s |
| 2 | 10.451 s | 11.109 s |
| 3 | 10.133 s | 11.386 s |
| 中位数 | 10.451 s | 11.146 s（约 +6.7%） |

这只是包含求解器通信的局部 workload，3 次样本不足以建立通用性能结论。
非 flatten 数组仍需独立设计。正式合入前还需验证单 bit 边际分布、跨调用相关性、
`dist` 权重、动态 resize、rand_mode、关联数组以及 AXI4 AVIP 的性能。
**本实验没有证明 AXI4 write_read_test 仍小于 270 秒。**

## 3. YAS-002：跨层级合并丢失驱动强度

### 位置和复现

[src/V3Fourstate.cpp](../src/V3Fourstate.cpp) 1063–1071：
非 scoped 阶段创建新的 value/XZ resolver，只保留 driver ID/plane，没有保留 strength。
[src/V3AstNodeStmt.h](../src/V3AstNodeStmt.h) 52–53 的 strength 默认值是 STRONG。
相关路径来自 `f2ae367c5`，最新 `d8643374e` 扩展了 strength 支持。

```systemverilog
module child(output wire a);
  assign (weak0, weak1) a=1'b0;
  assign (weak0, weak1) a=1'b0;
endmodule
module t;
  wire a;
  child c(a);
  assign (strong0, strong1) a=1'b1;
  initial begin #1; $display("a=%b", a); $finish; end
endmodule
```

用 `--binary --timing --fourstate -Wno-fatal` 构建，HEAD 输出 `a=x`。
Icarus `iverilog -g2012 -s t` 加 `vvp` 输出 `a=1`。
weak 0 不应压过 strong 1；这个例子是常量驱动，不存在测试平台读写竞态。

### 推荐方案和证明实验

局部证明：对于所有驱动的 0/1 strength 都相同的子网，把共同 strength 写到
新 resolver 的两个平面。临时编译器原型将此例结果从 X 修正为 1，
现有 `t_fourstate_strength` 也执行通过。

**但不建议只靠这个补丁就宣布跨层级 strength 完整支持。**
混合 strength 的子网可能随驱动值、使能和 X/Z 状态改变有效强度；
一个合并后的 A/B 值加固定 strength 不足以表示所有情况。

也做了反证实验：子模块改成一个固定 weak 0 驱动，加一个
`assign (supply0,supply1) a = en ? 1'b1 : 1'bz`，顶层仍为 strong 1。
Icarus 在 en=0、en=1 时均输出 1；上述仅补同强度元数据的原型仍输出 X、1。
因此“同强度反例变绿”确实不足以证明通用修复，这不是仅凭推测保留的担忧。

推荐的完整方向：

1. 优先保留各个原始驱动，等层级连接和别名归一后，在最终连接网络上统一 resolve。
   每个 RHS 仍独立计算一次，保留当前 driver materialization 的生命周期保证。
1. 若必须提前局部 resolve，则传递精确的强度摘要，不能只传 A/B。
   摘要需要表达可能/保证的 0、1 强度及全 Z，而不只是一个“最大 strength”。

第一种语义更直接，但要核查 inlining、part-select、多层端口、调度与代码体积；
第二种可压缩大型网络，却明显增加运行时元数据和 X 强度区间的验证负担。
建议首先选第一种，不因某个项目的 ID／信号名进行特殊处理。

合入门槛：平坦／分层等价测试；2/3/多驱动；同／不同强度；enable 切换；
X/Z；多位切片；强制不 inline；多层层级；现有 resolver 性能基准。

## 4. YAS-003：隐式驱动和 pull 阵列使用了 1-bit 常量

### 位置和复现

[src/V3Fourstate.cpp](../src/V3Fourstate.cpp) 1395–1411、4178–4200，
由 `d8643374e` 新增。进入该 pass 时主位宽处理已完成；
后建的 `BitTrue/BitFalse` 没有扩展到目标宽度。

```systemverilog
module t;
  tri1 [3:0] a;
  supply1 [3:0] b;
  initial begin #1; $display("a=%b b=%b", a,b); $finish; end
endmodule
```

| 配置 | 当前 HEAD 结果 | 预期 |
|---|---|---|
| `--fourstate`，默认优化 | `V3DfgSynthesize.cpp:552: Mismatched width reached DFG` | 编译成功 |
| 再加 `-fno-dfg` | `a=0001 b=xxx1` | `a=1111 b=1111` |
| Icarus 对照 | `a=1111 b=1111` | 同左 |

在这个 module 中再添加：

```systemverilog
wire [3:0] c;
pullup p[3:0](c);
```

并打印 c，默认优化也出现同一 ICE。这里使用的是合法的 **primitive array**；
不是最初试探中 Icarus 也拒绝的单个 scalar pull 驱动整个 vector 的写法。

### 推荐方案和证明实验

复用本文件 `createZeroOrOnesp(targetp, driveOne)`，按 LHS 的确切宽度生成
全 0／全 1 常量。不能仅把 `1'b1` 零扩展成 4'b0001，也不能通过关闭 DFG 掩盖问题。

临时编译器只重编译替代的 `V3Fourstate` 对象，再链接原来的其他 compiler 对象。
修正后：

- 隐式 `tri1/supply1` 例输出 `a=1111 b=1111`；
- pull 阵列例输出 `a=1111 b=1111 c=1111`；
- 原 `t_fourstate_strength` 执行通过。

这是范围较小、直接修复 AST 位宽不变量的方案，优先级高于扩大优化白名单。
还需补 1/4/33/65/257-bit、tri0/tri1/supply0/supply1、pullup/pulldown、
非零下标及与显式驱动共存的回归，检查默认优化与关闭 DFG 结果一致。

## 5. YAS-004：失败的 randomize 改变了调用者数组

### 位置和复现

新增 inline 两阶段路径：
[src/V3Randomize.cpp](../src/V3Randomize.cpp) 6565–6604，
相关 Ranxi 提交 `a4b4bf9c9`、`18f85b2ba`。

```systemverilog
class C;
  rand bit [7:0] a[];
endclass
module t;
  C c;
  int r;
  initial begin
    c=new;
    $display("before size=%0d", c.a.size());
    r=c.randomize() with {
      a.size()==2;
      foreach (a[i]) { a[i]==0; a[i]==1; }
    };
    $display("after r=%0d size=%0d", r,c.a.size());
    $finish;
  end
endmodule
```

无需四态选项。实际输出：

```text
before size=0
%Warning-UNSATCONSTR: ...
after r=0 size=2
```

预期：返回 0，数组仍为空。这里没有 pre_randomize 用户代码造成的副作用。
失败后保留随机变量原值的语义可参照 IEEE 1800 的随机化方法行为章节；
公开的 [Accellera 随机约束提案 §13.2 Notes](https://www.accellera.org/images/eda/sv-ec/att-0248/01-Random-Constraints_Proposal.pdf)
也明确记录了该要求（这是历史提案来源，不冒充现行标准全文）。

把同样约束放入 class 内，直接 `c.randomize()`，也复现相同结果。
**归因要区分**：普通调用的两阶段 resize 路径在分叉点就已存在；
本分支 inline 扩展复制了这一缺少 rollback 的模式。
不能把整个问题都算成 Ranxi 新引入，也不能因为部分沿袭上游就忽略当前缺陷。

### 推荐方案与取舍

推荐：让求解结果写入暂存的事务状态，size 阶段、resize、元素阶段和嵌套对象求解
全部成功后，一次提交调用者状态；post_randomize 只在成功后执行。
保留现有 size 优先语义，不把问题误修成“同时求解所有 size 和元素”。

短期备选是失败回滚，但需要精确覆盖 rand 标量、动态数组／queue、静态 rand 成员、
嵌套对象、alias 和 randc 历史；不应回滚用户 pre_randomize 的非随机副作用。
逐次深拷贝整个 UVM 对象树容易引入明显性能和别名语义问题，不推荐。

本轮已证明“第一阶段提交 resize、第二阶段失败”是可观测故障；
**没有实现覆盖上述所有对象语义的事务原型**。
单纯在测试平台备份和恢复 a，只会掩盖编译器问题，不作为修复证据。

合入门槛：UNSAT 前后所有 rand 数据和容器长度不变；SAT 正常提交；
验证 scalar/container 混合、继承、rand_mode、inline、嵌套对象、
pre/post_randomize 调用与 randc 行为。可在仅需多阶段路径启用暂存，
不增加普通单阶段 SAT 路径的全对象拷贝成本。

## 6. YAS-005：SVA attempt 清理的平方级扫描

### 位置和原因

[include/verilated.cpp](../include/verilated.cpp) 3856–3883，
尤其 3871–3876；来自 `f2ae367c5`。

每注销一个 exact attempt 进程，就扫描整个 `m_assertProcesses`，
寻找相同 state/startTime 的其他进程。当 N 个不同起始时间的 attempt
依次完成时，仅清理就可检查 N(N-1)/2 个表项，而且持有全局 mutex。
没有注册任何 VPI callback 也会走这个路径。

### 实测与证明实验

微基准直接调用当前运行库：同一 assertion state 注册 N 个 VlProcess，
每个 startTime 不同，然后计时逐个 unregister。编译参数为
`-O3 -std=c++14 -DVL_TIME_CONTEXT -DVM_ASSERT=1 -DVM_TIMING=0 -DVM_VPI=0`，
链接 `verilated.cpp`、`verilated_threads.cpp`。
两版本使用同一个 harness；原型仅改变 registry 实现。

| N | HEAD 三次清理范围 | 引用计数索引原型，一次样本 |
|---:|---:|---:|
| 2000 | 4.472–8.544 ms | 0.233 ms |
| 4000 | 26.457–34.268 ms | 0.497 ms |
| 8000 | 119.729–175.749 ms | 1.311 ms |
| 16000 | 522.312–698.379 ms | 2.133 ms |

代码复杂度与实测扩展趋势一致。
**这些是清理函数微基准，不是完整 SVA 仿真的加速倍数。**
不是所有 assertion 都使用 process-backed 路径；不能据此声称所有 SVA 都慢几百倍。

### 推荐修改

增加按 `(assertion state, attempt identity)` 索引的活跃子进程计数／集合，
注销时直接减计数，到 0 再完成 attempt；需要列举子进程的 kill 操作也使用该索引。
有序 map 可达 O(log N)，hash 索引平均 O(1)，不再线性扫描无关 assertions。

本轮隔离原型在 imp 数据中增加：

```cpp
std::map<std::pair<VlAssertionState*, QData>, size_t> m_auditAttemptRefs;
```

register 增计数；unregister 查对应项、减计数并在 0 时 erase。
这证明当前 identity 语义下，常规 attach/detach 不需要全表扫描。

微基准核心代码如下，保留完整计时方法以便再次对照：

```cpp
#include "verilated.h"
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>
int main() {
  VerilatedContext context;
  VlAssertionState state;
  context.assertionStateRegister(&state, 1, 1); // concurrent, assert
  for (int n : {2000, 4000, 8000, 16000}) {
    std::vector<VlProcessRef> processes;
    processes.reserve(n);
    for (int i=0; i<n; ++i) {
      processes.emplace_back(std::make_shared<VlProcess>());
      context.time(i);
      VlAssertionAttempt attempt=state.assertAttempt();
      context.assertProcessRegister(1, 1, &state, &attempt, processes.back());
    }
    auto start=std::chrono::steady_clock::now();
    for (const auto& process : processes)
      context.assertProcessUnregister(process.get());
    auto finish=std::chrono::steady_clock::now();
    std::printf("n=%d unregister_ms=%.3f\n", n,
      std::chrono::duration<double, std::milli>(finish-start).count());
  }
}
```

**原型仅覆盖普通 register/unregister，不可直接合入。**
正式实现必须把重复注册、弱引用过期清理、kill/reset、父子进程取消、
model 销毁等所有增删入口集中管理，并验证相同 startTime 的多分支行为。
计数辅助索引不能偷偷改变现有 VPI attempt 选择语义。

合入门槛：现有 Assertion VPI、disable/kill/reset、EOS strong/weak、嵌套 OR/AND、
deferred assertions 全部相关回归；索引在模型销毁后为空；大 N 扩展性测试；
随后再评估 callback/step 未启用时能否进一步减少无用维护。

## 7. YAS-006：Fastfwd 四态性能遗留项

依据现有 [STATUS.md](../fourstate/plan/STATUS.md) 的 Remaining scope，
known-value B2 相对 B1 约 7.8 倍，超过原 5 倍单 workload 门槛；
现有记录约 19.0–19.6 秒，对应两百万周期 harness。
用户已接受该 checkpoint 的正确性与暂缓性能优化；不把它描述成新发现或新验收失败。

[热点剖析](../fourstate/plan/FASTFWD_HOT_REGION_PROFILE.md) 记录：

- 热 C++ 行数：21843 → 134078；
- 热 C++ 字节：2840280 → 13266639；
- root 变量：1263 → 8314；
- 可执行文件：约 667 KiB → 3.2 MiB。

历史剖析指向生成的组合／时序 A/B 操作展开，而非额外 scheduler 迭代。
本轮没有重跑 Fastfwd，因此这些数值是历史证据，**不是 HEAD 最新跑分**；
更不能与早期不同激励长度的“仿真不到 1 秒”直接比较。

建议保留 A/B 存储表示，先定位表达式共享、临时量生命周期、已知值传播在哪个 pass
被打散；对可证明纯净的区域保留紧凑表达式 DAG。
不要仅凭理论设想更换成动态四态对象，或再做整设计三平面改造。
已被否决的 fast-path 原型及原因见 `fourstate/plan/`，应先利用旧剖析避免重复试错。

任何新 fast-path 都必须有 B-only transition、X/Z 注入、invalid select、NBA 快照、
多驱动与副作用回归，并对同周期数、同输入、同 checksum 的 B1/B2 交替测量。
本轮没有新的 Fastfwd 优化原型，不能宣称已有加速方案达到门槛。

## 8. 已执行检查、排除项与仍未覆盖的范围

### 工作区 HEAD 的相关回归

本轮 15 个不同 driver 全部通过（10 个主组、5 个随机补充组）：

```text
t_fourstate_strength
t_dpi_open_fourstate
t_property_nested_operator
t_property_nested_composite
t_property_nested_range
t_first_match_ranged_consequent
t_timing_initial_edge
t_timing_initial_always
t_timing_events
t_randomize_queue_constraints
t_constraint_solve_before_array
t_constraint_randc_solve_before
t_randomize_soft_relaxation
t_randomize_queue_wide
t_randomize_solve_before_foreach
```

用 `test_regress/` 为 cwd，设置工作区 VERILATOR_ROOT，
通过支持 Python match 语法的 `/opt/homebrew/bin/python3 driver.py --vlt -j 4`
运行指定 `t/t_*.py`。未修改测试列表或 golden。
最初一次直接从根目录调用 driver、一次选到旧 Python，均在测试启动前失败，
已修正运行环境后重跑；不将环境错误算成编译器 bug。

原型 6 个随机测试及 1 个 strength 测试的验证与上述 HEAD 回归分开统计，
不混成“修复版全部回归通过”。

### 已排除的可疑点

- 带 rand 容器的 `randomize(null)` 会明确给出 UNSUPPORTED，
  本轮没有证据证明它偷偷随机化数组。
- `assign (highz0,strong1)` 在语法阶段明确报 unsupported；
  不列成“已接受但算错 strength”。
- `--protect-ids --vpi` 本身有 INSECURE 诊断，
  不把组合本来就声明的限制重复包装成新漏洞。
- 单个 scalar pull 连整个 vector 的初始试探被对照工具也拒绝；
  YAS-003 使用 primitive array 和隐式 net driver 的合法复现。

### 覆盖深度与限制

| 区域 | 本轮工作 | 不能从本轮推导的结论 |
|---|---|---|
| Randomize/约束 | flatten/mask/diversity、分阶段提交源码与复现、局部原型 | 所有分布/求解次序/对象别名均正确 |
| SVA | nested/first_match 相关回归、attempt/VPI runtime 清理分析及微基准 | 全部组合 SVA 与多时钟语义完备 |
| 四态 | strength、implicit pull、相关 DPI 路径、隔离 compiler 原型 | strength/tran/MOS/DPI 全边界均已支持 |
| Timing/调度 | region queue、动态 sampling、process 生命周期源码，3 个回归 | 所有 time-0/MT/Reactive/NBA 竞态均已排除 |
| 类型/覆盖率/输出 | 宽度、purity、case、enum bin、trace/VPI 等重点 diff 抽查 | 其余修改逐行审查完成或没有缺陷 |
| 项目性能 | 核对既有 Fastfwd 剖析 | AXI4 \<270 秒或 Fastfwd HEAD 性能已复验 |

## 9. 建议实施顺序

1. YAS-003：位宽不变量修复，小范围独立提交。
1. YAS-002：明确全网络 driver 保留策略，避免只修同强度示例。
1. YAS-004：随机化事务式提交，补失败路径测试。
1. YAS-001：数组 raw 坐标及分布回归；与 AXI4 性能一起验收。
1. YAS-005：集中管理 attempt 索引，验证生命周期后再合入。
1. YAS-006：按已接受优先级继续保留为性能专项。

每项先跑强相关回归和新增反例，再跑随机相关大组、外部项目与性能基准；
上述检查通过后再做全量回归。**不注释掉失败测试来获得通过结果。**

## 10. 本轮证明实验文件索引

目录为 `/private/tmp/yas-audit.pqcyeR`，约 39 MiB，保留供复核，没有混入仓库实现。
它是临时实验材料，系统清理临时目录后应按本文复现，不作为长期回归依赖。

| 文件 | 用途 |
|---|---|
| `diversity.sv`、`verilated_random_mask.cpp` | 数组分布及最终 raw 坐标原型 |
| `random_compare.log` | 同优化选项的原版／原型交替测量 |
| `hierarchy.sv`、`hierarchy_mixed.sv` | 同强度复现及混合强度反证 |
| `implicit.sv`、`vectors.sv` | 隐式驱动与 pull 阵列复现 |
| `V3Fourstate_proof.cpp`、`verilator_bin_proof` | 位宽及同强度元数据的局部 compiler 原型 |
| `failed_inline.sv`、`failed_randomize.sv` | 随机化失败后的状态污染 |
| `assert_registry.cpp`、`verilated_registry.cpp`、`verilated_imp.h` | attempt 注销微基准及普通 attach/detach 索引原型 |
| `focused_head.log`、`random_focus.log` | HEAD 的 10+5 个相关回归记录 |

本节及上面的原型文件索引记录最初的审查阶段；当时仅做审查、建议与证明实验，
没有将原型自动并入生产代码。随后用户明确要求实施修复并在全部测试通过后提交／推送；
实施状态和验收结果以本文顶部的工作区记录为准。
