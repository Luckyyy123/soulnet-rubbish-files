# Owned contract regression cases

Run `rf_contract_replay --case input.case [output.json]`. These are local value fixtures, never game packets or network traffic. A matching expected DROP is a passing test (exit 0).

The version header is `BS_CONTRACT_CASE_V1`. Lines beginning with # are comments. Numbers are unsigned decimal; duplicate commands and unknown commands fail. Required commands: `message N`, `payload HEX|-` (up to 1 MiB; - is empty), `facts MASK|none`, `peer ACTIVE PROFILE_FLAGS`, `expect DECISION REASON FINAL_PROFILE_FLAGS`.

Optional fact value commands: `map IS_HOST VALID AREA`, `npc IS_HOST ROLE_ALLOWED COOP_EXISTS`, `host U64`, and up to 64 `target SID EXISTS IS_PLAYER IS_PROTECTED IS_COOP_NPC` lines. Unspecified owned snapshot fields start at zero; provide the fields needed by the branch under test. Each boolean must be 0 or 1. A facts mask is explicit: providing values never invents available facts. `facts none` forbids fact values. Narrow NPC role facts require an explicit nonzero host value, just as the real value contract does.

Case files are limited to 4 MiB. Output JSON uses scope=owned_case_values_only. The runner checks the expected decision, reason and final profile flags, requires unchanged payload and unchanged other peer state for the current pilot. It neither loads the production DLL nor attaches to a game.

Current message IDs (decimal): 49 event route, 63/64 projectile list, 70 NPC list. Decision IDs: 0 ALLOW, 1 DROP, 2 MODIFY, 3 UNCOVERED, 4 ERROR. Reason IDs are declared in include/rf/message_contracts.h. Cases should be added before each supported bug fix, retaining the old failing input/expected behavior and the fix's new expected outcome with a clear change record.
