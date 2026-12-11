# 偏移清单（OFFSETS）

> 生成时间：2026-12-11 10:05　适用：rf 1.0.06 / BS 1.0.06（本次已核验主源码及本机游戏 EXE）

> 位置一律写 `文件:行号`，行号以 `垃圾软件主源码` 为准（`自用`/`他人用` 同源，行号略有偏移）。

> 游戏更新后，按第 **8** 节顺序走一遍。



| 常量 | 当前值 | 位置 | 说明 |
|---|---|---|---|
| `GameStamp`（PE 时间戳） | `0x639c4ddd` | `include/rf/volkov_patch_specs.hpp:7` | DarkSoulsIII.exe 的 TimeDateStamp，2022-12-16 构建 |
| `GameImageSize` | `0x56f4000` | `include/rf/volkov_patch_specs.hpp:7` | PE SizeOfImage |
| `GameSha256` | `ef5e07c55222f14ffddecf2c724a0c2a95cef0d4da0e075b0de0bb108b69498c` | `include/rf/volkov_patch_specs.hpp:6` | **整文件** SHA-256，88,960,032 字节 |
| `image_size` / `stamp` | 同上 | `src/game_runtime.cpp:89` | 游戏适配层自己又存了一份，改的时候两处都要动 |
| `raw_rva` | `0x19954f5` | `src/game_runtime.cpp:89` | 原始收包入口探针 |
| `arena_size` | `0x10000` | `src/game_runtime.cpp:90` | 自建堆大小（非游戏偏移） |

## 1. Volkov 补丁（4 处写入 + 2 处只校验）

| 名称 | RVA | 长度 | 原始字节 | 补丁后 | 说明 |
|---|---|---|---|---|---|
| `Patches[0]` | `0x1B30A90` | 2 | `40 55` | `C3 90` | 函数开头 `push rbp` → `ret`，整个函数禁用 |
| `Patches[1]` | `0x1B2FAC0` | 2 | `40 53` | `C3 90` | 同上（`push rbx` → `ret`） |
| `Patches[2]` | `0x199D0A7` | 4 | `41 FF 52 68` | `90 90 90 90` | 抹掉一次 `call [r10+0x68]` |
| `Patches[3]` | `0xBF43EF` | 20 | `E8 1C BA FB FF …` | `48 31 C0 48 89 02 49 89 04 24` + `90`×10 | 返回值改写 |
| `StatusEntryGuards[0]` | `0x1B2EAA0` | 5 | `48 89 4C 24 08` | 不改 | 只做字节校验，不匹配就整体放弃 |
| `StatusEntryGuards[1]` | `0x1B2E510` | 7 | `48 8B C4 48 89 48 08` | 不改 | 同上 |

位置：`include/rf/volkov_patch_specs.hpp:13-24`

> ⚠️ 这 6 个点**同时**依赖 RVA 和原始字节。游戏更新后函数体一变，光改 RVA 不够，`original` 必须重新 dump。


## 2. 消息队列 / 加解密探针（`game_probes`）

位置：`src/game_tables.inc:58`。每项记录名称、RVA、期望字节和长度。下表列出原清单中的 35 个条目。源码实际有 53 个条目，另有 5 个与第 3 节同名的探针、`native_decrypt`（见第 4.1 节）和 12 个探针（`probe_5` 至 `probe_16`）。完整清单以源码表为准。

