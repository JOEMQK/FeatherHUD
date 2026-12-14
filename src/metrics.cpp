#include "hud.hpp"
#include <initguid.h>
#include <dxcore.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <wrl/client.h>
#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace hud {
Value physicalMemoryPercent(uint64_t total, uint64_t available) {
    if (!total || available > total) return {};
    return 100.0 * double(total - available) / double(total);
}

Value sampleRam() {
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (!GlobalMemoryStatusEx(&memory)) return {};
    return physicalMemoryPercent(memory.ullTotalPhys, memory.ullAvailPhys);
}

Value cpuDelta(CpuTimes a, CpuTimes b) {
    if (a.kernel > b.kernel || a.user > b.user || a.idle > b.idle) return {};
    auto idle = b.idle - a.idle;
    auto total = (b.kernel - a.kernel) + (b.user - a.user);
    if (!total || idle > total) return {};
    return 100.0 * (total - idle) / total;
}
Value Cpu::sample() {
    FILETIME i,k,u;
    if (GetActiveProcessorGroupCount() > 1 || !GetSystemTimes(&i,&k,&u)) {
        previous.reset();
        return {};
    }
    auto ticks = [](FILETIME t) { return (uint64_t(t.dwHighDateTime)<<32) | t.dwLowDateTime; };
    CpuTimes now{ticks(i),ticks(k),ticks(u)};
    Value result;
    if (previous) result = cpuDelta(*previous,now);
    previous = now;
    return result;
}
std::vector<Adapter> adapters() {
    ComPtr<IDXCoreAdapterFactory> factory;
    ComPtr<IDXCoreAdapterList> list;
    std::vector<Adapter> result;
    if (FAILED(DXCoreCreateAdapterFactory(IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateAdapterList(1,&DXCORE_ADAPTER_ATTRIBUTE_D3D11_GRAPHICS,IID_PPV_ARGS(&list)))) return result;
    for (UINT i=0; i<list->GetAdapterCount(); ++i) {
        ComPtr<IDXCoreAdapter> a;
        if (FAILED(list->GetAdapter(i,IID_PPV_ARGS(&a)))) continue;
        using Prop=DXCoreAdapterProperty;
        bool hardware=false;
        LUID id{};
        DXCoreHardwareID desc{};
        if (FAILED(a->GetProperty(Prop::IsHardware,&hardware)) || !hardware ||
            FAILED(a->GetProperty(Prop::InstanceLuid,&id)) || FAILED(a->GetProperty(Prop::HardwareID,&desc))) continue;
        wchar_t name[256]{};
        size_t length=0;
        if (SUCCEEDED(a->GetPropertySize(Prop::DriverDescription,&length)) && length && length<=4096) {
            std::string utf8(length,'\0');
            if (SUCCEEDED(a->GetProperty(Prop::DriverDescription,length,utf8.data())))
                MultiByteToWideChar(CP_UTF8,0,utf8.c_str(),-1,name,256);
        }
        if (!name[0]) swprintf_s(name,L"GPU %04x:%04x",desc.vendorID,desc.deviceID);
        wchar_t key[64];
        swprintf_s(key,L"%04x-%04x-%08x-%08x%08x",desc.vendorID,desc.deviceID,desc.subSysID,
                   unsigned(id.HighPart),unsigned(id.LowPart));
        D3DKMT_OPENADAPTERFROMLUID open{};
        open.AdapterLuid = id;
        if (D3DKMTOpenAdapterFromLuid(&open)>=0) {
            D3DKMT_ADAPTERTYPE type{};
            D3DKMT_QUERYADAPTERINFO query{open.hAdapter,KMTQAITYPE_ADAPTERTYPE,&type,sizeof(type)};
            bool skip = D3DKMTQueryAdapterInfo(&query)>=0 &&
                (!type.RenderSupported || type.IndirectDisplayDevice || type.SoftwareDevice);
            D3DKMT_ADAPTERADDRESS addr{};
            query = {open.hAdapter,KMTQAITYPE_ADAPTERADDRESS,&addr,sizeof(addr)};
            if (!skip && D3DKMTQueryAdapterInfo(&query)>=0 && addr.BusNumber < 256 &&
                addr.DeviceNumber < 32 && addr.FunctionNumber < 8) {
                swprintf_s(key,L"%04x-%04x-%08x-%u.%u.%u",desc.vendorID,desc.deviceID,desc.subSysID,
                           addr.BusNumber,addr.DeviceNumber,addr.FunctionNumber);
            }
            D3DKMT_CLOSEADAPTER close{open.hAdapter};
            D3DKMTCloseAdapter(&close);
            if (skip) continue;
        }
        result.push_back({name,key,id});
    }
    return result;
}
struct Gpu::Impl {
    ComPtr<IDXCoreAdapter1> core;
    D3DKMT_HANDLE kmt = 0;
    std::vector<uint64_t> previous;
    uint64_t last = 0;
    std::wstring status;
    std::vector<Adapter> list;
    ~Impl() {
        if (kmt) {
            D3DKMT_CLOSEADAPTER close{kmt};
            D3DKMTCloseAdapter(&close);
        }
    }

    void open(const Settings& cfg) {
        list = adapters();
        auto it = std::find_if(list.begin(),list.end(),[&](auto& item){
            return cfg.adapter.empty() ? list.size()==1 : item.key==cfg.adapter;
        });
        if (it == list.end()) { status = list.empty()?L"未发现支持的显卡":L"请在托盘中选择显卡"; return; }
        if (std::count_if(list.begin(),list.end(),[&](auto& a){ return it->key==a.key; })!=1) {
            status = L"显卡标识不唯一";
            return;
        }
        status = it->name;
        ComPtr<IDXCoreAdapterFactory> factory;
        if (SUCCEEDED(DXCoreCreateAdapterFactory(IID_PPV_ARGS(&factory)))) {
            factory->GetAdapterByLuid(it->luid, IID_PPV_ARGS(&core));
        }
        if (core) {
            uint32_t count = 0;
            if (SUCCEEDED(core->GetProperty(DXCoreAdapterProperty::PhysicalAdapterCount,&count)) && count>1) {
                status += L" · 暂不支持链接的物理卡";
                core.Reset();
                return;
            }
            if (cfg.usage && core->IsQueryStateSupported(DXCoreAdapterState::AdapterEngineRunningTimeMicroseconds)) {
                uint32_t physical = 0, engines = 0;
                if (SUCCEEDED(core->GetPropertyWithInput(DXCoreAdapterProperty::AdapterEngineCount,&physical,&engines))
                    && engines && engines<=128) previous.resize(engines);
            }
        }
        if (cfg.usage && previous.empty()) status += L" · 无引擎计数";
        if (cfg.temperature) {
            D3DKMT_OPENADAPTERFROMLUID open{};
            open.AdapterLuid = it->luid;
            if (D3DKMTOpenAdapterFromLuid(&open)>=0) kmt = open.hAdapter;
        }
    }

    Value temperature() const {
        if (!kmt) return {};
        D3DKMT_ADAPTER_PERFDATA info{};
        D3DKMT_QUERYADAPTERINFO query{kmt,KMTQAITYPE_ADAPTERPERFDATA,&info,sizeof(info)};
        if (D3DKMTQueryAdapterInfo(&query)<0 || !info.Temperature || info.Temperature>1500) return {};
        return info.Temperature/10.;
    }

    Value usage() {
        if (!core || previous.empty()) return {};
        auto now = qpc();
        uint64_t peak = 0;
        bool valid = last && now > last;
        for (uint32_t i=0; i<previous.size(); ++i) {
            DXCoreEngineQueryInput index{{0,i},0};
            uint64_t elapsed = 0;
            if (FAILED(core->QueryState(DXCoreAdapterState::AdapterEngineRunningTimeMicroseconds,
                                        &index,&elapsed))) {
                last = 0;
                return {};
            }
            if (elapsed < previous[i]) valid = false;
            else peak = std::max(peak,elapsed - previous[i]);
            previous[i] = elapsed;
        }
        auto interval = now - last;
        last = now;
        if (!valid) return {};
        double pct = double(peak) * frequency() / (double(interval) * 10000.);
        if (pct > 101.) return {};
        return std::min(pct,100.);
    }
};

Gpu::Gpu() = default;
Gpu::~Gpu() = default;
const std::vector<Adapter>& Gpu::available() const {
    static const std::vector<Adapter> empty;
    return p ? p->list : empty;
}
void Gpu::sample(const Settings& cfg, bool usageDue, bool temperatureDue, Snapshot& s) {
    if (p && p->core && !p->core->IsValid()) {
        p.reset();
        s.temperature.reset();
        s.usage.reset();
    }
    if (!p) {
        p = std::make_unique<Impl>();
        p->open(cfg);
        temperatureDue = true;
    }
    if (cfg.usage && usageDue) { s.usageAt=qpc(); s.usage=p->usage(); }
    if (cfg.temperature && temperatureDue) { s.temperatureAt=qpc(); s.temperature=p->temperature(); }
    s.gpuStatus = p->status;
    if (cfg.temperature && !s.temperature) s.gpuStatus += L" · 无主温度读数";
}
}
