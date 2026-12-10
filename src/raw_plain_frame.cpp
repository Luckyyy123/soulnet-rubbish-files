#include "rf/raw_plain_frame.hpp"
#include "rf/owned_snapshot_registry.hpp"
#include <cstring>
#include <new>
namespace rf::wire {

PlainFrameStatus ParseOriginalPlainFrame(const u8* plain,u32 extent,OriginalPlainFrame& out) noexcept {
    out={};
    if(!plain || extent<OriginalPlainHeaderBytes || extent>handoff::MaxPayload)
        return PlainFrameStatus::InvalidBounds;
    
    u32 length=0;std::memcpy(&length,plain+8,4);
    
    if(length!=extent-OriginalPlainHeaderBytes)return PlainFrameStatus::LengthMismatch;
    std::memcpy(&out.checksum,plain,4);std::memcpy(&out.message,plain+4,4);
    out.payload_size=length;out.payload=plain+OriginalPlainHeaderBytes;
    return PlainFrameStatus::Ok;
}
PlainFrameStatus OriginalFrameChecksum(const u8* bytes,u32 length,
        const std::array<u32,256>& table,u32& checksum) noexcept {
    checksum=0;
    if((length && !bytes) || length>handoff::MaxPayload)return PlainFrameStatus::InvalidBounds;
    
    u32 state=0xffffffffu;
    for(u32 i=0;i<length;++i)state=(state>>8)^table[(static_cast<u8>(state)^bytes[i])];
    checksum=~state;return PlainFrameStatus::Ok;
}
PlainFrameStatus RebuildOriginalPlainFrame(const u8* original,u32 extent,
        const u8* replacement,u32 size,const std::array<u32,256>& table,
        std::vector<u8>& output) noexcept {
    OriginalPlainFrame frame{};
    const auto status=ParseOriginalPlainFrame(original,extent,frame);
    if(status!=PlainFrameStatus::Ok)return status;
    if(size!=frame.payload_size)return PlainFrameStatus::SizeChanged;
    if(size && !replacement)return PlainFrameStatus::InvalidBounds;
    try {
        std::vector<u8> rebuilt(original,original+extent);
        if(size)std::memcpy(rebuilt.data()+OriginalPlainHeaderBytes,replacement,size);
        u32 checksum=0;
        const auto checksum_status=OriginalFrameChecksum(rebuilt.data()+4,extent-4,table,checksum);
        if(checksum_status!=PlainFrameStatus::Ok)return checksum_status;
        std::memcpy(rebuilt.data(),&checksum,4);
        output.swap(rebuilt);return PlainFrameStatus::Ok;
    } catch(const std::bad_alloc&) {return PlainFrameStatus::AllocationFailure;}
}
}
