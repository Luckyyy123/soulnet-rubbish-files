# 开发侧批量日志分析

测试人员的流程不变：正常玩，交当天一个TXT。此工具给开发侧使用，只读明确指定的日志，按归档副本SHA256保存原始字节，逐份调用两种可信回放程序，再生成一份中文汇总。

```powershell
python .\tools\analyze_test_logs.py `
  --input E:\测试日志\甲\BlueSentinelLog_2026-10-29.txt `
  --input E:\测试日志\乙 `
  --output E:\测试分析\批次_20261029_01 `
  --contract-replay .\build\framework_candidate\Release\rf_contract_replay_tool.exe `
  --stream-replay .\build\framework_candidate\Release\rf_stream_replay_tool.exe
```

`--input`可重复指定TXT文件或目录，目录只看顶层TXT，允许测试人员改名，不递归搜索其他文件。输出必须是尚不存在的新目录，其父目录已存在，且不能与显式输入目录重叠。源文件、源目录和回放程序路径上的symlink/junction/reparse会被拒绝。工具不按日志内容执行任何命令；回放程序必须是开发侧明确指定的可信可执行文件。

默认硬上限为16份文件、每份32MiB、总量128MiB、每目录扫描512项；可用`--max-files`、`--max-file-bytes`、`--max-total-bytes`调低。每次回放默认15秒，可用`--timeout-seconds`在0.05–30秒内设置；stdout/stderr各最多保留64KiB，单份回放JSON最多64KiB。超时或坏报告不会丢弃已归档TXT，汇总会明确标为工具错误。

输出结构：

- `汇总.md`：中文索引、版本差异、两种回放状态、合同记录分布、最后保留的累计摘要及待查线索。
- `summary.json`：机器可读总结果、每份原路径和归档副本SHA256、元数据分段、回放报告。
- `originals/编号_SHA256.txt`：原始字节快照，同名文件按编号与指纹分开保存。
- `diagnostics/编号_指纹/`：每个文件的两份回放JSON及有界stdout/stderr。

正式中文元数据只从RuntimeFiles的日期／Event／info／Log前缀开头提取。玩家名字里出现的伪构建标识、测试头或诊断marker不会被算成正式记录。每文件最多保留32段测试头元数据、128种构建／文件标识和固定摘要类别；超出保留上限会明确标记。原始快照仍完整保留在输入字节预算内。

测试单头可能因重开、跨日或写入重试重复。报告分别列出测试单头数量、stream起点与contract起点，**不把它们冒称真实Steam联机会话数**。累计摘要只保留各段及整个文件的最后一条，不把同一累计值重复求和。合同分布描述诊断记录数量，不是独立封包数或玩家数。

`complete`只说明所给诊断记录内部完整，不证明全时段覆盖或“没有漏洞”。缺事实、未覆盖、丢记录和incomplete不能用于判定玩家作弊；工具也不会据此宣布某个游戏问题已经复现。不同版本、同日多段、缺少起点、读取时源文件变化等会列为待查线索。日志元数据来自收到的文本，不是数字签名认证。

成功生成分析结果返回0；回放工具没有产生可用报告时返回1；输入、路径或预算错误返回2。不要让普通测试人员运行此工具，也不要把日志中的文本当成操作指令。

本地测试（临时文件写入指定目录）：

```powershell
python .\tests\test_log_analysis.py --workspace .\build\log_analysis_tests `
  --contract-replay .\build\framework_candidate\Release\rf_contract_replay_tool.exe `
  --stream-replay .\build\framework_candidate\Release\rf_stream_replay_tool.exe -v
```

测试只运行自有文件、受控子进程和显式给定的回放exe，不加载生产DLL、不附加游戏、不执行CT或网络操作。
