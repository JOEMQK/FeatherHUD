#pragma once
#include "therm_client.hpp"
#include "network.hpp"
#include <algorithm>
#include <thread>
#include <mutex>

namespace hud {
constexpr UINT updated = WM_APP+1;

// A single replaceable request and a single coalesced result, protected by the same lock.
class Worker {
    struct Request {
        Settings settings;
        std::shared_ptr<HeatClient> client;
        bool enabled = false;
        DWORD pid = 0;
        uint64_t creation = 0;
        unsigned generation = 0;
        unsigned retry = 0;
    };
    HWND owner;
    HANDLE changed = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HANDLE stop = CreateEventW(nullptr,TRUE,FALSE,nullptr);
    HANDLE timer = CreateWaitableTimerW(nullptr,FALSE,nullptr);
    std::mutex mutex;
    Request requested;
    Snapshot result;
    std::vector<Adapter> cards;
    bool queued = false;
    std::thread thread;

    void publish(const Request& r,const Snapshot& s) {
        std::lock_guard lock(mutex);
        if (requested.generation != r.generation) return;
        result = s;
        if (!queued) queued = !!PostMessageW(owner,updated,r.generation,0);
    }

    void run() {
        Request active;
        Snapshot s;
        Cpu cpu;
        std::unique_ptr<Gpu> gpu;
        std::unique_ptr<Network> network;
        std::unique_ptr<Frames> frames;
        ULONGLONG nextUsage=0, nextTemp=0, nextFps=0, nextHeat=0;
        for (;;) {
            HANDLE handles[]{stop,changed,frames ? frames->process() : timer,timer};
            unsigned count = frames ? 4 : 3;
            bool usage=active.enabled && active.settings.hasUsage();
            bool temp=active.enabled && active.settings.temperature;
            auto tick=GetTickCount64();
            bool heat=active.enabled && active.settings.cpuTemperature &&
                (active.settings.useHwinfo || active.client);
            auto due=std::min({usage?nextUsage:ULLONG_MAX, temp?nextTemp:ULLONG_MAX,
                               heat?nextHeat:ULLONG_MAX, frames?nextFps:ULLONG_MAX});
            if (due == ULLONG_MAX) --count;
            else {
                LARGE_INTEGER delay{};
                delay.QuadPart = due<=tick ? -1 : -LONGLONG(due-tick)*10000;
                if (!SetWaitableTimerEx(timer,&delay,0,nullptr,nullptr,nullptr,35)) return;
            }
            auto which=WaitForMultipleObjects(count,handles,FALSE,INFINITE);
            if (which==WAIT_FAILED || which==0) break;
            if (which==1) {
                Request r;
                { std::lock_guard lock(mutex); r=requested; }
                auto& a=active.settings;
                auto& b=r.settings;
                const bool reset=active.enabled!=r.enabled || active.retry!=r.retry;
                const bool changeGpu=reset || a.adapter!=b.adapter || a.usage!=b.usage || a.temperature!=b.temperature;
                const bool changeFps=reset || active.pid!=r.pid || active.creation!=r.creation || a.mode!=b.mode || a.fps!=b.fps;
                if (changeGpu) {
                    { std::lock_guard lock(mutex); cards.clear(); }
                    gpu.reset();
                    s.gpuStatus.clear();
                    s.usage.reset();
                    s.temperature.reset();
                    if (r.enabled && (b.usage || b.temperature)) gpu=std::make_unique<Gpu>();
                    nextUsage=nextTemp=0;
                }
                if (reset || a.cpu!=b.cpu) { cpu=Cpu{}; s.cpu.reset(); nextUsage=0; }
                if (reset || a.ram!=b.ram) {
                    s.ram.reset();
                    s.ramAt=0;
                    if (!a.hasUsage() && b.ram) nextUsage=0;
                }
                if (reset || a.hasNetwork()!=b.hasNetwork() || a.networkKey!=b.networkKey) {
                    network.reset();
                    s.network={};
                    if (r.enabled && b.hasNetwork()) {
                        network=std::make_unique<Network>(b.networkKey);
                        if (!a.hasUsage()) nextUsage=0;
                    }
                }
                if (reset || a.cpuTemperature!=b.cpuTemperature || a.useHwinfo!=b.useHwinfo || active.client!=r.client) {
                    s.heat={}; nextHeat=0;
                    if (b.cpuTemperature && !b.useHwinfo && !r.client) s.heat.state=ThermalState::Authorize;
                }
                if (changeFps) {
                    frames.reset();
                    s.fps.reset();
                    s.lastFrame=s.chain=s.buffers=s.lost=s.presentMode=0;
                    s.pid=b.fps ? r.pid : 0;
                    s.frameStatus=b.fps ? L"等待目标窗口" : L"已关闭";
                    if (r.enabled && b.fps && r.pid) {
                        frames=std::make_unique<Frames>();
                        DWORD error=r.creation ? frames->start(r.pid,b.mode,r.creation) : ERROR_ACCESS_DENIED;
                        if (error) {
                            frames.reset();
                            s.frameStatus=error==ERROR_ACCESS_DENIED ? L"无权访问目标或 ETW" :
                                error==ERROR_ALREADY_EXISTS ? L"ETW 会话同名冲突" :
                                L"采集启动失败，错误码 "+std::to_wstring(error);
                        } else {
                            s.frameStatus=L"等待帧事件";
                            nextFps=GetTickCount64()+500;
                        }
                    }
                }
                active=std::move(r);
                if (!active.enabled) continue;
            }
            tick=GetTickCount64();
            auto &cfg=active.settings;
            bool doUsage=cfg.hasUsage() && tick>=nextUsage;
            bool doTemp=cfg.temperature && tick>=nextTemp;
            if (frames && (tick>=nextFps || which==2)) {
                if (!frames->poll(s)) { frames.reset(); s.buffers=0; }
                nextFps=tick+500;
            }
            if (doUsage && cfg.cpu) { s.cpu=cpu.sample(); s.cpuAt=qpc(); }
            if (cfg.ram && (doUsage || !s.ramAt)) { s.ram=sampleRam(); s.ramAt=qpc(); }
            if (network && (doUsage || s.network.state==NetworkState::Waiting))
                network->sample(s.network);
            if (gpu && ((doUsage && cfg.usage) || doTemp)) {
                gpu->sample(cfg,doUsage,doTemp,s);
                std::lock_guard lock(mutex);
                cards=gpu->available();
            }
            auto advance=[tick](ULONGLONG& deadline,ULONGLONG period) {
                deadline=(!deadline || tick-deadline>=period ? tick : deadline)+period;
            };
            if (cfg.cpuTemperature && (cfg.useHwinfo || active.client) && tick>=nextHeat) {
                s.heat=cfg.useHwinfo?hwinfoHeat():active.client->sample();
                bool absent=s.heat.state==ThermalState::Missing || s.heat.state==ThermalState::Denied;
                advance(nextHeat,absent?10000:2000);
            }
            if (doTemp) advance(nextTemp,2000);
            if (doUsage) advance(nextUsage,1000);
            publish(active,s);
        }
    }
public:
    explicit Worker(HWND hwnd) : owner(hwnd) {}
    bool start() {
        if (!changed || !stop || !timer) return false;
        thread=std::thread([this]{ run(); });
        return true;
    }
    ~Worker() {
        if (stop) SetEvent(stop);
        if (thread.joinable()) thread.join();
        for (auto h : {changed,stop,timer}) if(h) CloseHandle(h);
    }
    void update(const Settings& s, bool enabled, DWORD pid, bool retry, uint64_t creation=0,
                std::shared_ptr<HeatClient> client={}) {
        std::lock_guard lock(mutex);
        requested.settings=s;
        requested.client=std::move(client);
        requested.enabled=enabled;
        requested.pid=pid;
        requested.creation=creation;
        requested.retry+=unsigned(retry || !enabled);
        ++requested.generation;
        queued=false;
        SetEvent(changed);
    }
    std::vector<Adapter> adaptersForMenu() {
        std::lock_guard lock(mutex);
        return cards;
    }
    bool receive(unsigned generation,Snapshot& s) {
        std::lock_guard lock(mutex);
        if (generation!=requested.generation || !queued) return false;
        queued=false;
        s=result;
        return true;
    }
};
}
