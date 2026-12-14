#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <psapi.h>
#include <roapi.h>
#include "worker.hpp"
#include <cmath>
#include <cstdio>

using namespace hud;
#define CHECK(expr) do { if (!(expr)) { std::printf("FAIL %d %s\n",__LINE__,#expr); return 1; } } while(0)

static int unit() {
    NetworkList list{
        {L"virtual",L"vm",1,true,false,false},
        {L"VPN",L"tunnel",2,true,false,true,1},
        {L"Wi-Fi",L"wifi",3,true,true,false,25},
        {L"Ethernet",L"lan",4,true,true,false,5}};
    CHECK(selectNetwork(list,L"")==3);
    CHECK(selectNetwork(list,L"TUNNEL")==1 && selectNetwork(list,L"vm")==0);
    CHECK(selectNetwork(list,L"missing")==SIZE_MAX);
    list[3].online=false;
    CHECK(selectNetwork(list,L"")==2 && selectNetwork(list,L"lan")==3);
    list[2].online=false;
    CHECK(selectNetwork(list,L"")==1);
    list[1].online=false;
    CHECK(selectNetwork(list,L"")==SIZE_MAX);
    list[0].metric=10;
    CHECK(selectNetwork(list,L"")==0);
    NetworkSample s;
    constexpr uint64_t base=uint64_t{1}<<56;
    networkDelta(s,{1,100,base,base},1000);
    CHECK(!s.download && !s.upload && s.state==NetworkState::Baseline);
    CHECK(s.text(NetworkMetric::Received)!=L"--" && s.text(NetworkMetric::Upload)==L"--");
    networkDelta(s,{1,1350,base+5,base+1250000},1000);
    CHECK(s.download==4 && s.upload==1000000);
    networkDelta(s,{1,2350,base+5,base+1250000},1000);
    CHECK(s.download==0 && s.upload==0 && s.text(NetworkMetric::Download)==L"0 B/s");
    networkDelta(s,{1,3350,0,base+1250000},1000);
    CHECK(!s.download && !s.upload && s.state==NetworkState::Reset);
    networkDelta(s,{1,4350,42,base+1250001},1000);
    CHECK(s.download==42 && s.upload==1);
    networkDelta(s,{2,5350,50000,50000},1000);
    CHECK(!s.download && s.state==NetworkState::Baseline);
    networkDelta(s,{2,5350,60000,60000},1000);
    CHECK(!s.download && s.state==NetworkState::Reset);
    networkDelta(s,{2,5000,70000,70000},1000);
    CHECK(!s.download);
    networkDelta(s,{2,18000,90000,90000},1000);
    CHECK(!s.download);
    s.invalidate(NetworkState::Offline);
    CHECK(s.text(NetworkMetric::Sent)==L"--");
    networkDelta(s,{2,19000,90001,90001},1000);
    CHECK(!s.download);
    CHECK(formatBytes(999,true)==L"999 B/s");
    CHECK(formatBytes(1000,true)==L"1.00 KB/s");
    CHECK(formatBytes(12340,true)==L"12.3 KB/s");
    CHECK(formatBytes(1000000,true)==L"1.00 MB/s");
    CHECK(formatBytes(2500000000.,true)==L"2.50 GB/s");
    CHECK(formatBytes(1e12,false)==L"1.00 TB");
    CHECK(formatBytes(-1,true)==L"--");
    Settings cfg;
    cfg.cpu=cfg.ram=cfg.fps=cfg.usage=cfg.temperature=cfg.cpuTemperature=false;
    cfg.upload=cfg.download=false;
    CHECK(!cfg.any());
    for (auto flag:{&Settings::download,&Settings::upload,&Settings::received,&Settings::sent}) {
        cfg.*flag=true;
        CHECK(cfg.any() && cfg.hasUsage() && cfg.hasNetwork() && parse(serialize(cfg))==cfg);
        cfg.*flag=false;
    }
    puts("Network selection, isolation, actual deltas, reset, units and settings OK");
    return 0;
}

