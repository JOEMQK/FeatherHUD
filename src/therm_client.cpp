#include "therm_client.hpp"
#include <bcrypt.h>
#include <shellapi.h>

namespace hud {
using native::Code;
HeatClient::~HeatClient() {
    if (stop.valid()) SetEvent(stop.h);
}
bool HeatClient::start(HWND owner) {
    state=Code::Channel;
    uint64_t nonce=0;
    if (BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&nonce),sizeof(nonce),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
        return false;
    native::Names names(GetCurrentProcessId(),nonce);
    pipe.h=CreateNamedPipeW(names.pipe.c_str(),PIPE_ACCESS_INBOUND|FILE_FLAG_FIRST_PIPE_INSTANCE,
          PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_NOWAIT|PIPE_REJECT_REMOTE_CLIENTS,1,0,4096,0,nullptr);
    if (!pipe.valid()) return false;
    request.h=CreateEventW(nullptr,FALSE,FALSE,names.request.c_str());
    if (!request.valid() || GetLastError()==ERROR_ALREADY_EXISTS) return false;
    ready.h=CreateEventW(nullptr,FALSE,FALSE,names.ready.c_str());
    if (!ready.valid() || GetLastError()==ERROR_ALREADY_EXISTS) return false;
    stop.h=CreateEventW(nullptr,TRUE,FALSE,names.stop.c_str());
    if (!stop.valid() || GetLastError()==ERROR_ALREADY_EXISTS) return false;
    auto dir=native::executableDir();
    if (dir.empty()) return false;
    auto path=dir+L"FeatherSensors.exe";
    SHELLEXECUTEINFOW se{};
    se.cbSize=sizeof(se);
    se.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
    se.hwnd=owner;
    se.lpVerb=L"runas";
    se.lpFile=path.c_str();
    se.lpParameters=names.key.c_str();
    se.nShow=SW_HIDE;
    if (!ShellExecuteExW(&se)) { state=GetLastError()==ERROR_CANCELLED?Code::Denied:Code::Channel; return false; }
    process.h=se.hProcess;
    HANDLE startup[]{process.h,ready.h};
    ULONG client=0;
    if (!process.valid() || WaitForMultipleObjects(2,startup,FALSE,4000)!=WAIT_OBJECT_0+1 ||
        !GetNamedPipeClientProcessId(pipe.h,&client) || client!=GetProcessId(process.h)) {
        SetEvent(stop.h);
        return false;
    }
    state=Code::Pending;
    return true;
}

CpuHeat HeatClient::sample() {
    if (state!=Code::Pending) return {ThermalState::NativeError,{},0,DWORD(state)};
    if (!process.valid() || WaitForSingleObject(process.h,0)!=WAIT_TIMEOUT)
        return {ThermalState::NativeError,{},0,DWORD(Code::Channel)};
    // A late response must be drained before a new request. Never queue work
    // behind a stalled driver or extend the lifetime of an expired reading.
    if (pending) {
        if (WaitForSingleObject(ready.h,0)!=WAIT_OBJECT_0)
            return {ThermalState::NativeError,{},0,DWORD(Code::Busy)};
        native::Reading late{};
        DWORD bytes=0;
        if (!ReadFile(pipe.h,&late,sizeof(late),&bytes,nullptr) || bytes!=sizeof(late))
            return {ThermalState::NativeError,{},0,DWORD(Code::Channel)};
        sequence=late.sequence;
    }
    if (!SetEvent(request.h)) return {ThermalState::NativeError,{},0,DWORD(Code::Channel)};
    pending=true;
    HANDLE wait[]{process.h,ready.h};
    if (WaitForMultipleObjects(2,wait,FALSE,120)!=WAIT_OBJECT_0+1)
        return {ThermalState::NativeError,{},0,DWORD(Code::Busy)};
    pending=false;
    native::Reading r{};
    DWORD n=0;
    if (!ReadFile(pipe.h,&r,sizeof(r),&n,nullptr) || n!=sizeof(r) || r.sequence<=sequence)
        return {ThermalState::NativeError,{},0,DWORD(Code::Channel)};
    sequence=r.sequence;
    auto now=qpc();
    if (r.timestamp>now || now-r.timestamp>=2*frequency()) return {ThermalState::Stale};
    if (r.code!=Code::IntelPackage && r.code!=Code::AmdControl)
        return {ThermalState::NativeError,{},0,DWORD(r.code),r.signature,sequence};
    if (r.milliC<=0 || r.milliC>150000) return {ThermalState::Invalid};
    return {r.code==Code::IntelPackage?ThermalState::NativePackage:ThermalState::Control,
            r.milliC/1000.,r.timestamp+4*frequency(),DWORD(r.code),r.signature,sequence};
}

const wchar_t* nativeStatus(DWORD error) {
    switch (Code(error)) {
    case Code::Unsupported: return L"CPU 型号或封装热管理能力未适配";
    case Code::Topology: return L"CPU 拓扑或线程亲和性不支持";
    case Code::Driver: return L"需要已验证的 PawnIO 2.2.0 x64 官方受限版";
    case Code::Library: return L"PawnIOLib 安装、哈希或接口版本不匹配";
    case Code::Module: return L"温度模块缺失、校验失败或驱动拒绝加载";
    case Code::Access: return L"无法打开 PawnIO 或 PCI 互斥量";
    case Code::Read: return L"传感器读取失败";
    case Code::Invalid: return L"传感器未就绪或温度字段无效";
    case Code::Busy: return L"等待下一次有效采样";
    case Code::Denied: return L"已取消本次授权";
    default: return L"助手已退出或连接失败，请从托盘重新启动";
    }
}
}
