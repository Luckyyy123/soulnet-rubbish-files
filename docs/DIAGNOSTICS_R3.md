# r3 诊断日志修复 — BlueSentinelRebuild

2026-10-29，构建 `contract-r3-988bceb7e93f0d58-Release`

DLL SHA256：`eec0ae6011965678d7fa411e620312e6292acd6aaa3ef3a799672ade210192ca`

本轮修复测试人员的诊断记录洪泛与调试输出触发通路，保留 r2 的 CHEATING 多原因显示和14种语言识别。防护判定、包字节处理、封禁策略与复制狗未改。

## 测试人员怎么做

退出游戏后再换本目录 dinput8.dll；使用重写版的测试人员可直接解压本目录新 Release.7z，把其中 DLL 和 Blue Sentinel 文件夹放游戏目录。已有配置保留；重写版、自用版选对应的一份。不要在游戏运行中热替换。

照常玩，结束后仍只交当天一个 TXT：

`DLL目录\Blue Sentinel\Logs\BlueSentinelLog_YYYY-MM-DD.txt`

旧 TXT 不删除，同日追加、换日新建；不同版本和重开会写新的构建标识。三个问题栏仍可不填。不需要 CE、脚本、额外测试工具。

## 这轮修了什么

- 零 extent 的 NO_DELIVERY 轮询只累计诊断次数，不进详细FIFO；这不对未交付的原因作网络判断。
- 普通收包细节按有界键采样：每键每秒最多1条、全局每100ms最多8条；普通记录最多占128/256槽。
- 普通合同解释每键每秒最多1条、全局每秒最多32条；普通最多占192/256槽。DROP、MODIFY、ERROR及实际PEER_FLAG_CHANGED不按普通记录采样。
- 重组调用的累计观察继续保留；普通详细调用每键每秒最多1份、全局每秒最多32份，普通占用含退出预留不超过192/256槽。选中ENTER会为EXIT预留空间；未选调用发生UNWOUND时尝试成对补录。真正容量不足也成对记损失，不制造采样造成的假孤事件。
- 后台文件侧关键收包记录每秒最多16条、普通关注记录最多8条；关键记录有64条重试队列。仍可能在持续高强度事件或文件故障时损失，相关计数如实保留。
- BlueSentinel生产源码及两份实际DLL不再调用/导入 OutputDebugStringA/W。早期提示进入32条固定队列，后台写同一个TXT；文件写入失败只计数并重试，不递归向调试器输出。
- 普通采样省略、采样竞争、真实队列失败和文件侧损失分开记录；日志不会把省略伪装成完整捕获或网络丢包。

## 新日志怎么读

每30秒增加 `BS_DIAGNOSTIC_SAMPLING_V1`：receive/contract按事件计，stream按调用计。字段分别为 observed、omitted、normal_published、priority_published、priority_seen、sampler_busy、journal_failed、reserved。

omitted是生产端有意省略的普通详细记录；sampler_busy/journal_failed是真实观察损失。stream published表示完整保留的一对ENTER/EXIT，尚未退出的选中调用另见既有active统计/保留ENTER。计数为独立原子快照，不能对并发读取强行做瞬时等式。某些计数在极端竞争下可能保守饱和为UINT64_MAX，表示精度不可用，不是实际发生了该次数。

`BS_RECEIVE_DIAGNOSTIC_LOSS_V1` 区分真正队列损失、关键文件记录丢失、普通未保存项、文件写失败和待写关键项；file_routine_omitted包含预算、失败和退避期间未保存的普通项，不能把它一概当作纯主动采样。

`BS_DIAGNOSTIC_FILE_V1` 记录早期诊断队列与文件失败；`BS_PROXY_TRACE_V1` 是已成功落盘的后台提示。极早启动失败、后台始终未进入可写阶段时，内存队列仍可能无法落盘；突然退出也可能遗留最后一批记录。

日志分析器已识别采样与文件损失。回放的complete只表示保留记录内部一致，不能代表全部原生流/封包。旧r1/r2日志继续可读；旧记录损失无法事后恢复。当日32MiB上限与容量尾标记保持。

## 本地验证

两树MSVC x64 Release严格编译；重写版完整CTest 91/91，自用版95/95。包括收包百万洪泛、stream/contract百万洪泛、关键空间与退出预留、未选异常成对补录、真实丢失、并发、LastError、文件失败恢复、采样分析器和正式DLL ABI。

168114项策略检查含20804组冻结差分用例及1280组保护页用例保持通过；复制狗离线兼容检查通过，复制狗DLL未改。原防护规则/判定与CHEATING原因功能保留。

本轮移除了15:54转储确认的诊断输出触发通路，不等同于找到了破坏Windows异常回调引用计数的组件。此前14:12/14:48访问冲突也不能据此宣布修好。尚待真实游戏联机验证；不会把本地PASS称为实机确认。游戏目录中的DLL没有替换。

## 证据与开发

新API为 BsReadDiagnosticSampling，旧事件及报告ABI版本1不变。对应源码根目录执行 `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_framework_regressions.ps1`，默认候选输出在 build\framework_candidate\candidate_runtime\Release，不自动覆盖Release。

修改前源码、旧r2 DLL/压缩包保存在 work\diagnostics_repair_20261029\before_20261029_084045；修改补丁、清单与验证在同级目录。重写版 Release.7z 已同步新DLL、默认配置和说明，不含测试人员日志。