| 名称 | RVA | 对应字节数组 |
|---|---|---|
| `queue_move_4` | `0x78DCC8` | `queue_move_4_site` |
| `queue_move_5` | `0x78DCE1` | `queue_move_5_site` |
| `queue_move_3` | `0xDF9278` | `queue_move_3_site` |
| `queue_move_0` | `0xDFB4F6` | `queue_move_0_site` |
| `queue_move_1` | `0xDFB6E1` | `queue_move_1_site` |
| `queue_move_2` | `0xDFB612` | `queue_move_2_site` |
| `payload_free_0` | `0xDFA62B` | `payload_free_0_site` |
| `payload_free_1` | `0xDFB712` | `payload_free_1_site` |
| `payload_free_2` | `0xDF6A9A` | `payload_free_2_site` |
| `payload_free_3` | `0xDF6B68` | `payload_free_3_site` |
| `queue_ordinary` | `0xDFC312` | `queue_ordinary_site` |
| `queue_delayed` | `0xDFC3B1` | `queue_delayed_site` |
| `source_dequeue` | `0x78E7C0` | `source_dequeue_site` |
| `source_selection` | `0x7921BB` | `source_selection_site` |
| `lifecycle_wrapper` | `0x196517D` | `lifecycle_wrapper_site` |
| `lifecycle_context` | `0xDF69EB` | `lifecycle_context_site` |
| `native_decrypt_args` | `0x199564F` | `native_decrypt_args` |
| `native_decrypt_wire` | `0x1995538` | `native_decrypt_wire` |
| `ct_oversize_drain` | `0x19974E9` | `ct_drain_original` |
| `ct_pump_yield` | `0x1997559` | `ct_yield_original` |
| `ct_memcpy_guard` | `0x1FD0F30` | `ct_copy_original` |
| `source_dispatch` | `0x19957EB` | `source_dispatch_site` |
| `source_binding` | `0x197BF66` | `source_binding_site` |
| `source_binding_clear` | `0x197BEB2` | `binding_clear_site` |
| `binding_clear_prefix` | `0x197BEA8` | `binding_clear_prefix` |
| `binding_clear_after` | `0x197BEB9` | `binding_clear_after` |
| `binding_clear_flags` | `0x197BECF` | `binding_clear_flags` |
| `session_revoke` | `0x197CF19` | `session_revoke_site` |
| `session_assignment` | `0x197B479` | `session_assignment_site` |
| `session_exchange_leaf` | `0x17A3530` | `session_exchange_leaf` |
| `payload_origin` | `0xDFA59A` | `payload_origin_site` |
| `payload_frame_proof` | `0xDFA4E0` | `payload_frame_proof_site` |
| `payload_context_proof` | `0xDFA504` | `payload_context_proof_site` |
| `payload_arguments_proof` | `0xDFA591` | `payload_arguments_proof_site` |
| `payload_tail_thunk_proof` | `0xDF8870` | `payload_tail_thunk_proof_site` |

## 3. Hook 模板（`game_hooks`）

位置：`src/game_tables.inc:74`。每项 = 名称 + RVA + 原始字节 + trampoline。

| 名称 | RVA | 原始字节 | 被替换长度 |
|---|---|---|---|
| `application_consume` | `0x78E700` | `original_0` | 15 |
| `connection_create` | `0x7892D0` | `original_1` | 15 |
| `connection_remove` | `0x78B2E0` | `original_2` | 16 |
| `connection_bulk_clear` | `0x789420` | `original_3` | 14 |
| `message_ingress` | `0xDFA4E0` | `original_4` | 15 |

## 4. `game_runtime.cpp` 里的命名 RVA

| 名称 | 值 | 行 |
|---|---|---|
| `image_size` | `0x56f4000` | 89 |
| `stamp` | `0x639c4ddd` | 89 |
| `raw_rva` | `0x19954f5` | 89 |
| `arena_size` | `0x10000` | 90 |
| `Acquire` | `0x195a6d0` | 1024 |
| `Release` | `0x1962a10` | 1024 |
| `Scalar` | `0x198d900` | 1024 |
| `LockTable` | `0x2766008` | 1025 |
| `BackingTable` | `0x3a58888` | 1025 |
| `ExpectedTypeSlot` | `0x4931388` | 1025 |
| `NpcGateProbe` | `0x761505` | 1031 |
| `NpcGateCell` | `0x4763258` | 1031 |
| `CtReadWrapperRva` | `0x19954a0` | 1397 |
| `CtPumpContinueRva` | `0x1997541` | 1397 |
| `CtLoopBodyRva` | `0x19974d2` | 1398 |
| `CtLoopExitRva` | `0x1997561` | 1398 |
| `CtOversizeLoggerRva` | `0x1969b40` | 1399 |
| `CtOversizeFormatRva` | `0x3A62250` | 1400 |

> `CtOversizeFormatRva` 在源码里是 `0x19974ec+7+0x20cad5d`，实际值 **0x3A62250**，改的时候别只改前半截。


非偏移常量（同文件，别改错）：`prepared_patch_count`=32、`response_size`=8


### 4.1 原生解密入口（`game_tables.inc:25`）

| 名称 | RVA | 说明 |
|---|---|---|
| `NativeDecryptRva` | `0x1995673` | 原生解密函数入口（被 `native_decrypt` 探针引用） |
| `NativeDecryptSuccessRva` | `0x1995695` | 解密成功分支 |

