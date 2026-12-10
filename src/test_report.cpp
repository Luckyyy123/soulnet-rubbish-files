#include "rf/test_report.hpp"
#include "rf/file_fingerprint.hpp"
#include <cstdio>
namespace rf {
namespace {
const char* State(u32 state) noexcept {
    switch(state){case BS_GAME_COLD:return u8"尚未准备";case BS_GAME_PREPARED:return u8"已准备";
    case BS_GAME_INSTALLED:return u8"已安装";case BS_GAME_STOPPED:return u8"已停止";
    case BS_GAME_CONFLICT:return u8"版本或钩子冲突";case BS_GAME_RECOVERY:return u8"正在恢复";
    case BS_GAME_ERROR:return u8"运行错误";default:return u8"未知状态";}
}
}
void AutomaticTestReport::BeginSession(const RuntimeFiles& files,const char* build_id,const char* modules,u32 calendar_day) noexcept {
    header_written_=files.WriteTestSessionHeader(build_id,modules);
    if(header_written_)files.Event(u8"【摘要说明】以下为累计观察；未覆盖、缺事实、诊断丢失不代表玩家作弊。常规通过/续读不逐条落盘；安装成功不等于已验证所有收包路径。");
    day_=calendar_day;started_=false;
}
bool AutomaticTestReport::Due(u64 now_ms,u32 calendar_day) const noexcept {
    return !started_ || day_!=calendar_day || now_ms-last_ms_>=IntervalMs;
}

void AutomaticTestReport::Poll(const RuntimeFiles& files,const char* build_id,const char* modules,
    u64 now_ms,u32 calendar_day,const TesterSnapshot& s) noexcept {
    if(!Due(now_ms,calendar_day))return;
    
    if(!header_written_ || day_!=calendar_day)BeginSession(files,build_id,modules,calendar_day);
    started_=true;day_=calendar_day;last_ms_=now_ms;
    char line[768]{};
    if(!dll_sha_[0])FingerprintFileSha256(files.root.parent_path()/L"dinput8.dll",dll_sha_);
    if(dll_sha_[0]){sprintf_s(line,u8"【DLL文件指纹】SHA256=%s（当前磁盘DLL文件，用于对照版本，不是原生会话权限）。",dll_sha_.data());files.Event(line);}
    else files.Event(u8"【DLL文件指纹】本次读取不可用；构建标识仍可用于初步对照。");
    if(s.execution_available){
        const auto& e=s.execution;
        sprintf_s(line,u8"【运行摘要】状态=%s；防护启用=%u；已安装观察点=%u；补充防护活动=%u。",
            State(e.state),e.enabled,e.hook_count,e.supplement_active);files.Event(line);
        sprintf_s(line,u8"【防护累计】检查=%llu；拒绝=%llu；修改=%llu；raw入口=%llu；consume入口=%llu；ingress入口=%llu。",
            e.core_seen,e.core_dropped,e.core_modified,e.raw_entries,e.consume_entries,e.ingress_entries);files.Event(line);
    }else files.Event(u8"【运行摘要】本次执行状态读取不可用；不以零值替代，也不据此断定防护关闭。");
    if(s.stream_available){
        const auto& d=s.stream;
        sprintf_s(line,u8"【重组调用观察】进入=%llu；返回=%llu；异常退出=%llu；来源不可用=%llu；在途调用=%llu；在途输入字节=%llu（不是原生队列占用）。",
            d.entries,d.returned,d.unwound,d.origin_unavailable,d.active_calls,d.active_input_bytes);files.Event(line);
        sprintf_s(line,u8"【重组记录完整性】漏记进入=%llu；未知退出=%llu；队列满丢记录=%llu；锁忙丢记录=%llu；未读记录=%u。",
            d.missed_entries,d.unknown_exits,s.stream_read.lost_full,s.stream_read.lost_busy,s.stream_read.pending);files.Event(line);
    }else files.Event(u8"【重组调用观察】本次诊断快照不可用。");
    if(s.contract_available){
        const auto& c=s.contract_read;
        sprintf_s(line,u8"【消息合同记录】已发布=%llu；已读取=%llu；未读=%u；队列满丢记录=%llu；锁忙丢记录=%llu；解释4个消息ID，其余已注册消息保持原处理器。",
            c.published,c.consumed,c.pending,c.lost_full,c.lost_busy);files.Event(line);
    }else files.Event(u8"【消息合同记录】本次读取报告不可用。");
    if(s.receive_available){
        const auto& r=s.receive_read;
        sprintf_s(line,u8"【收包诊断完整性】已发布=%llu；已读取=%llu；未读=%u；队列满丢记录=%llu；锁忙丢记录=%llu；关注判定限频省略=%llu。",
            r.published,r.consumed,r.pending,r.lost_full,r.lost_busy,s.receive_file_omitted);files.Event(line);
    }else files.Event(u8"【收包诊断完整性】本次读取报告不可用。");
    sprintf_s(line,u8"【复制狗观察】模块=%s；本DLL共享收包接口=%s；模块存在不代表复制狗功能已启动。",
        s.copydog_loaded?u8"已加载":u8"未检测到",s.copydog_bridge_exported?u8"已提供":u8"未提供");files.Event(line);
}
}
