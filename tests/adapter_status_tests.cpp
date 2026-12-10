#include "rf/adapter_status.h"
#include <cwchar>
#include <iostream>
#include <stdexcept>

namespace {
unsigned checks = 0;
void Check(bool condition, const char* label) {
    ++checks;
    if (!condition) throw std::runtime_error(label);
}
BsGameReport Report(u32 state = BS_GAME_INSTALLED) {
    BsGameReport r{};
    r.size = sizeof(r); r.version = 1; r.state = state;
    r.enabled = state == BS_GAME_INSTALLED ? 1u : 0u;
    r.hook_count = state == BS_GAME_INSTALLED ? 6u : 0u;
    
    r.seen = 101; r.dropped = 17; r.modified = 3; r.unavailable = 9;
    r.ingress_seen = 901; r.ingress_dropped = 81;
    return r;
}
void Inactive(const rf::AdapterStatusSnapshot& s, rf::AdapterStatusKind kind) {
    Check(s.kind == kind, "inactive status kind");
    Check(!s.running && !s.verified, "inactive status cannot imply protection");
    Check(s.seen == 0 && s.dropped == 0 && s.modified == 0 && s.uncovered == 0,
        "inactive report suppresses all historical activity counters");
}
}

int main() {
    try {
        using rf::AdapterStatusKind;
        using rf::SummarizeAdapter;
        auto r = Report();
        auto s = SummarizeAdapter(true, 1, &r);
        Check(s.kind == AdapterStatusKind::RunningUnverified && s.running && !s.verified,
            "running report is unverified by default");
        Check(s.requested_enabled && s.hook_count == 6, "requested flag and actual hooks");
        Check(s.seen == 101 && s.dropped == 17 && s.modified == 3 && s.uncovered == 9,
            "running counters map from application report");
        s = SummarizeAdapter(false, 1, &r);
        Check(s.running && !s.requested_enabled, "requested off cannot conceal actual running");
        s = SummarizeAdapter(true, 1, &r, true);
        Check(!s.verified, "independent evidence alone is insufficient");
        r.live_validated = 1;
        s = SummarizeAdapter(true, 1, &r);
        Check(!s.verified, "report validation flag alone is insufficient");
        s = SummarizeAdapter(false, 1, &r, true);
        Check(s.kind == AdapterStatusKind::RunningVerified && s.running && s.verified &&
            !s.requested_enabled, "both verification sources required, actual running retained");

        Inactive(SummarizeAdapter(true, -1, &r, true), AdapterStatusKind::RecoveryRequired);
        Inactive(SummarizeAdapter(true, 0, &r, true), AdapterStatusKind::Incompatible);
        Inactive(SummarizeAdapter(false, -1, nullptr), AdapterStatusKind::RecoveryRequired);
        Inactive(SummarizeAdapter(false, 0, nullptr), AdapterStatusKind::Incompatible);
        Inactive(SummarizeAdapter(true, 1, nullptr), AdapterStatusKind::Unavailable);
        Inactive(SummarizeAdapter(true, 2, &r), AdapterStatusKind::Unavailable);
        Check(SummarizeAdapter(true, 1, nullptr).requested_enabled, "missing report retains request");

        const struct { u32 state; AdapterStatusKind kind; } states[] = {
            { BS_GAME_COLD, AdapterStatusKind::Stopped },
            { BS_GAME_PREPARED, AdapterStatusKind::Preparing },
            { BS_GAME_STOPPED, AdapterStatusKind::Stopped },
            { BS_GAME_CONFLICT, AdapterStatusKind::Incompatible },
            { BS_GAME_RECOVERY, AdapterStatusKind::RecoveryRequired },
            { BS_GAME_ERROR, AdapterStatusKind::Failed }
        };
        for (const auto& item : states) {
            r = Report(item.state);
            Inactive(SummarizeAdapter(true, 1, &r, true), item.kind);
        }
        for (const u32 state : { u32(BS_GAME_COLD), u32(BS_GAME_PREPARED), u32(BS_GAME_STOPPED) }) {
            r = Report(state); r.enabled = 1;
            Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Failed);
            r = Report(state); r.hook_count = 6;
            Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Failed);
            r = Report(state); r.live_validated = 1;
            Inactive(SummarizeAdapter(true, 1, &r, true), AdapterStatusKind::Failed);
        }
        r = Report(); r.enabled = 0;
        Inactive(SummarizeAdapter(true, 1, &r, true), AdapterStatusKind::Failed);
        r = Report(); r.hook_count = 0;
        Inactive(SummarizeAdapter(true, 1, &r, true), AdapterStatusKind::Failed);

        r = Report(); r.size = 0;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); ++r.size;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); r.version = 2;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); r.state = 7;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); r.state = ~u32(0);
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); r.enabled = 2;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); r.live_validated = 2;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);
        r = Report(); r.hook_count = 5;
        Inactive(SummarizeAdapter(true, 1, &r), AdapterStatusKind::Unavailable);

        
        r = {}; r.state = BS_GAME_RECOVERY;
        r.enabled = ~u32(0); r.hook_count = ~u32(0); r.live_validated = ~u32(0);
        r.seen = ~u64(0); r.dropped = ~u64(0); r.modified = ~u64(0); r.unavailable = ~u64(0);
        s = SummarizeAdapter(true, -1, &r, true);
        Inactive(s, AdapterStatusKind::RecoveryRequired);
        Check(s.hook_count == 0, "stale recovery hook count suppressed");
        s = SummarizeAdapter(true, 0, &r, true);
        Inactive(s, AdapterStatusKind::Incompatible);
        Check(s.hook_count == 0, "stale incompatible hook count suppressed");

        r = Report(); r.live_validated = 1;
        s = SummarizeAdapter(true, 1, &r, true);
        r = Report(BS_GAME_STOPPED);
        s = SummarizeAdapter(false, 1, &r);
        Inactive(s, AdapterStatusKind::Stopped);
        Check(!s.requested_enabled && s.hook_count == 0, "fresh snapshot discards prior running state");
        const AdapterStatusKind labels[] = { AdapterStatusKind::Unavailable,
            AdapterStatusKind::Incompatible, AdapterStatusKind::Stopped,
            AdapterStatusKind::Preparing, AdapterStatusKind::RecoveryRequired,
            AdapterStatusKind::Failed, AdapterStatusKind::RunningUnverified,
            AdapterStatusKind::RunningVerified };
        for (const auto kind : labels)
            Check(rf::StatusText(kind) && std::wcslen(rf::StatusText(kind)) > 0, "stable nonempty status label");
        Check(std::wcscmp(rf::StatusText(static_cast<AdapterStatusKind>(999)),
            rf::StatusText(AdapterStatusKind::Unavailable)) == 0, "unknown status text fallback");
        std::cout << "{\"suite\":\"adapter_status\",\"result\":\"PASS\",\"checks\":"
            << checks << ",\"game_accessed\":false,\"live_validated\":false}\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "{\"suite\":\"adapter_status\",\"result\":\"FAIL\",\"checks\":"
            << checks << "}: " << e.what() << '\n';
        return 1;
    }
}
