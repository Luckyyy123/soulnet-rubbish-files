#pragma once
#include "rf/source_dispatch.hpp"
namespace rf {

struct SourceFragmentOrigin {
    SourcePayloadObservation payload{};
    std::uint64_t connection=0,manager=0,identity_slot=0,input=0,record_revision=0;
    std::uint32_t length=0,transport_kind=0;
};





bool ReadCurrentSourceFragmentOrigin(SourceFragmentOrigin* out) noexcept;
}
