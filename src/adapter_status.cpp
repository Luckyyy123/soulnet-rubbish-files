#include "rf/adapter_status.h"

namespace rf {

AdapterStatusSnapshot SummarizeAdapter(bool requested_enabled, int probe_result,
    const BsGameReport* report, bool independently_live_validated) noexcept {
    AdapterStatusSnapshot out;
    out.requested_enabled = requested_enabled;
    
    if (probe_result == -1) {
        out.kind = AdapterStatusKind::RecoveryRequired;
        return out;
    }
    if (probe_result == 0) {
        out.kind = AdapterStatusKind::Incompatible;
        return out;
    }
    
    if (probe_result != 1 || !report || report->size != sizeof(BsGameReport) ||
        report->version != 1 || report->state > BS_GAME_ERROR ||
        report->enabled > 1 || report->live_validated > 1 ||
        (report->hook_count != 0 && report->hook_count != 6)) return out;

    out.hook_count = report->hook_count;
    switch (report->state) {
    case BS_GAME_CONFLICT:
        out.kind = AdapterStatusKind::Incompatible;
        return out;
    case BS_GAME_RECOVERY:
        out.kind = AdapterStatusKind::RecoveryRequired;
        return out;
    case BS_GAME_ERROR:
        out.kind = AdapterStatusKind::Failed;
        return out;
    case BS_GAME_INSTALLED:
        if (!report->enabled || report->hook_count != 6) {
            out.kind = AdapterStatusKind::Failed;
            return out;
        }
        out.running = true;
        out.verified = independently_live_validated && report->live_validated == 1;
        out.kind = out.verified ? AdapterStatusKind::RunningVerified :
            AdapterStatusKind::RunningUnverified;
        out.seen = report->seen;
        out.dropped = report->dropped;
        out.modified = report->modified;
        out.uncovered = report->unavailable;
        return out;
    default:
        
        if (report->enabled || report->hook_count || report->live_validated) {
            out.kind = AdapterStatusKind::Failed;
            return out;
        }
        out.kind = report->state == BS_GAME_PREPARED ? AdapterStatusKind::Preparing :
            AdapterStatusKind::Stopped;
        return out;
    }
}

const wchar_t* StatusText(AdapterStatusKind kind) noexcept {
    switch (kind) {
    case AdapterStatusKind::Unavailable: return L"Adapter unavailable";
    case AdapterStatusKind::Incompatible: return L"Incompatible or conflicting adapter";
    case AdapterStatusKind::Stopped: return L"Adapter stopped";
    case AdapterStatusKind::Preparing: return L"Adapter prepared; inactive";
    case AdapterStatusKind::RecoveryRequired: return L"Adapter recovery required";
    case AdapterStatusKind::Failed: return L"Adapter failed or inconsistent";
    case AdapterStatusKind::RunningUnverified: return L"Adapter running; live validation pending";
    case AdapterStatusKind::RunningVerified: return L"Adapter running; independently live validated";
    default: return L"Adapter unavailable";
    }
}
}
