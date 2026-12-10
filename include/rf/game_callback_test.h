#pragma once
#if !defined(BS_GAME_TESTING) || !defined(BS_GAME_CALLBACK_TESTING) || defined(BS_GAME_CONTROL_TESTING)
#error Callback seam is restricted to the isolated real-prepare test executable.
#endif
#include "game.h"
#include "defense_kernel.h"
#include "native_member_identity.hpp"
#include "current_raw_session.hpp"
#include "native_local_user.hpp"
#include "steam_auth_source.hpp"
#include <cstdint>

namespace rf {
void CallAuthResponseTest(const SteamAuthResponse&) noexcept;
void BindGlobalBlockTestLookup(bool (*)(u64,bool&)) noexcept;
void BindNativeRelationshipTestMethods(const NativeLocalUserMethods*) noexcept;
void BindCurrentRawSessionTestAccessor(RawMatchmakingAccessor,RawLocalUserAccessor=nullptr) noexcept;
void BindNativeNpcGateTestCell(u64) noexcept;
void BindNativeNpcWorldTestCell(u64) noexcept;
void BindNativeGameDataTestCell(u64) noexcept;
void BindNativeWeaponParamTestCell(u64) noexcept;
void BindAnimationFactTestSetting(u32) noexcept;
void BindRawAdmissionTestSettings(bool,bool,bool) noexcept;
bool SetRawAdmissionTestFlags(u64,u32) noexcept;
void BindEquipmentTestClock(u64) noexcept;
bool CopyAnimationFactsTest(u32,BsDefenseFacts*) noexcept;
bool CopyMemberPolicyTest(bool raw,u64 identity,ConnectionState*) noexcept;
bool BindNativeMemberIdentityTestMethods(const NativeMemberIdentityMethods*) noexcept;
std::int32_t CallNativeDecryptTest(void*,u8*,u32,const u8*,u64,const u8*,u64,
    std::int32_t (*)(void*,u8*,u32,const u8*,u64,const u8*,u64),u32,
    void* member=nullptr,u64 sender=0,void* session=nullptr);



void BindCtSupplementTestSources(u8 (*read)(void*,u8*,u32),void (*log)(const char*,u32)) noexcept;
u64 CallCtDrainTest(void* session,u32 available);
u64 CallCtYieldTest(u8 available) noexcept;
u64 CallCtCopyTest(void* destination,const void* source,u64 count) noexcept;
FixedExperimental* GameCallbackTestRuntime() noexcept;
bool BindGameCallbackTestOriginal(u32 index, void* original) noexcept;
bool CallGameCallbackTestLifecycle(u32 index, void* manager, void* identity);
void CallGameCallbackTestIngress(void* manager, void* identity, u32 channel, const u8* frame, u32 length);
void CallLobbyEnterTest(u64 lobby,u32 response) noexcept;
void CallLobbyChangeTest(u64 lobby,u64 member,u64 actor,u32 state) noexcept;
u32 CallGameCallbackTestRaw(void* object, u8* wire, u32 capacity, u32* received, u64* sender, u32 channel,u64 caller_session_tag=0);
}
