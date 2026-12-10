#pragma once
#include "api.h"
#ifdef __cplusplus
extern "C" {
#endif


typedef struct BsGameNotification {
    u32 tag,message,flags,reserved;
    u64 sequence,member_generation;
} BsGameNotification;
typedef struct BsGameNotificationReport {
    u32 size,version,pending,count;
    u64 published,delivered,stale,full;
} BsGameNotificationReport;

BS_API int BsGameReadNotifications(BsGameNotification*,u32 capacity,BsGameNotificationReport*);
#ifdef __cplusplus
}
#endif
