# 本地覆盖率引导变异测试

这套工具供维护源码的人运行。测试员继续使用已发出的 r1 DLL，正常游玩后交回当天 TXT；他们无需安装或运行本工具。

独立工程在 `tools/fuzz/CMakeLists.txt`，输出只在本树 `work/local_fuzz_candidate/`。它编译真实策略和回放源码为两个 EXE，使用本机 MSVC 的 **libFuzzer 覆盖率引导 + AddressSanitizer**，不需要安装 clang、下载依赖或接入 OSS-Fuzz 服务。主工程 CMake 和测试员 Release 目录不参与构建。

## 运行

在“自用”或“BlueSentinelRebuild”源码根目录执行：

```powershell
cmd /c tools\fuzz\build_local_fuzz.cmd
python tools\fuzz\test_fuzz_tools.py
python tools\fuzz\run_local_fuzz.py --runs 200000 --seconds 20 --seed 20261029
```

默认采用 `D:\VS\VC\Auxiliary\Build\vcvars64.bat` 和该 VS 的 CMake。其他安装位置可用 `BS_FUZZ_VCVARS64`、`BS_FUZZ_CMAKE` 指定。编译器必须实际支持 `/fsanitize=fuzzer /fsanitize=address`；编译失败时应保留失败日志，不能把未插桩的执行称为覆盖率引导测试。新增 C++ 和当前 C++ 策略按 `/W4 /WX` 构建；保留的旧 C 内核采用其原有 `/W3`，同样启用两种插桩。

每轮生成 `work/local_fuzz_candidate/runs/<UTC时间_UUID>/summary.json`、每目标日志、种子来源 SHA256 和独立语料目录。summary 记录真实完成轮数、插桩计数器、覆盖边和特征数、二进制哈希、失败样本、预算状态及两树现有测试员 DLL/压缩包的前后哈希。覆盖数字描述此次进程的执行，不代表所有漏洞已被覆盖。

普通模糊测试只有在退出码及预算正常、插桩计数器存在、实际完成次数大于零、覆盖边或特征数有效时才通过。MSVC若只输出ft，边覆盖值保持不可用，不拿特征数冒充覆盖边。固定样本重放单独检查执行完成记录，不计作新模糊测试轮数。最小化生成的文件仅标为候选，仍须另行重放确认原故障。

## 覆盖对象和不变量

- `rf_policy_fuzzer` 直接调用真实 `InspectDefensePayload`、`TryInspectMessageContract`、NPC 解析器和永久冻结的旧策略。每个输入包含最多 8 次顺序调用，持有独立 bytes、facts、peer；不保留游戏对象或 native 指针。
- 检查返回值及完整自有状态与冻结策略一致、重复调用确定、输入与 facts 不被写入、状态修改局限于已有封禁标志、解释中的状态变化与实际一致，并检查真实解释转换成事件后通过统一 `ValidateContractEventV1`。
- 当前策略目标明确限于已接入消息合同的 `0x31 / 0x3f / 0x40 / 0x46`。事实覆盖缺失、错误位、版本和大小、非法布尔、重复目标和超界目标数量；长度始终不超过实际分配的自有缓冲区。
- `rf_replay_fuzzer` 把同一字节串交给真实合同回放和流式回放，比较一次性 Feed 与 1、7、127 字节分块后的所有报告字段。输入同时变异文件和事件预算，检查停止与 EOF 的分块不变性。

初始语料由当前 `tests/contract_cases/*.case` 的 7 个良性、截断、缺事实样例转换；另有本版本诊断记录、缺事件/丢失/伪名称/容量标记/未知版本/超长行，以及数量边界、NPC 变长字段、地图分支和有状态重复调用。固定回归样例数量不计入新的模糊测试轮数。

这些 EXE 不加载生产 DLL，不连接游戏、不发网络消息，也不执行 CT。通过仅证明本轮自有值输入的离线不变量和 ASan 检查；不证明在线兼容性、原版全部等价、对象寿命或未接入收包路径已经解决。

## 预算与复现

单输入最多 65,536 字节；策略最多 8 个操作；每目标最多 200,000 次、45 秒引擎时间、55 秒进程墙钟时间。单次输入超时 2 秒，libFuzzer RSS 上限 1 GiB，单笔分配上限 128 MiB，每目标日志硬截断在 4 MiB。

每轮目录另由 100 ms 监视器检查 4,096 个文件和 64 MiB 总量，超限立即终止并标失败。监视是进程级熔断，检查间隔内可能有少量超出，不是磁盘配额。所有输出必须留在本源码树的 `work/`，程序拒绝向测试员 Release 写入。

发现不变量或 ASan 失败时，libFuzzer 把原始最小化前样本保存到对应 `policy_artifacts/` 或 `replay_artifacts/`。先保留整轮目录，再用实际失败目标复现或最小化：

```powershell
python tools\fuzz\run_local_fuzz.py --target policy --replay <失败样本绝对路径>
python tools\fuzz\run_local_fuzz.py --target policy --minimize <失败样本绝对路径> --seconds 20
```

回放目标替换为 `--target replay`。失败回放返回非零是预期；最小化结果在新一轮 `<目标>_artifacts/minimized.bin`，原始文件保持原样。记录 seed、EXE 哈希和完整原始样本；语料进化可能受运行顺序影响，仅有 seed 不能替代失败文件。

策略失败文件采用 `BSF1` 自有测试封装：4 字节 magic、操作数减一、32 位初始 flags；每操作由 10 字节事实/角色/目标/长度/peer 标头及有界 payload 组成。它只用于这个内存测试入口，不是游戏网络格式。回放失败文件就是原始文本/字节输入。
