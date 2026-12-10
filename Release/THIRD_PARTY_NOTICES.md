# 第三方来源与署名

## DS3ConnectionInfo — tremwil

> 当前版本：联机玩家小窗优先显示 48/49 协议样本。缺少协议样本时使用下述 DS3ConnectionInfo 被动往返估算，并以 ≈ 标注。没有新鲜样本时显示 —。

- 作者：**tremwil**
- 项目：https://github.com/tremwil/DS3ConnectionInfo
- 参考提交：`24c71a6a4396d667565990030c5ee3b283c5788b`
- 延迟测量参考：[ETWPingMonitor.cs](https://github.com/tremwil/DS3ConnectionInfo/blob/24c71a6a4396d667565990030c5ee3b283c5788b/DS3ConnectionInfo/ETWPingMonitor.cs)、[Player.cs](https://github.com/tremwil/DS3ConnectionInfo/blob/24c71a6a4396d667565990030c5ee3b283c5788b/DS3ConnectionInfo/Player.cs)。
- 复用说明：[作者在该版本 README 中允许复用部分代码并要求正确署名](https://github.com/tremwil/DS3ConnectionInfo/blob/24c71a6a4396d667565990030c5ee3b283c5788b/README.md#disclaimer)。

联机小窗的被动 RTT 估算使用了 tremwil 的思路：按玩家连接端点和 UDP 长度匹配收发事件，用往返时间估算延迟。C++ 适配见 `src/proxy/panel_latency.cpp` 和 `include/rf/passive_latency.hpp`，估算值以 ≈ 显示。48/49 协议读数单独计算。

全屏无边框的窗口样式与位置切换思路参考 tremwil 的 [DS3Interop.cs](https://github.com/tremwil/DS3ConnectionInfo/blob/24c71a6a4396d667565990030c5ee3b283c5788b/DS3ConnectionInfo/DS3Interop.cs)，本项目独立实现组合键和 DXGI 模式恢复。

玩家列表对本地角色槽位的处理也参考了 DS3ConnectionInfo。上游 README 另向 DS3 Grand Archives Cheat Table 的开发者致谢，感谢他们提供玩家数据指针。

## rf 的实现

联机防护、玩家面板、配置和诊断包含本项目自行编写的代码。参考的第三方机制和资料列于本文。


## 测试协助

veripya、沙发支配者、梅贝尔、sofar。
