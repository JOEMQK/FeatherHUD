#include "cpu_heat.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <string_view>

namespace hud {
namespace sm2 {
namespace {
struct Handle {
    HANDLE value;
    ~Handle() { if (value) CloseHandle(value); }
};
struct View {
    const char* data;
    View(HANDLE file,size_t size) :
        data(static_cast<const char*>(MapViewOfFile(file,FILE_MAP_READ,0,0,size))) {}
    ~View() { if (data) UnmapViewOfFile(data); }
};
struct Lock {
    HANDLE mutex;
    ~Lock() { ReleaseMutex(mutex); }
};

// SM2 uses packed fields. Keep all offsets and strides in a local copy
// validated against the exact length requested from MapViewOfFile.
template<class T> T field(const char* p) {
    T v;
    std::memcpy(&v,p,sizeof(v));
    return v;
}
std::string_view label(const char* p,size_t limit=128) {
    auto end=static_cast<const char*>(std::memchr(p,0,limit));
    return end ? std::string_view(p,size_t(end-p)) : std::string_view{};
}
struct Section {
    uint32_t offset, stride, count;
    uint64_t end() const { return offset+uint64_t(stride)*count; }
};
static_assert(sizeof(Section)==12);
constexpr uint32_t active=0x53695748; // HWiS
CpuHeat unavailable() {
    return {GetLastError()==ERROR_ACCESS_DENIED ? ThermalState::Denied : ThermalState::Missing};
}
bool celsius(std::string_view unit) {
    return unit=="C" || unit=="°C" || unit=="℃" || unit=="\xb0" "C" || unit=="\xa1\xe6";
}
}

CpuHeat read(const wchar_t* mapping,const wchar_t* mutex) {
    using enum ThermalState;
    Handle file{OpenFileMappingW(FILE_MAP_READ,FALSE,mapping)};
    if (!file.value) return unavailable();
    Handle gate{OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,mutex)};
    if (!gate.value) return unavailable();
    DWORD wait=WaitForSingleObject(gate.value,2);
    if (wait==WAIT_ABANDONED) { ReleaseMutex(gate.value); return {Invalid}; }
    if (wait!=WAIT_OBJECT_0) return {Busy};
    Lock unlock{gate.value};
    View header(file.value,44);
    if (!header.data) return {Invalid};
    auto h=header.data;
    if (field<uint32_t>(h)!=active) return {Stale};
    auto version=field<uint32_t>(h+4);
    auto stamp=field<int64_t>(h+12);
    auto sensors=field<Section>(h+20);
    auto readings=field<Section>(h+32);
    if ((version!=1 && version!=2) || sensors.offset<44 || sensors.stride<264 ||
        readings.stride<316 || sensors.end()>readings.offset ||
        readings.end()>16*1024*1024 || sensors.count>4096 || readings.count>16384) return {Invalid};
    auto now=std::time(nullptr);
    if (stamp<=0 || stamp>now || now-stamp>=5) return {Stale};
    View view(file.value,size_t(readings.end()));
    if (!view.data) return {Invalid};
    CpuHeat result{Unsupported};
    for (uint32_t i=0;i<readings.count;++i) {
        auto r=view.data+readings.offset+size_t(i)*readings.stride;
        if (field<uint32_t>(r)!=1) continue; // temperature
        auto index=field<uint32_t>(r+4);
        if (index>=sensors.count) return {Invalid};
        auto sensor=view.data+sensors.offset+size_t(index)*sensors.stride;
        auto group=label(sensor+8);
        auto name=label(r+12); // factory label, never a user alias
        if (!group.starts_with("CPU [#0]:")) continue;
        bool package=group.find("Intel")!=group.npos && group.ends_with(": DTS") && name=="CPU Package";
        bool die=group.find("AMD")!=group.npos && group.ends_with(": Enhanced") && name=="CPU Die (average)";
        if (!package && !die) continue;
        if (result.degrees) return {Ambiguous};
        auto unit=version==2 && readings.stride>=460 ? label(r+444,16) : std::string_view{};
        if (unit.empty()) unit=label(r+268,16);
        double value=field<double>(r+284);
        if (!celsius(unit) || !std::isfinite(value) || value<=0 || value>150) return {Invalid};
        result={package ? Package : Die,value,qpc()+std::min<int64_t>(4,5-(now-stamp))*frequency(),
                field<DWORD>(sensor),field<DWORD>(sensor+4),field<DWORD>(r+8)};
    }
    if (field<uint32_t>(view.data)!=active || field<int64_t>(view.data+12)!=stamp) return {Busy};
    return result;
}
}

CpuHeat hwinfoHeat() {
    return sm2::read(L"Global\\HWiNFO_SENS_SM2",L"Global\\HWiNFO_SM2_MUTEX");
}

const wchar_t* thermalStatus(ThermalState state) {
    using enum ThermalState;
    switch (state) {
    case Waiting: return L"等待采样";
    case Authorize: return L"请在托盘选择 CPU 温度来源 → 启动 PawnIO 助手";
    case NativeError: return L"PawnIO 采集助手异常";
    case NativePackage: return L"PawnIO · Intel DTS · CPU Package";
    case Control: return L"PawnIO · AMD Tctl（控制温度，非 Tdie）";
    case Missing: return L"未发现共享数据。请在 HWiNFO 的传感器模式中启用 Shared Memory Support";
    case Denied: return L"无权访问 HWiNFO 共享数据";
    case Busy: return L"HWiNFO 正在更新，等待下次采样";
    case Invalid: return L"数据格式、温度值或单位无效，请确认使用摄氏度";
    case Stale: return L"数据停止更新，请检查共享时限和轮询间隔";
    case Unsupported: return L"CPU #0 未找到 DTS 封装温度或 AMD 芯片平均温度";
    case Ambiguous: return L"多个传感器匹配，已暂停显示";
    case Package: return L"HWiNFO · CPU #0 · DTS · CPU Package";
    case Die: return L"HWiNFO · CPU #0 · CPU Die (average)";
    }
    return L"未知状态";
}
}
