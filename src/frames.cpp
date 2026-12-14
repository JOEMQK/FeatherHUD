#include "rates.hpp"
#include "frame_filter.hpp"
#include <PresentData/PresentMonTraceSession.hpp>
#ifdef FEATHER_BENCH_RUNTIME_ONLY
#include <PresentData/ETW/Microsoft_Windows_DXGI.h>
#include <PresentData/ETW/Microsoft_Windows_D3D9.h>
#endif
#include <thread>
#include <atomic>

namespace hud {
struct Frames::Impl {
    HANDLE target = nullptr;
    DWORD pid = 0;
    Mode mode{};
    PMTraceConsumer consumer;
    PMTraceSession trace;
    std::vector<std::shared_ptr<PresentEvent>> events;
    std::vector<ProcessEvent> processes;
    std::atomic<bool> stopped = false;
    std::thread thread;
    Chains chains;
    unsigned lost = 0, previousLoss = 0;
    uint64_t startTime = 0, lastActivity = 0;

    ~Impl() {
        if (trace.mSessionHandle) trace.Stop();
        if (thread.joinable()) thread.join();
        if (target) CloseHandle(target);
    }

    Classification consume(const PresentEvent& e) {
        return classify(e,mode,pid,startTime,[&](uint64_t t) {
            if (!t) return false;
            auto* chain = chains.get(e.SwapChainAddress, t, frequency());
            if (!chain) return false;
            chain->presentMode = unsigned(e.PresentMode);
            return chain->rate.push(t, frequency());
        });
    }
};
Frames::Frames() = default;
Frames::~Frames() = default;
HANDLE Frames::process() const { return p ? p->target : nullptr; }

DWORD Frames::start(DWORD pid, Mode mode, uint64_t expectedCreation) {
    p.reset();
    auto f = std::make_unique<Impl>();
    f->target = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!f->target) return GetLastError();
    FILETIME creation, exit, kernel, user;
    if (!GetProcessTimes(f->target, &creation, &exit, &kernel, &user)) return GetLastError();
    auto created = (uint64_t(creation.dwHighDateTime)<<32) | creation.dwLowDateTime;
    if (expectedCreation && expectedCreation != created) return ERROR_PROCESS_ABORTED;
    if (WaitForSingleObject(f->target, 0) != WAIT_TIMEOUT) return ERROR_PROCESS_ABORTED;
    f->pid = pid;
    f->mode = mode;
    f->consumer.mTrackDisplay = mode != Mode::Present;
    f->consumer.mTrackFrameType = mode != Mode::Present;
    f->consumer.mFilteredProcessIds = true;
    f->consumer.AddTrackedProcessForFiltering(pid);
    f->consumer.mDeferralTimeLimit = frequency() * 2;
    f->trace.mPMConsumer = &f->consumer;
    f->startTime = f->lastActivity = qpc();
#ifdef FEATHER_BENCH_RUNTIME_ONLY
    auto result = f->trace.Start(nullptr, L"FeatherHUD.PresentData", mode!=Mode::Present);
#else
    auto result = f->trace.Start(nullptr, L"FeatherHUD.PresentData");
#endif
    if (result != ERROR_SUCCESS) return result;
    try {
        f->thread = std::thread([self = f.get(), h = f->trace.mTraceHandle]() mutable {
            try { ProcessTrace(&h, 1, nullptr, nullptr); } catch (...) {}
            self->stopped = true;
        });
    } catch (...) { return ERROR_NOT_ENOUGH_MEMORY; }
#ifdef FEATHER_BENCH_RUNTIME_ONLY
    // Submitted FPS only needs runtime events. Do not subscribe to unrelated
    // kernel graphics traffic or pretend runtime calls are display events.
    if (mode==Mode::Present) {
        EVENT_FILTER_DESCRIPTOR descriptor{};
        descriptor.Ptr=reinterpret_cast<ULONGLONG>(&pid);
        descriptor.Size=sizeof(pid);
        descriptor.Type=EVENT_FILTER_TYPE_PID;
        ENABLE_TRACE_PARAMETERS params{};
        params.Version=ENABLE_TRACE_PARAMETERS_VERSION_2;
        params.FilterDescCount=1;
        params.EnableFilterDesc=&descriptor;
        params.SourceId=f->trace.mSessionGuid;
        for (auto provider:{Microsoft_Windows_DXGI::GUID,Microsoft_Windows_D3D9::GUID}) {
            result=EnableTraceEx2(f->trace.mSessionHandle,&provider,EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                                  TRACE_LEVEL_VERBOSE,2,0,0,&params);
            if (result!=ERROR_SUCCESS) return result;
        }
    }
    f->lastActivity = qpc();
#endif
    p = std::move(f);
    return ERROR_SUCCESS;
}

bool Frames::poll(Snapshot& s) {
    s.fps.reset();
    s.lastFrame = s.chain = s.presentMode = 0;
    if (!p || p->stopped || WaitForSingleObject(p->target, 0) != WAIT_TIMEOUT) {
        s.frameStatus = L"进程或 ETW 会话已结束";
        return false;
    }
    p->processes.clear();
    p->consumer.DequeueProcessEvents(p->processes);
    p->consumer.DequeuePresentEvents(p->events);
    EtwStatus status{};
    if (!p->trace.QueryEtwStatus(&status)) {
        s.frameStatus = L"无法核实 ETW 状态";
        return false;
    }
    s.buffers = status.mEtwTotalBuffers;
    s.traceStats={status.mEtwEventsLost,status.mEtwBuffersLost,status.mNumOverflowedPresents,
                  unsigned(p->events.size()),status.mEtwBuffersInUse};
    auto total = status.mEtwEventsLost + status.mEtwBuffersLost + status.mNumOverflowedPresents;
    bool bad = total != p->previousLoss, unmarked = false;
    p->previousLoss = total;
    for (auto& e : p->events) {
        if (e->ProcessId == p->pid) p->lastActivity = qpc();
        auto result = p->consume(*e);
        if (result==Classification::Invalid) { bad = true; ++p->lost; }
        if (result==Classification::Unmarked) unmarked = true;
    }
    p->events.clear();
    auto now = qpc();
    s.lost = total + p->lost;
    if (bad) {
        p->chains.clear();
        s.frameStatus = L"事件缺失或乱序，重新统计";
    } else if (unmarked) {
        p->chains.clear();
        s.frameStatus = L"缺少应用帧类型标记";
    } else if (auto* c = p->chains.choose(now, frequency())) {
        s.chain = c->address;
        s.presentMode = c->presentMode;
        s.lastFrame = c->rate.last();
        s.fps = c->rate.value(now, frequency());
        s.frameStatus = L"PresentMon · 正在采集";
    } else {
        s.frameStatus = p->mode == Mode::Application ? L"等待明确的应用帧标记" : L"等待有效帧或唯一主交换链";
    }
    if (now - p->lastActivity > 5 * frequency()) {
        s.frameStatus = L"5 秒无帧，已停止。切换窗口或重试";
        return false;
    }
    return true;
}
}
