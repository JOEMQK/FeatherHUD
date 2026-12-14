#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace native {
enum class Code : DWORD { Pending, IntelPackage, AmdControl, Unsupported, Topology,
    Driver, Library, Module, Access, Read, Invalid, Busy, Channel, Denied };
struct Reading {
    Code code=Code::Pending;
    DWORD sequence=0;
    uint64_t timestamp=0;
    int32_t milliC=0;
    DWORD signature=0;
};
static_assert(sizeof(Reading)==24);

struct Handle {
    HANDLE h=nullptr;
    Handle()=default;
    explicit Handle(HANDLE value):h(value) {}
    Handle(const Handle&)=delete;
    ~Handle(){ if (valid()) CloseHandle(h); }
    bool valid() const { return h && h!=INVALID_HANDLE_VALUE; }
};
inline std::wstring executableDir() {
    wchar_t path[MAX_PATH]{};
    auto n=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if (!n || n>=MAX_PATH) return {};
    auto p=wcsrchr(path,L'\\');
    return p ? std::wstring(path,size_t(p+1-path)) : std::wstring{};
}
inline uint64_t ticks() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}
struct Names {
    std::wstring key, pipe, request, ready, stop;
    Names(DWORD pid,uint64_t nonce) {
        key=std::to_wstring(pid)+L"-"+std::to_wstring(nonce);
        auto prefix=L"Local\\FeatherHUD."+key;
        pipe=L"\\\\.\\pipe\\FeatherHUD."+key;
        request=prefix+L".sample";
        ready=prefix+L".ready";
        stop=prefix+L".stop";
    }
};
}