## 5. 踢人（F5）

| 名称 | 值 | 位置 | 说明 |
|---|---|---|---|
| `KickManagerCellRva` | `0x4796260` | `include/rf/flagged_kick.hpp:9` | 踢人管理器的全局槽 |
| `KickLeaveRva` | `0xDF8730` | `include/rf/flagged_kick.hpp:9` | 离开/踢出函数 |
| `OriginalHostKickPacket` | `03 4E 58 52 56 05 84 2E 00 00 00` | `flagged_kick.hpp:10` | 原版房主踢人包 |
| Steam `SteamClient020` vtable 槽 | `0x60` | `flagged_kick.hpp:77` | 取 SteamMatchMaking 接口 |
| `SteamMatchMaking009` 槽 | `0x118` / `0x88` / `0x90` | `flagged_kick.hpp:87-96` | 取房主 / 成员数 / 成员 |

> 这几个是 **Steamworks SDK 的 vtable 槽位**，不是游戏偏移——Steam 大版本升级才会动，游戏更新不影响。


## 6. 图形共享堆（`graphics_heap.hpp`）

| 名称 | RVA | 位置 | 说明 |
|---|---|---|---|
| `nameRva` | `0x29A4100` | `include/rf/graphics_heap.hpp:28` | `GFX_SystemShared` 字符串 |
| `nameTableEntry` | `0x465D0F8` | `graphics_heap.hpp:29` | 指向上面那串的全局槽 |
| `pcBudgetEntry` | `0x465D188` | `graphics_heap.hpp:30` | 共享堆预算（LONG64） |

> 这 3 个是「启动时填一次」的堆参数，游戏更新后最容易静默失效（不崩，只是堆策略回退）。


## 7. 结构体字段偏移（指针链）

这些不是 RVA，是**对象内部字段偏移**，跟着结构体布局走。集中在 `include/rf/native_*.hpp`：

| 文件 | 主要字段偏移 |
|---|---|
| `native_coop_npc_values.hpp` | `0x18` |
| `native_grab_values.hpp` | `0x68`, `0x78`, `0x80`, `0x1f90` |
| `native_local_actor_values.hpp` | `0x10`, `0x78`, `0x80`, `0xfc`, `0x1fe3` |
| `native_local_user.hpp` | `0x10`, `0x28`, `0x60` |
| `native_member_identity.hpp` | `0x10`, `0x18` |
| `native_npc04_targets.hpp` | `0x10`, `0x18`, `0x38`, `0x40`, `0x518`, `0x1fa0` |
| `native_weapon_values.hpp` | `0xa`, `0x2d`, `0x2e`, `0x57`, `0x58`, `0x68`, `0x70`, `0xd6`, `0xd8` |

## 8. 游戏更新后的操作顺序

```
1. 记录新 exe 的 TimeDateStamp / SizeOfImage / SHA256
   → 改 volkov_patch_specs.hpp:6-7 和 game_runtime.cpp:89（两处）
2. 重新定位 6 个 Volkov 站点：先用旧 RVA 附近反汇编找函数，
   再 dump 新的 original 字节 → 改 volkov_patch_specs.hpp:14-22
3. 逐个核对 game_probes（game_tables.inc:58）：RVA + 期望字节都要重录
4. 核对 game_hooks（game_tables.inc:74）：同上，trampoline 由生成器重建
5. 核对第 4 节里的命名 RVA
6. 核对 graphics_heap 的 3 个全局槽
7. 核对 native_*.hpp 的字段偏移（最容易漏，表现是读数错但程序不崩）
8. 跑 ctest，重点是 volkov / contract / defense_kernel 三组
9. 进游戏看日志：Volkov startup: state=? code_sites=? iat_slots=?
    state=2 才算真的装上了
```

## 9. 快速自检（更新后先跑这个）

```powershell
# 确认游戏身份门是否还对得上
$e='D:\steam\steamapps\common\DARK SOULS III\Game\DarkSoulsIII.exe'
$b=[IO.File]::ReadAllBytes($e); $pe=[BitConverter]::ToInt32($b,0x3C)
'stamp=0x{0:X8}  image=0x{1:X8}' -f [BitConverter]::ToUInt32($b,$pe+8),[BitConverter]::ToUInt32($b,$pe+0x50)
(Get-FileHash $e -Algorithm SHA256).Hash.ToLower()
```
