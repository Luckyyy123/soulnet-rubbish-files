# rf（垃圾软件）

《黑暗之魂 3》Windows x64 联机防护模组。

## 安装

退出游戏。将 [Release](Release/) 中的 `dinput8.dll` 和 `垃圾软件` 文件夹复制到 `DarkSoulsIII.exe` 所在的 `Game` 目录。已有同名 DLL 时先备份。

## INI 配置

编辑 `Game/垃圾软件/垃圾文件.ini`。完整键值见[默认配置](resources/垃圾文件.ini)。

| 配置 | 用途 |
| --- | --- |
| `[DISPLAY] DisplayHealth` | `0` 隐藏联机面板 |
| `[DISPLAY] PlayerPanelCorner` | `1–4` 对应左上、右上、左下、右下 |
| `[DISPLAY] StreamerMode` | `1` 隐藏玩家身份 |
| `[MOD] BorderlessHotkey` | 默认 `Ctrl+5`，`Off` 禁用 |

`F1` 切换顶部横幅，`F2` 切换玩家文字列表。

## 机制

- 在收包和应用消息处理阶段校验数据，拦截已确认非房主发送的 `0x2E` 踢人控制帧。
- 联机面板显示头像、玩家资料和延迟，`≈` 表示估算。防护日志位于 `垃圾软件/Logs/`。

## 致谢

特别感谢 veripya、沙发支配者、梅贝尔和 sofar，谢谢你们陪我一起做了这么多次测试。

联机延迟估算、玩家槽位处理和无边框切换参考了 tremwil 的 [DS3ConnectionInfo](https://github.com/tremwil/DS3ConnectionInfo)。完整来源见[第三方说明](THIRD_PARTY_NOTICES.md)。

本项目有权授权的代码及随附 DLL 中对应部分采用 MIT-0，允许商用、修改和再分发，无须署名；第三方内容遵循各自许可。

[授权](LICENSE) · [第三方来源](THIRD_PARTY_NOTICES.md)
