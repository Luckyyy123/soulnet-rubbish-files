#pragma once
#include "rf/message_contracts.h"
#include "rf/defense_kernel.h"

namespace rf {


enum class ContractEventIssue : u32 {
    None,UnsupportedRevision,UnsupportedMessage,InvalidReason,InvalidDecision,
    InvalidChecks,InvalidFlags,InvalidFacts,InvalidFormat,InvalidReserved,
    ReasonForOtherFamily,InvalidMissingRequirement,MissingFactAvailable,
    InvalidPeerEffect
};
inline bool ContractV1Pilot(u32 message) noexcept {
    return message==0x31 || message==0x3f || message==0x40 || message==0x46;
}
inline bool ContractV1ReasonDecision(u32 reason,u32 decision) noexcept {
    if(reason==BS_CONTRACT_ALLOWED || reason==BS_CONTRACT_NON_HOST)return decision==BS_ALLOW;
    if(reason==BS_CONTRACT_INVALID_FACTS)return decision==BS_ERROR;
    if(reason==BS_CONTRACT_MISSING_MAP || reason==BS_CONTRACT_MISSING_NPC_ROLE || reason==BS_CONTRACT_MISSING_NPC_TARGETS)
        return decision==BS_UNCOVERED;
    return reason>BS_CONTRACT_REASON_NONE && reason<BS_CONTRACT_REASON_COUNT && decision==BS_DROP;
}


inline ContractEventIssue ValidateContractEventV1(const BsContractEvent& e) noexcept {
    if(e.contract_revision!=1)return ContractEventIssue::UnsupportedRevision;
    if(!ContractV1Pilot(e.message))return ContractEventIssue::UnsupportedMessage;
    if(e.reason==BS_CONTRACT_REASON_NONE || e.reason>=BS_CONTRACT_REASON_COUNT)return ContractEventIssue::InvalidReason;
    if(!ContractV1ReasonDecision(e.reason,e.decision))return ContractEventIssue::InvalidDecision;
    constexpr u32 Checks=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT|
        BS_CONTRACT_CHECK_VALUES|BS_CONTRACT_CHECK_FACTS|BS_CONTRACT_CHECK_ROLE_BRANCH|BS_CONTRACT_CHECK_TARGETS;
    constexpr u32 Flags=BS_CONTRACT_EXISTING_POLICY|BS_CONTRACT_REQUIRE_ANY|
        BS_CONTRACT_PEER_FLAG_CHANGED|BS_CONTRACT_TRAILING_BYTES;
    if((e.checks&~Checks) || (e.passed&~e.checks))return ContractEventIssue::InvalidChecks;
    if((e.flags&~Flags) || !(e.flags&BS_CONTRACT_EXISTING_POLICY))return ContractEventIssue::InvalidFlags;
    if((e.missing_facts&~u32{BS_FACT_SUPPORTED_MASK}) ||
        (e.reason!=BS_CONTRACT_INVALID_FACTS && (e.available_facts&~u32{BS_FACT_SUPPORTED_MASK})))return ContractEventIssue::InvalidFacts;
    if(e.reserved)return ContractEventIssue::InvalidReserved;
    const bool npc=e.message==0x46,bullet=e.message==0x3f || e.message==0x40;
    if(e.format_status>5 || (!npc && (e.format_status || (e.flags&BS_CONTRACT_TRAILING_BYTES))) ||
        (e.format_status && e.reason!=BS_CONTRACT_NPC_STRUCTURE_INVALID) ||
        (e.reason==BS_CONTRACT_NPC_STRUCTURE_INVALID && !e.format_status))return ContractEventIssue::InvalidFormat;
    switch(e.reason) {
    case BS_CONTRACT_BAD_MARKER:case BS_CONTRACT_BAD_DECLARED_LENGTH:case BS_CONTRACT_BLOCKED_EVENT:
    case BS_CONTRACT_MISSING_MAP:case BS_CONTRACT_INVALID_MAP:case BS_CONTRACT_MAP_ROUTE_UNKNOWN:case BS_CONTRACT_MAP_MODE_MISMATCH:
        if(e.message!=0x31)return ContractEventIssue::ReasonForOtherFamily;break;
    case BS_CONTRACT_RF_SPELL_BULLET:
        if(e.message!=0x3f)return ContractEventIssue::ReasonForOtherFamily;break;
    case BS_CONTRACT_BULLET_COUNT_MISMATCH:case BS_CONTRACT_DENIED_BULLET:
        if(!bullet)return ContractEventIssue::ReasonForOtherFamily;break;
    case BS_CONTRACT_NPC_STRUCTURE_INVALID:case BS_CONTRACT_MISSING_NPC_ROLE:case BS_CONTRACT_MISSING_NPC_TARGETS:case BS_CONTRACT_PROTECTED_NPC:
        if(!npc)return ContractEventIssue::ReasonForOtherFamily;break;
    case BS_CONTRACT_NON_HOST:
        if(bullet)return ContractEventIssue::ReasonForOtherFamily;break;
    default:break;
    }
    const bool any=(e.flags&BS_CONTRACT_REQUIRE_ANY)!=0;
    switch(e.reason) {
    case BS_CONTRACT_MISSING_MAP:
        if(any || e.missing_facts!=BS_FACT_MAP)return ContractEventIssue::InvalidMissingRequirement;break;
    case BS_CONTRACT_MISSING_NPC_ROLE:
        if(!any || e.missing_facts!=(BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE))return ContractEventIssue::InvalidMissingRequirement;break;
    case BS_CONTRACT_MISSING_NPC_TARGETS:
        if(any || e.missing_facts!=BS_FACT_NPC)return ContractEventIssue::InvalidMissingRequirement;break;
    default:
        if(any || e.missing_facts)return ContractEventIssue::InvalidMissingRequirement;break;
    }
    if(e.missing_facts&e.available_facts)return ContractEventIssue::MissingFactAvailable;
    if((e.flags&BS_CONTRACT_PEER_FLAG_CHANGED) && (!bullet || e.reason!=BS_CONTRACT_DENIED_BULLET))
        return ContractEventIssue::InvalidPeerEffect;
    return ContractEventIssue::None;
}
inline const char* ContractEventIssueName(ContractEventIssue issue) noexcept {
    switch(issue){
    case ContractEventIssue::None:return "none";
    case ContractEventIssue::UnsupportedRevision:return "unsupported_contract_revision";
    case ContractEventIssue::UnsupportedMessage:return "unsupported_contract_message";
    case ContractEventIssue::InvalidReason:return "invalid_contract_reason";
    case ContractEventIssue::InvalidDecision:return "invalid_reason_decision";
    case ContractEventIssue::InvalidChecks:return "invalid_check_bits";
    case ContractEventIssue::InvalidFlags:return "invalid_contract_flags";
    case ContractEventIssue::InvalidFacts:return "invalid_fact_bits";
    case ContractEventIssue::InvalidFormat:return "invalid_format_status";
    case ContractEventIssue::InvalidReserved:return "nonzero_reserved";
    case ContractEventIssue::ReasonForOtherFamily:return "reason_for_other_family";
    case ContractEventIssue::InvalidMissingRequirement:return "invalid_missing_requirement";
    case ContractEventIssue::MissingFactAvailable:return "missing_fact_reported_available";
    case ContractEventIssue::InvalidPeerEffect:return "invalid_peer_effect";
    }return "unknown_contract_issue";
}
}
