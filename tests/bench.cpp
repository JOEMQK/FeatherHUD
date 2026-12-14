// Test-only ETW permissions. No settings or external file paths are accepted.
#include "worker.hpp"
#include <psapi.h>
#include <cstdio>
#include <algorithm>
#include <cstdarg>
using namespace hud;
using native::Handle;

static uint64_t timeOf(FILETIME f) { return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime; }
static double cpu(HANDLE h) {
    FILETIME a,b,k,u;
    if (!GetProcessTimes(h,&a,&b,&k,&u)) return -1;
    return (timeOf(k)+timeOf(u))/1.e4;
}
static PROCESS_MEMORY_COUNTERS_EX memory(HANDLE h) {
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(h,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m));
    return m;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    DWORD pid=0;
    uint64_t nonce=0;
    if(swscanf_s(args,L"%lu-%llu",&pid,&nonce)!=2) return 1;
    native::Names names(pid,nonce);
    if(names.key!=args) return 2;
    Handle scene(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
    wchar_t path[MAX_PATH]{};
    DWORD len=MAX_PATH;
    auto expected=native::executableDir()+L"hud_scene.exe";
    if (!scene.valid() || !QueryFullProcessImageNameW(scene.h,0,path,&len) || _wcsicmp(expected.c_str(),path)) return 3;
    Handle log(CreateFileW(names.pipe.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT|SECURITY_ANONYMOUS,nullptr));
    ULONG server=0;
    if (!log.valid() || !GetNamedPipeServerProcessId(log.h,&server) || server!=pid) return 4;
    auto report=[&](const char* format,...) {
        va_list ap;
        va_start(ap,format);
        char text[720]{};
        vsprintf_s(text,format,ap);
        va_end(ap);
        DWORD sent;
        WriteFile(log.h,text,DWORD(strlen(text)),&sent,nullptr);
    };
    FILETIME created,end,k,u;
    if (!GetProcessTimes(scene.h,&created,&end,&k,&u)) return 5;
    auto client=std::make_shared<HeatClient>();
    if (!client->start(nullptr)) {report("helper start failed\n"); return 6;}
    HANDLE helper=client->handle(),self=GetCurrentProcess();
    auto control=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,1,1,nullptr,nullptr,instance,nullptr);
    auto window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_TOOLWINDOW,
        L"STATIC",L"FeatherHUD test",WS_POPUP,12,94,1,1,nullptr,nullptr,instance,nullptr);
    Settings cfg;
    cfg.download=cfg.upload=false; // Preserve the original six-metric benchmark.
    cfg.mode=Mode::Present; // Explicit diagnostic run, never switch the user setting.
    Worker worker(control);
    Overlay overlay;
    if (!window || !worker.start()) return 7;
    report("mode=Present (runtime submissions), duration=300s, warmup=10s\n");
    worker.update(cfg,true,pid,false,timeOf(created),client);
    auto start=qpc(),hz=frequency(),first=start+10*hz,next=first;
    DWORD threads=GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    unsigned count=0,valid=0,temperatures=0,lastSeq=0;
    double h0=0,p0=0;
    Snapshot s;
    std::vector<double> ages;
    ages.reserve(1000);
    report("elapsed,hud_ms,helper_ms,hud_ws,helper_ws,hud_commit,helper_commit,gdi,user,fps,cpu_pct,cpu_C,gpu_pct,gpu_C,ram_pct,mode,buffers,lost,complete,total,thermal_updates\n");
    for (;;) {
        if (MsgWaitForMultipleObjects(1,&scene.h,FALSE,500,QS_ALLINPUT)==WAIT_OBJECT_0) return 8;
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.message!=updated) { DispatchMessageW(&msg); continue; }
            if (!worker.receive(unsigned(msg.wParam),s)) continue;
            auto t=qpc();
            if (!overlay.draw(window,cfg,s,false)) return 9;
            if (!IsWindowVisible(window)) ShowWindow(window,SW_SHOWNOACTIVATE);
            if (t<first) {
                char status[200]{};
                WideCharToMultiByte(CP_UTF8,0,s.frameStatus.c_str(),-1,status,200,nullptr,nullptr);
                report("warmup %.2f pid=%lu fps=%.1f buffers=%u errors=%u lost=%u/%u/%u batch=%u used=%u %s\n",
                       double(t-start)/hz,s.pid,s.fps.value_or(-1),s.buffers,s.lost,s.traceStats[0],s.traceStats[1],
                       s.traceStats[2],s.traceStats[3],s.traceStats[4],status);
                continue;
            }
            count++;
            if (s.heat.degrees && s.heat.reading!=lastSeq) { ++temperatures; lastSeq=s.heat.reading; }
            if (s.fps && s.heat.degrees && s.cpu && s.usage && s.temperature && s.ram &&
                t<s.heat.expires && t<s.lastFrame+2*hz && t<s.cpuAt+2*hz &&
                t<s.ramAt+2*hz && t<s.usageAt+2*hz && t<s.temperatureAt+4*hz) ++valid;
            if(s.fps && t>=s.lastFrame) ages.push_back((t-s.lastFrame)*1000./hz);
        }
        auto now=qpc();
        if(now<next) continue;
        if(next==first) { h0=cpu(self); p0=cpu(helper); first=next=now; }
        auto a=memory(self),b=memory(helper);
        double seconds=double(now-first)/hz,mainCpu=cpu(self)-h0,extra=cpu(helper)-p0;
        report("%.3f,%.3f,%.3f,%zu,%zu,%zu,%zu,%lu,%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%u,%u,%u,%u,%u,%u\n",
            seconds,mainCpu,extra,a.WorkingSetSize,b.WorkingSetSize,a.PrivateUsage,b.PrivateUsage,
            GetGuiResources(self,GR_GDIOBJECTS),GetGuiResources(self,GR_USEROBJECTS),
            s.fps.value_or(-1),s.cpu.value_or(-1),s.heat.degrees.value_or(-1),s.usage.value_or(-1),
            s.temperature.value_or(-1),s.ram.value_or(-1),s.presentMode,s.buffers,s.lost,valid,count,temperatures);
        if (seconds>=300) {
            std::sort(ages.begin(),ages.end());
            report("cpu_percent=%.5f p95_age_ms=%.2f p99_age_ms=%.2f logic=%lu heatCode=%lu\n",
              (mainCpu+extra)/(10*threads*seconds),ages.empty()?-1:ages[ages.size()*95/100],
              ages.empty()?-1:ages[ages.size()*99/100],threads,s.heat.sensor);
            return valid && seconds>=300 ? 0:10;
        }
        next+=5*hz;
    }
}
