// Manual desktop smoke check. Never signal an existing user instance.
#include <windows.h>
#include <cstdio>
#include <psapi.h>
#include <string>

struct Process {
    PROCESS_INFORMATION info{};
    bool start(const std::wstring& exe) {
        STARTUPINFOW startup{sizeof(startup)};
        return CreateProcessW(exe.c_str(),nullptr,nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&info);
    }
    HWND window(const wchar_t* title) const {
        auto h=FindWindowW(L"FeatherHUD.Window",title);
        DWORD pid=0;
        GetWindowThreadProcessId(h,&pid);
        return h && pid==info.dwProcessId ? h : nullptr;
    }
    bool exited(DWORD ms) {
        DWORD code=1;
        return WaitForSingleObject(info.hProcess,ms)==WAIT_OBJECT_0 &&
               GetExitCodeProcess(info.hProcess,&code) && code==0;
    }
    ~Process() {
        if (info.hProcess) {
            if (auto h=window(L"FeatherHUD")) PostMessageW(h,WM_CLOSE,0,0);
            CloseHandle(info.hThread);
            CloseHandle(info.hProcess);
        }
    }
};

#define CHECK(expr) do { if (!(expr)) { std::printf("FAIL %d %s\n",__LINE__,#expr); return 1; } } while(0)
static uint64_t ticks(FILETIME t) { return (uint64_t(t.dwHighDateTime)<<32) | t.dwLowDateTime; }
static uint64_t cpuTime(HANDLE process) {
    FILETIME created,end,k,u;
    if (!GetProcessTimes(process,&created,&end,&k,&u)) return 0;
    return ticks(k)+ticks(u);
}

int wmain(int argc,wchar_t** argv) {
    wchar_t path[MAX_PATH]{};
    CHECK(GetModuleFileNameW(nullptr,path,MAX_PATH)<MAX_PATH);
    std::wstring exe(path);
    exe.resize(exe.find_last_of(L'\\')+1);
    exe+=L"FeatherHUD.exe";
    CHECK(!FindWindowW(L"FeatherHUD.Window",L"FeatherHUD"));
    Process first,second;
    CHECK(first.start(exe));
    CHECK(WaitForInputIdle(first.info.hProcess,8000)==0);
    auto control=first.window(L"FeatherHUD");
    CHECK(control);
    CHECK(PostMessageW(control,WM_APP+2,1,WM_LBUTTONUP));
    HWND settings=nullptr;
    for (int i=0;i<40 && !settings;++i) {
        Sleep(100);
        settings=first.window(L"FeatherHUD 设置");
        if (!settings) {
            settings=FindWindowW(L"FeatherHUD.Settings",L"FeatherHUD 设置");
            DWORD owner=0;
            GetWindowThreadProcessId(settings,&owner);
            if (owner!=first.info.dwProcessId) settings=nullptr;
        }
    }
    CHECK(settings && IsWindowVisible(settings));
    RECT settingsRect{};
    CHECK(GetClientRect(settings,&settingsRect) && settingsRect.right>=960 && settingsRect.bottom>=748);
    CHECK(PostMessageW(settings,WM_CLOSE,0,0));
    CHECK(second.start(exe) && second.exited(4000));
    Sleep(3200);
    auto hud=first.window(L"FeatherHUD Overlay");
    CHECK(hud && IsWindowVisible(hud));
    DWORD styles=GetWindowLongW(hud,GWL_EXSTYLE);
    constexpr DWORD required=WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOPMOST|WS_EX_TOOLWINDOW;
    CHECK((styles & required)==required);
    RECT r{};
    CHECK(GetWindowRect(hud,&r) && r.right-r.left>30 && r.bottom-r.top>10);
    printf("Visible HUD %ld x %ld, styles %08lx, GDI %lu, USER %lu\n",
        r.right-r.left,r.bottom-r.top,styles,GetGuiResources(first.info.hProcess,GR_GDIOBJECTS),
        GetGuiResources(first.info.hProcess,GR_USEROBJECTS));
    if (argc==2 && !wcscmp(argv[1],L"--measure")) {
        HANDLE process=first.info.hProcess;
        auto begin=GetTickCount64();
        auto cpu=cpuTime(process);
        for (int i=0;i<6;++i) {
            CHECK(WaitForSingleObject(process,5000)==WAIT_TIMEOUT);
            PROCESS_MEMORY_COUNTERS_EX m{};
            CHECK(GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m)));
            printf("WS %zu private commit %zu peak WS %zu GDI %lu USER %lu\n",m.WorkingSetSize,
                   m.PrivateUsage,m.PeakWorkingSetSize,GetGuiResources(process,GR_GDIOBJECTS),
                   GetGuiResources(process,GR_USEROBJECTS));
        }
        double cpuMs=(cpuTime(process)-cpu)/10000.0;
        double elapsed=(GetTickCount64()-begin)/1000.0;
        DWORD n=GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        printf("%.2fs %lu logical processors, %.3f cpu ms, %.3f ms/s, %.4f%% system\n",
             elapsed,n,cpuMs,cpuMs/elapsed,cpuMs/(elapsed*n*10));
    }
    CHECK(PostMessageW(control,WM_CLOSE,0,0) && first.exited(8000));
    puts("Startup, single instance, overlay, clean exit OK");
}
