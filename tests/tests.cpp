#include "rates.hpp"
#include "worker.hpp"
#include <roapi.h>
#include <cstdio>
#include <cmath>
using namespace hud;
#define CHECK(expr) do { if (!(expr)) { std::printf("FAIL %d %s\n",__LINE__,#expr); return 1; } } while(0)
static bool receive(Worker& worker, HWND hwnd, Snapshot& s, DWORD timeout) {
    auto end=GetTickCount64()+timeout;
    MSG msg{};
    while (GetTickCount64()<end) {
        while (PeekMessageW(&msg,hwnd,0,0,PM_REMOVE)) {
            if (msg.message==updated && worker.receive(unsigned(msg.wParam),s)) return true;
            DispatchMessageW(&msg);
        }
        auto now=GetTickCount64();
        if (now<end) MsgWaitForMultipleObjectsEx(0,nullptr,DWORD(end-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    return false;
}

static int integration() {
    auto window=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,L"STATIC",L"",
                                  WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(window);
    Overlay overlay;
    Snapshot s;
    Settings cfg;
    CHECK(overlay.draw(window,cfg,s,false));
    RECT r{};
    CHECK(GetWindowRect(window,&r) && r.right-r.left>100 && r.bottom-r.top>10);
    CHECK(!IsWindowVisible(window));
    cfg.background=60;
    cfg.opacity=30;
    cfg.font=24;
    s.fps=60.;
    CHECK(overlay.draw(window,cfg,s,true));
    cfg.received=cfg.sent=true;
    s.network.counters={1,qpc(),20000000000,13000000000};
    s.network.download=1.5e9; s.network.upload=512000;
    CHECK(overlay.draw(window,cfg,s,false));
    cfg.fps=cfg.usage=cfg.temperature=cfg.cpuTemperature=false;
    cfg.download=cfg.upload=cfg.received=cfg.sent=false;
    {
        Worker worker(window);
        CHECK(worker.start());
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.cpu);
        CHECK(s.ram && s.ramAt && *s.ram>=0 && *s.ram<=100);
        CHECK(receive(worker,window,s,2500) && s.cpuAt);
        if (GetActiveProcessorGroupCount()==1) CHECK(s.cpu && *s.cpu>=0 && *s.cpu<=100);
        worker.update(cfg,false,0,false);
        CHECK(!receive(worker,window,s,1300));
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.cpu);
        cfg.cpu=false;
        CHECK(cfg.any() && cfg.ram);
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.cpu && s.ram);
        auto stamp=s.ramAt;
        CHECK(receive(worker,window,s,2500) && s.ramAt>stamp && s.ram);
        std::printf("RAM only: %.2f%%\n",*s.ram);
        CHECK(overlay.draw(window,cfg,s,false));
        cfg.ram=false;
        CHECK(!cfg.any());
        cfg.cpuTemperature=true;
        CHECK(cfg.any());
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.cpu && !s.ram && !s.ramAt);
        CHECK(!s.heat.degrees && s.heat.state==ThermalState::Authorize);
        CHECK(overlay.draw(window,cfg,s,false));
        cfg.useHwinfo=true;
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && s.heat.state!=ThermalState::Authorize);
        cfg.useHwinfo=false;
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.heat.degrees && s.heat.state==ThermalState::Authorize);
        CHECK(overlay.draw(window,cfg,s,false));
        cfg.cpuTemperature=false;
        cfg.download=true;
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2500) && !s.network.download && s.network.state!=NetworkState::Waiting);
        CHECK(overlay.draw(window,cfg,s,false));
        CHECK(receive(worker,window,s,2500));
        if (s.network.state==NetworkState::Ready) CHECK(s.network.download && s.network.upload);
        cfg.upload=true;
        cfg.download=false;
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000));
        CHECK(overlay.draw(window,cfg,s,false));
        worker.update(cfg,false,0,false);
        CHECK(!receive(worker,window,s,1200));
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.network.upload);
        cfg.upload=false;
        cfg.ram=true;
        worker.update(cfg,true,0,false);
        CHECK(receive(worker,window,s,2000) && !s.network.interfaces && !s.network.counters.at && !s.network.upload);
        CHECK(receive(worker,window,s,2500) && s.ram && s.network.state==NetworkState::Waiting);
    }
    CHECK(DestroyWindow(window));
    puts("Hidden layered window, text alpha, worker pause/resume OK");
    return 0;
}
int main(int argc,char** argv) {
    CHECK(SUCCEEDED(RoInitialize(RO_INIT_SINGLETHREADED)));
    struct Cleanup { ~Cleanup(){ RoUninitialize(); } } cleanup;
    if (argc > 1 && std::string(argv[1])=="--integration") return integration();
    if (argc > 1 && std::string(argv[1])=="--frames") {
        Frames frames;
        auto result=frames.start(GetCurrentProcessId(),Mode::Display);
        std::printf("ETW start %lu\n",result);
        if (result!=ERROR_SUCCESS) return int(result);
        Snapshot s;
        for (int i=0;i<12;++i) {
            Sleep(500);
            if (!frames.poll(s)) break;
            std::printf("buffers %u losses %u\n",s.buffers,s.lost);
        }
        CHECK(s.buffers && !s.fps);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--probe") {
        Gpu gpu; Cpu cpu; Snapshot s;
        auto list = adapters();
        std::printf("Adapter count %zu\n",list.size());
        Settings cfg;
        for (auto& a:list) std::printf("%ls %ls\n",a.name.c_str(),a.key.c_str());
        if (argc > 2 && size_t(atoi(argv[2])) < list.size()) cfg.adapter=list[atoi(argv[2])].key;
        for(int i=0;i<4;++i) {
            gpu.sample(cfg,true,true,s);
            std::printf("CPU %.2f hottest engine %.2f GPU sensor %.1f\n",cpu.sample().value_or(-1),
                        s.usage.value_or(-1),s.temperature.value_or(-1));
            Sleep(1000);
        }
        return 0;
    }
    Settings custom;
    custom.cpu=false;
    custom.cpuTemperature=true;
    custom.monitor=L"\\\\.\\DISPLAY2";
    custom.adapter=L"显卡";
    custom.color=RGB(12,33,101);
    custom.mode=Mode::Present;
    custom.networkKey=L"{00112233-4455-6677-8899-AABBCCDDEEFF}";
    custom.upload=false;
    custom.received=custom.sent=true;
    custom.x=-32;
    CHECK(parse(serialize(custom))==custom);
    CHECK(!Settings{}.useHwinfo);
    CHECK(Settings{}.download && Settings{}.upload && !Settings{}.received && !Settings{}.sent);
    CHECK(parse(LR"({"schemaVersion":1})").hasNetwork());
    CHECK(!parse(LR"({"schemaVersion":1,"fps":false})").hasNetwork());
    CHECK(!parse(LR"({"schemaVersion":1,"cpuTemperature":true})").useHwinfo);
    CHECK(!parse(LR"({"schemaVersion":1,"cpuTemperatureSource":"other"})").useHwinfo);
    custom.useHwinfo=true;
    CHECK(parse(serialize(custom))==custom);
    custom.cpuTemperature=false;
    custom.ram=false;
    CHECK(parse(serialize(custom))==custom);
    CHECK(parse(L"{invalid")==Settings{});
    CHECK(parse(L"{\"schemaVersion\":1,\"fontSizeDip\":100}").font==16);
    CHECK(parse(L"{\"schemaVersion\":2,\"fps\":false}").fps);
    CHECK(parse(LR"({"schemaVersion":1,"cpu":true})").ram);
    CHECK(!parse(LR"({"schemaVersion":1,"cpu":false,"fps":false,"gpuUsage":false,"gpuTemperature":false})").any());
    CHECK(!physicalMemoryPercent(0,0));
    CHECK(!physicalMemoryPercent(12,13));
    CHECK(physicalMemoryPercent(1024,1024)==0.);
    CHECK(physicalMemoryPercent(1024,0)==100.);
    CHECK(physicalMemoryPercent(32ull<<30,20ull<<30)==37.5);
    CHECK(!cpuDelta({},{}));
    CHECK(!cpuDelta({2,12,2},{1,13,5}));
    CHECK(cpuDelta({},{80,100,60}) == 50.);
    CHECK(cpuDelta({},{100,100,0}) == 0.);
    Frames frames;
    CHECK(!frames.process());
    Rate r;
    CHECK(!r.value(1,1000));
    for (int i=1;i<=120;++i) CHECK(r.push(i*10,1000));
    CHECK(r.value(1200,1000) == 100.);
    CHECK(!r.value(3200,1000));
    CHECK(r.push(1200,1000) && r.value(1200,1000) == 100.);
    CHECK(!r.push(1100,1000) && !r.value(1200,1000));
    Chains cs;
    for (int i=1;i<=120;++i) {
        cs.get(1,i,1000)->rate.push(i,1000);
        cs.get(2,i,1000)->rate.push(i,1000);
    }
    CHECK(!cs.choose(120,1000));
    for (int i=121;i<=160;++i) cs.get(1,i,1000)->rate.push(i,1000);
    CHECK(cs.choose(160,1000) && cs.choose(160,1000)->address == 1);
    puts("OK");
}