// Live, passive comparison against the legacy per-index API. The reference DWORDs
// are subtracted modulo 2^32 for each short interval, never used in production.
static int verify(ULONG manualIndex) {
    wchar_t selectedGuid[39]{};
    if (manualIndex) {
        NET_LUID requested{};
        GUID id{};
        CHECK(ConvertInterfaceIndexToLuid(manualIndex,&requested)==NO_ERROR);
        CHECK(ConvertInterfaceLuidToGuid(&requested,&id)==NO_ERROR && StringFromGUID2(id,selectedGuid,39));
    }
    Network net(selectedGuid);
    NetworkSample s;
    net.sample(s);
    CHECK(s.current() && s.counters.at);
    auto key=s.current()->key;
    NET_LUID luid{};
    luid.Value=s.counters.luid;
    MIB_IFROW ref{};
    CHECK(ConvertInterfaceLuidToIndex(&luid,&ref.dwIndex)==NO_ERROR);
    CHECK(!manualIndex || ref.dwIndex==manualIndex);
    auto initial=s.counters;
    CHECK(GetIfEntry(&ref)==NO_ERROR);
    auto refAt=qpc();
    auto initialAt=refAt;
    printf("index=%lu type=%lu physical=%d metric=%llu candidates=%zu\n",ref.dwIndex,ref.dwType,
           s.current()->physical,s.current()->metric,s.interfaces->size());
    printf("i,seconds,down_Bps,up_Bps,reference_down_Bps,reference_up_Bps,read_us,rx_delta,tx_delta,ref_rx_delta,ref_tx_delta\n");
    uint64_t rx=0,tx=0;
    unsigned exact=0,scans=0;
    std::vector<double> costs;
    for (int i=1;i<=30;++i) {
        Sleep(1000);
        auto prev=s.counters;
        auto cache=s.interfaces;
        auto before=qpc();
        net.sample(s);
        auto after=qpc();
        auto last=ref;
        CHECK(GetIfEntry(&ref)==NO_ERROR);
        auto now=qpc();
        CHECK(s.download && s.upload && s.counters.luid==luid.Value);
        if (cache!=s.interfaces) ++scans;
        double seconds=double(s.counters.at-prev.at)/frequency();
        double refSeconds=double(now-refAt)/frequency();
        refAt=now;
        double cost=(after-before)*1.e6/frequency();
        costs.push_back(cost);
        uint64_t dr=s.counters.received-prev.received,ds=s.counters.sent-prev.sent;
        DWORD rr=ref.dwInOctets-last.dwInOctets,rs=ref.dwOutOctets-last.dwOutOctets;
        CHECK(uint64_t(std::llround(*s.download*seconds))==dr && uint64_t(std::llround(*s.upload*seconds))==ds);
        if (dr==rr && ds==rs) ++exact;
        rx+=rr; tx+=rs;
        printf("%d,%.6f,%.3f,%.3f,%.3f,%.3f,%.2f,%llu,%llu,%lu,%lu\n",i,seconds,
               *s.download,*s.upload,rr/refSeconds,rs/refSeconds,cost,dr,ds,rr,rs);
    }
    std::sort(costs.begin(),costs.end());
    printf("elapsed=%.6f reference_elapsed=%.6f rx=%llu tx=%llu ref_rx=%llu ref_tx=%llu exact=%u/30 refreshes=%u p50_us=%.2f p95_us=%.2f max_us=%.2f\n",
           double(s.counters.at-initial.at)/frequency(),double(refAt-initialAt)/frequency(),
           s.counters.received-initial.received,s.counters.sent-initial.sent,rx,tx,exact,scans,
           costs[14],costs[28],costs.back());
    Network manual(key);
    NetworkSample selected;
    manual.sample(selected);
    CHECK(selected.counters.luid==luid.Value && !selected.download);
    Network missing(L"{00000000-0000-0000-0000-000000000000}");
    NetworkSample offline;
    missing.sample(offline);
    CHECK(!offline.current() && offline.state==NetworkState::Missing && !offline.counters.at);
    puts("Manual identity and no silent fallback OK");
    return 0;
}

static double cpuTime() {
    FILETIME a,b,k,u;
    GetProcessTimes(GetCurrentProcess(),&a,&b,&k,&u);
    auto ticks=[](FILETIME t){return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return (ticks(k)+ticks(u))/10000.;
}

// Fresh process for each arm. Same worker, timer, DirectWrite and layered bitmap,
// with the window kept hidden to exclude visible desktop activity.
static int measure(bool enabled) {
    auto hwnd=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,L"STATIC",L"",
        WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(hwnd);
    Settings cfg;
    cfg.fps=cfg.usage=cfg.temperature=cfg.cpuTemperature=false;
    cfg.download=cfg.upload=cfg.received=cfg.sent=enabled;
    Overlay overlay;
    Worker worker(hwnd);
    CHECK(worker.start());
    worker.update(cfg,true,0,false);
    Snapshot s;
    unsigned renders=0,valid=0;
    auto self=GetCurrentProcess();
    ULONGLONG cycles0=0,cycles1=0;
    double ms0=0;
    uint64_t begin=0,ws=0,commit=0;
    while (renders<36) {
        CHECK(MsgWaitForMultipleObjectsEx(0,nullptr,3000,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0);
        MSG m{};
        while (PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) {
            if (m.message!=updated) { DispatchMessageW(&m); continue; }
            if (!worker.receive(unsigned(m.wParam),s)) continue;
            CHECK(overlay.draw(hwnd,cfg,s,false));
            ++renders;
            if (renders==6) {
                begin=qpc(); ms0=cpuTime(); QueryProcessCycleTime(self,&cycles0);
            }
            if (renders<=6) continue;
            if (s.network.download && s.network.upload) ++valid;
            PROCESS_MEMORY_COUNTERS_EX mem{};
            CHECK(GetProcessMemoryInfo(self,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),sizeof(mem)));
            ws+=mem.WorkingSetSize; commit+=mem.PrivateUsage;
        }
    }
    QueryProcessCycleTime(self,&cycles1);
    double elapsed=double(qpc()-begin)/frequency(),ms=cpuTime()-ms0;
    unsigned n=GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    printf("net=%d seconds=%.3f updates=%u valid=%u cpu_ms=%.3f system_pct=%.5f logical=%u cycles=%llu avg_ws_B=%llu avg_private_B=%llu gdi=%lu user=%lu\n",
           enabled,elapsed,renders-6,valid,ms,ms/(10*elapsed*n),n,cycles1-cycles0,ws/30,commit/30,
           GetGuiResources(self,GR_GDIOBJECTS),GetGuiResources(self,GR_USEROBJECTS));
    CHECK(enabled?valid==30:(!valid && !s.network.interfaces && !s.network.counters.at));
    return 0;
}

int main(int argc,char** argv) {
    CHECK(SUCCEEDED(RoInitialize(RO_INIT_SINGLETHREADED)));
    struct Cleanup { ~Cleanup(){RoUninitialize();} } cleanup;
    setvbuf(stdout,nullptr,_IONBF,0);
    if (argc==1) return unit();
    if (std::string(argv[1])=="--verify") return verify(argc==3?std::stoul(argv[2]):0);
    if (std::string(argv[1])=="--off") return measure(false);
    if (std::string(argv[1])=="--on") return measure(true);
    return 2;
}
