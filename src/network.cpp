#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <objbase.h>
#include "network.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>
#include <tuple>

namespace hud {
namespace {
bool online(const MIB_IF_ROW2& row) {
    return row.OperStatus==IfOperStatusUp && row.AdminStatus!=NET_IF_ADMIN_STATUS_DOWN &&
        row.MediaConnectState!=MediaConnectStateDisconnected;
}

// Route lookup reads local state only. Never resolve a host or probe a destination.
void defaultRoutes(NetworkList& list,const MIB_IPINTERFACE_TABLE* bindings) {
    PMIB_IPFORWARD_TABLE2 raw=nullptr;
    if (GetIpForwardTable2(AF_UNSPEC,&raw)!=NO_ERROR) return;
    std::unique_ptr<MIB_IPFORWARD_TABLE2,decltype(&FreeMibTable)> table(raw,FreeMibTable);
    for (ULONG i=0;i<raw->NumEntries;++i) {
        auto& r=raw->Table[i];
        if (r.DestinationPrefix.PrefixLength || r.Loopback || !r.ValidLifetime) continue;
        auto it=std::find_if(list.begin(),list.end(),[&](const auto& n){return n.luid==r.InterfaceLuid.Value;});
        if (it==list.end() || !it->online) continue;
        uint64_t cost=(uint64_t{1}<<32)+r.Metric;
        if (bindings) for (ULONG j=0;j<bindings->NumEntries;++j) {
            auto& ip=bindings->Table[j];
            if (ip.InterfaceLuid.Value==it->luid && ip.Family==r.DestinationPrefix.Prefix.si_family) {
                cost=uint64_t(r.Metric)+ip.Metric;
                break;
            }
        }
        it->metric=std::min(it->metric,cost);
    }
}

void CALLBACK interfaceChanged(void* context,PMIB_IPINTERFACE_ROW,MIB_NOTIFICATION_TYPE) {
    static_cast<std::atomic<bool>*>(context)->store(true,std::memory_order_relaxed);
}
void CALLBACK routeChanged(void* context,PMIB_IPFORWARD_ROW2 row,MIB_NOTIFICATION_TYPE) {
    if (!row || !row->DestinationPrefix.PrefixLength)
        static_cast<std::atomic<bool>*>(context)->store(true,std::memory_order_relaxed);
}
}

size_t selectNetwork(const NetworkList& list,const std::wstring& key) {
    auto rank=[](const NetworkInterface& n) {
        const bool routed=n.metric!=UINT64_MAX;
        int priority=routed ? (n.physical?0:1) : (n.physical?2:3);
        return std::tuple(priority,n.metric,std::wstring_view(n.key));
    };
    size_t best=SIZE_MAX;
    for (size_t i=0;i<list.size();++i) {
        const auto& n=list[i];
        if (!key.empty()) {
            if (!_wcsicmp(n.key.c_str(),key.c_str())) return i;
            continue;
        }
        if (!n.online || (!n.physical && !n.tunnel && n.metric==UINT64_MAX)) continue;
        if (best==SIZE_MAX || rank(n)<rank(list[best])) best=i;
    }
    return best;
}

void networkDelta(NetworkSample& s,NetworkCounters next,uint64_t hz) {
    auto prev=s.counters;
    s.invalidate(NetworkState::Baseline);
    s.counters=next;
    if (!prev.at || prev.luid!=next.luid) return;
    if (!hz || next.at<=prev.at || next.at-prev.at>3*hz ||
        next.received<prev.received || next.sent<prev.sent) {
        s.state=NetworkState::Reset;
        return;
    }
    double scale=double(hz)/double(next.at-prev.at);
    // Subtract first to retain small increments even above 2^53 cumulative bytes.
    s.download=double(next.received-prev.received)*scale;
    s.upload=double(next.sent-prev.sent)*scale;
    s.state=NetworkState::Ready;
}

Network::Network(const std::wstring& selected):key(selected) {
    if (NotifyIpInterfaceChange(AF_UNSPEC,interfaceChanged,&dirty,FALSE,&interfaces)!=NO_ERROR)
        interfaces=nullptr;
    if (key.empty() && NotifyRouteChange2(AF_UNSPEC,routeChanged,&dirty,FALSE,&routes)!=NO_ERROR)
        routes=nullptr;
}
Network::~Network() {
    if (routes) CancelMibChangeNotify2(routes);
    if (interfaces) CancelMibChangeNotify2(interfaces);
}

bool Network::refresh(NetworkSample& s,ULONGLONG now) {
    refreshAt=now+5000;
    PMIB_IF_TABLE2 raw=nullptr;
    if (GetIfTable2(&raw)!=NO_ERROR) {
        s.interfaces.reset(); s.selected=SIZE_MAX;
        s.invalidate(NetworkState::Error);
        return false;
    }
    std::unique_ptr<MIB_IF_TABLE2,decltype(&FreeMibTable)> table(raw,FreeMibTable);
    PMIB_IPINTERFACE_TABLE ip=nullptr;
    if (GetIpInterfaceTable(AF_UNSPEC,&ip)!=NO_ERROR) ip=nullptr;
    std::unique_ptr<MIB_IPINTERFACE_TABLE,decltype(&FreeMibTable)> bindings(ip,FreeMibTable);
    auto list=std::make_shared<NetworkList>();
    for (ULONG i=0;i<raw->NumEntries;++i) {
        const auto& r=raw->Table[i];
        if (!r.InterfaceLuid.Value || r.Type==IF_TYPE_SOFTWARE_LOOPBACK ||
            r.AccessType==NET_IF_ACCESS_LOOPBACK || r.InterfaceAndOperStatusFlags.FilterInterface ||
            r.InterfaceGuid==GUID{}) continue;
        // Skip internal miniports without an IPv4 or IPv6 binding. Keep disconnected
        // adapters that still have a binding, including virtual and tunnel interfaces.
        if (ip && std::none_of(ip->Table,ip->Table+ip->NumEntries,[&](const auto& binding) {
            return binding.InterfaceLuid.Value==r.InterfaceLuid.Value;
        })) continue;
        wchar_t guid[39]{};
        if (!StringFromGUID2(r.InterfaceGuid,guid,39)) continue;
        bool tunnel=r.Type==IF_TYPE_PPP || r.Type==IF_TYPE_TUNNEL;
        bool physical=r.InterfaceAndOperStatusFlags.HardwareInterface && !tunnel;
        list->push_back({*r.Alias?r.Alias:r.Description,guid,r.InterfaceLuid.Value,online(r),
                         physical,tunnel,UINT64_MAX,r.InterfaceGuid});
    }
    std::sort(list->begin(),list->end(),[](const auto& a,const auto& b) {
        if (a.online!=b.online) return a.online;
        if (a.physical!=b.physical) return a.physical;
        return a.name<b.name;
    });
    if (key.empty()) defaultRoutes(*list,ip);
    auto selected=selectNetwork(*list,key);
    auto* previous=s.current();
    if (selected==SIZE_MAX || !previous || previous->key!=(*list)[selected].key)
        s.invalidate(NetworkState::Baseline);
    s.interfaces=std::move(list);
    s.selected=selected;
    auto* target=s.current();
    if (!target || !target->online) {
        s.invalidate(!target && !key.empty()?NetworkState::Missing:NetworkState::Offline);
        return false;
    }
    refreshAt=now+((interfaces && (routes || !key.empty()))?60000:5000);
    return true;
}

void Network::sample(NetworkSample& s) {
    auto now=GetTickCount64();
    bool rescan=dirty.exchange(false,std::memory_order_relaxed) || now>=refreshAt;
    if (!rescan && (s.state==NetworkState::Error || s.state==NetworkState::Offline)) return;
    if (rescan && !refresh(s,now)) return;
    for (;;) {
        auto* target=s.current();
        if (!target || !target->online) return;
        MIB_IF_ROW2 row{};
        row.InterfaceLuid.Value=target->luid;
        auto error=GetIfEntry2(&row);
        auto at=qpc();
        if (!error && row.InterfaceLuid.Value==target->luid && online(row) &&
            row.InterfaceGuid==target->guid &&
            row.InOctets!=UINT64_MAX && row.OutOctets!=UINT64_MAX) {
            networkDelta(s,{target->luid,at,row.InOctets,row.OutOctets},frequency());
            return;
        }
        s.invalidate(error || online(row)?NetworkState::Error:NetworkState::Offline);
        if (rescan) { refreshAt=now+5000; return; }
        if (!refresh(s,now)) return;
        rescan=true; // at most one failover attempt on this tick
    }
}

const wchar_t* networkStatus(NetworkState state) {
    switch (state) {
    case NetworkState::Offline: return L"网卡未连接";
    case NetworkState::Missing: return L"找不到指定网卡";
    case NetworkState::Error: return L"无法读取网卡计数器";
    case NetworkState::Baseline: return L"等待第二次采样";
    case NetworkState::Reset: return L"重新建立采样基线";
    case NetworkState::Ready: return L"正在采集";
    case NetworkState::Stale: return L"数据已过期";
    default: return L"等待采样";
    }
}

std::wstring formatBytes(double bytes,bool perSecond) {
    constexpr const wchar_t* units[]{L"B",L"KB",L"MB",L"GB",L"TB",L"PB",L"EB"};
    if (!std::isfinite(bytes) || bytes<0) return L"--";
    unsigned index=0;
    while (bytes>=999.5 && index<(perSecond?3u:6u)) { bytes/=1000; ++index; }
    wchar_t result[48]{};
    int precision=!index || bytes>=99.95 ? 0 : bytes>=9.995 ? 1 : 2;
    swprintf_s(result,L"%.*f %ls%ls",precision,bytes,units[index],perSecond?L"/s":L"");
    return result;
}

std::wstring NetworkSample::text(NetworkMetric metric) const {
    if (!counters.at) return L"--";
    switch (metric) {
    case NetworkMetric::Download: return download?formatBytes(*download,true):L"--";
    case NetworkMetric::Upload: return upload?formatBytes(*upload,true):L"--";
    case NetworkMetric::Received: return formatBytes(double(counters.received),false);
    case NetworkMetric::Sent: return formatBytes(double(counters.sent),false);
    }
    return L"--";
}
}
