#include "worker.hpp"
#include "settings_window.hpp"
#include <shellapi.h>
#include <wtsapi32.h>
#include <commdlg.h>
#include <algorithm>
#include <roapi.h>

namespace hud {
constexpr UINT trayMessage=WM_APP+2, foregroundChanged=WM_APP+3;
constexpr UINT_PTR focusTimer=1, expiryTimer=2;
constexpr UINT showId=1, pauseId=2, editId=3, centerId=4, lockId=5, retryId=6, exitId=7,
               cpuId=8, usageId=9, tempId=10, colorId=11, statusId=12, noFps=13, heatId=14, ramId=15,
               pawnId=16, smId=17, authorizeId=18,
               modeBase=20, fontBase=100, alphaBase=200, backgroundBase=400, gpuBase=600, networkBase=16384;
static HWND notifications=nullptr;

// The notification area icon is owned by this process. Draw it once, at
// the system's small-icon size, without loading an image decoder.
static HICON trayIcon() {
    int n=GetSystemMetrics(SM_CXSMICON);
    if (n<=0 || n>256) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),n,-n,1,32,BI_RGB};
    void* bits=nullptr;
    HBITMAP color=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if (!color) return nullptr;
    auto px=static_cast<DWORD*>(bits);
    for (int j=0;j<n;++j) for (int i=0;i<n;++i) {
        int x=i*16/n,y=j*16/n;
        bool corner=std::min(x,15-x)+std::min(y,15-y)<2;
        bool mark=x>=4 && x<=11 && y>=3 && y<=12 &&
            (x<6 || y<5 || (y>=7 && y<9 && x<=9));
        *px++=corner?0:mark?0xffeaffff:0xff096560;
    }
    HBITMAP mask=CreateBitmap(n,n,1,1,nullptr);
    ICONINFO spec{TRUE,0,0,mask,color};
    auto result=mask?CreateIconIndirect(&spec):nullptr;
    if (mask) DeleteObject(mask);
    DeleteObject(color);
    return result;
}

void CALLBACK foreground(HWINEVENTHOOK,DWORD,HWND hwnd,LONG,LONG,DWORD,DWORD) {
    if (hwnd && notifications) PostMessageW(notifications,foregroundChanged,0,0);
}

MONITORINFOEXW screen(HMONITOR h) {
    MONITORINFOEXW info{};
    info.cbSize=sizeof(info);
    GetMonitorInfoW(h,&info);
    return info;
}
BOOL CALLBACK matchScreen(HMONITOR h,HDC,LPRECT,LPARAM data) {
    auto& wanted=*reinterpret_cast<MONITORINFOEXW*>(data);
    auto m=screen(h);
    if (wcscmp(m.szDevice,wanted.szDevice)) return TRUE;
    wanted=m;
    return FALSE;
}

struct App {
    Settings cfg=load();
    HICON symbol=trayIcon();
    ~App() { if (symbol) DestroyIcon(symbol); }
    HWND control{}, hud{};
    DWORD pid=0;
    uint64_t creation=0;
    HANDLE lockHandle=nullptr;
    bool visible=true, paused=false, editing=false, locked=false, sleeping=false, screenOff=false;
    bool placing=false, inMenu=false;
    UINT restart=RegisterWindowMessageW(L"TaskbarCreated");
    HWINEVENTHOOK hook{};
    HPOWERNOTIFY power{};
    std::unique_ptr<Worker> worker;
    std::shared_ptr<HeatClient> client;
    Overlay overlay;
    SettingsWindow settingsWindow;
    Snapshot s;

    bool active() const { return visible && !paused && !locked && !sleeping && !screenOff && cfg.any(); }
    void icon(DWORD action) {
        NOTIFYICONDATAW n{};
        n.cbSize=sizeof(n); n.hWnd=control; n.uID=1;
        n.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
        n.uCallbackMessage=trayMessage;
        n.hIcon=symbol?symbol:LoadIconW(nullptr,IDI_INFORMATION);
        wcscpy_s(n.szTip,paused?L"FeatherHUD · 已暂停":visible?L"FeatherHUD · 右键设置":L"FeatherHUD · 已隐藏");
        Shell_NotifyIconW(action,&n);
    }
    void persist() {
        if (!save(cfg)) MessageBoxW(control,L"无法保存设置，本次更改仅在当前运行期间生效。",L"FeatherHUD",MB_OK|MB_ICONWARNING);
    }
    void place() {
        if (placing || editing) return;
        placing=true;
        auto m=screen(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY));
        if (!cfg.monitor.empty() && cfg.monitor.size()<CCHDEVICENAME) {
            MONITORINFOEXW target{};
            wcscpy_s(target.szDevice,cfg.monitor.c_str());
            EnumDisplayMonitors(nullptr,nullptr,matchScreen,reinterpret_cast<LPARAM>(&target));
            if (target.cbSize) m=target;
        }
        auto r=m.rcMonitor;
        RECT rect{};
        GetWindowRect(hud,&rect);
        auto w=rect.right-rect.left, h=rect.bottom-rect.top;
        auto dpi=GetDpiForWindow(hud);
        auto x=std::clamp(r.left+(r.right-r.left-w)/2+MulDiv(cfg.x,dpi,96),r.left,std::max(r.left,r.right-w));
        auto y=std::clamp(r.top+MulDiv(cfg.y,dpi,96),r.top,std::max(r.top,r.bottom-h));
        if (x!=rect.left || y!=rect.top)
            SetWindowPos(hud,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
        placing=false;
    }
    void paint(bool force=false) {
        if (!active()) { ShowWindow(hud,SW_HIDE); return; }
        if (!overlay.draw(hud,cfg,s,editing,force)) {
            ShowWindow(hud,SW_HIDE);
            return;
        }
        place();
        if (!IsWindowVisible(hud)) ShowWindow(hud,SW_SHOWNOACTIVATE);
    }
    static uint64_t created(HANDLE h) {
        FILETIME t{},end,k,u;
        if (!h || !GetProcessTimes(h,&t,&end,&k,&u)) return 0;
        return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;
    }
    void target() {
        if (lockHandle) {
            if (WaitForSingleObject(lockHandle,0)==WAIT_TIMEOUT) return;
            CloseHandle(lockHandle); lockHandle=nullptr;
            pid=0; creation=0;
        }
        auto w=GetForegroundWindow();
        DWORD next=0;
        wchar_t name[128]{};
        GetClassNameW(w,name,128);
        GetWindowThreadProcessId(w,&next);
        if (next==GetCurrentProcessId() || !wcscmp(name,L"Shell_TrayWnd") ||
            !wcscmp(name,L"NotifyIconOverflowWindow") || !wcscmp(name,L"Shell_SecondaryTrayWnd")) return;
        if (!w || w==GetShellWindow() || w==GetDesktopWindow() ||
            !wcscmp(name,L"Progman") || !wcscmp(name,L"WorkerW")) next=0;
        auto process=next?OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,next):nullptr;
        auto identity=created(process);
        if (process) CloseHandle(process);
        DWORD check=0;
        if (next && (!GetWindowThreadProcessId(w,&check) || check!=next)) { next=0; identity=0; }
        pid=next;
        creation=identity;
    }
    void update(bool retry=false) {
        if (!worker) return;
        if (!active() || retry) {
            s={};
            KillTimer(control,expiryTimer);
        }
        if (!active() || !cfg.fps) {
            if (hook) { UnhookWinEvent(hook); hook=nullptr; }
            if (lockHandle) { CloseHandle(lockHandle); lockHandle=nullptr; }
            pid=0; creation=0;
            KillTimer(control,focusTimer);
        } else {
            if (!hook) hook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,
                foreground,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
            target();
        }
        if (!cfg.fps || s.pid!=pid) {
            s.fps.reset();
            s.frameStatus.clear();
        }
        if (!cfg.cpuTemperature || cfg.useHwinfo) client.reset();
        else if (!client) s.heat={ThermalState::Authorize};
        worker->update(cfg,active(),pid,retry,creation,client);
        paint(true);
        icon(NIM_MODIFY);
        settingsWindow.update(cfg,s,visible,active());
    }
    void expire() {
        KillTimer(control,expiryTimer);
        if (!active()) return;
        auto now=qpc(), hz=frequency();
        uint64_t next=ULLONG_MAX;
        auto check=[&](Value& value,uint64_t stamp,uint64_t ttl) {
            if (!value) return;
            if (now>=stamp+ttl) value.reset();
            else next=std::min(next,stamp+ttl);
        };
        check(s.fps,s.lastFrame,2*hz);
        check(s.cpu,s.cpuAt,2*hz);
        check(s.ram,s.ramAt,2*hz);
        if (auto at=s.network.counters.at) {
            if (now>=at+2*hz) s.network.invalidate(NetworkState::Stale);
            else next=std::min(next,at+2*hz);
        }
        check(s.usage,s.usageAt,2*hz);
        check(s.temperature,s.temperatureAt,4*hz);
        if (s.heat.degrees) {
            if (now>=s.heat.expires) s.heat={ThermalState::Stale};
            else next=std::min(next,s.heat.expires);
        }
        if (next!=ULLONG_MAX) SetTimer(control,expiryTimer,UINT((next-now)*1000/hz+1),nullptr);
        paint();
        settingsWindow.update(cfg,s,visible,active());
    }
    void edit(bool enabled) {
        editing=enabled;
        auto style=GetWindowLongPtrW(hud,GWL_EXSTYLE);
        SetWindowLongPtrW(hud,GWL_EXSTYLE,enabled ? style&~WS_EX_TRANSPARENT : style|WS_EX_TRANSPARENT);
        SetWindowPos(hud,nullptr,0,0,0,0,SWP_NOZORDER|SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED|SWP_NOACTIVATE);
        paint(true);
    }
    void moved() {
        if (!editing) return;
        auto m=screen(MonitorFromWindow(hud,MONITOR_DEFAULTTONEAREST));
        RECT r{};
        GetWindowRect(hud,&r);
        auto dpi=GetDpiForWindow(hud);
        cfg.monitor=m.szDevice;
        cfg.x=MulDiv((r.left+r.right-m.rcMonitor.left-m.rcMonitor.right)/2,96,dpi);
        cfg.y=MulDiv(r.top-m.rcMonitor.top,96,dpi);
        edit(false);
        persist();
    }
    void status() {
        std::wstring msg=L"FeatherHUD  V1.0   ·   x64\n\n";
        if (!active()) msg+=L"采集已停止\n";
        msg+=L"FPS   "+s.frameStatus+L"\n目标 PID   "+std::to_wstring(s.pid);
        msg+=L"\n交换链   "+std::to_wstring(s.chain)+L"    PresentMode   "+std::to_wstring(s.presentMode);
        msg+=L"\nETW 缓冲数   "+std::to_wstring(s.buffers)+L"    丢失与异常   "+std::to_wstring(s.lost);
        msg+=L"\n\nGPU   "+s.gpuStatus;
        msg+=L"\nGPU Max   最忙引擎使用率（DXCore）\nGPU °C   主传感器（WDDM）";
        msg+=L"\nRAM   整机物理内存使用率（GlobalMemoryStatusEx）";
        msg+=!cfg.ram ? L" · 已关闭" : !active() ? L" · 已暂停" : !s.ram ? L" · 暂无有效读数" : L"";
        msg+=L"\n\n网络   Windows IP Helper · ";
        msg+=!cfg.hasNetwork()?L"已关闭":!active()?L"已暂停":networkStatus(s.network.state);
        if (cfg.hasNetwork() && active()) {
            if (auto* card=s.network.current()) msg+=L"\n网卡   "+card->name;
            msg+=L"\n下载   "+s.network.text(NetworkMetric::Download)+L"    上传   "+s.network.text(NetworkMetric::Upload);
            if (s.network.counters.at) {
                msg+=L"\n累计接收   "+std::to_wstring(s.network.counters.received)+L" B";
                msg+=L"    累计发送   "+std::to_wstring(s.network.counters.sent)+L" B";
            }
        }
        msg+=L"\nCPU   系统时间差分\nCPU 温度   ";
        msg+=!cfg.cpuTemperature ? L"已关闭" : !active() ? L"已暂停" :
            s.heat.state==ThermalState::NativeError ? nativeStatus(s.heat.sensor) : thermalStatus(s.heat.state);
        if (cfg.cpuTemperature && active() && s.heat.degrees) {
            wchar_t details[112]{};
            swprintf_s(details,cfg.useHwinfo ? L"\n%.1f °C    传感器 %08lX / %lu    读数 %08lX" :
                L"\n%.1f °C    来源 %lu    CPUID %08lX    样本 %lu",
                *s.heat.degrees,s.heat.sensor,s.heat.instance,s.heat.reading);
            msg+=details;
        }
        msg+=L"\n\nFPS 为可观测显示帧率，生成帧覆盖取决于驱动和游戏。\n应用帧率只统计明确标记的帧，提交帧率不代表已上屏。";
        MessageBoxW(control,msg.c_str(),L"FeatherHUD · 采集状态",MB_OK);
    }
    void networkItems(HMENU menu,const std::shared_ptr<const NetworkList>& list) const {
        AppendMenuW(menu,MF_STRING|(cfg.networkKey.empty()?MF_CHECKED:0),networkBase,L"自动选择（优先物理网卡）");
        if (!list || list->empty()) {
            AppendMenuW(menu,MF_GRAYED,0,cfg.hasNetwork()?L"暂无网卡列表":L"开启网络指标后可选择网卡");
            return;
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        for (size_t i=0;i<list->size();++i) {
            const auto& n=(*list)[i];
            std::wstring label;
            for (wchar_t ch:n.name) {
                if (ch==L'&') label+=L'&';
                label+=ch;
            }
            if (!n.online) label+=L"   · 未连接";
            AppendMenuW(menu,MF_STRING|(!_wcsicmp(cfg.networkKey.c_str(),n.key.c_str())?MF_CHECKED:0),
                        networkBase+1+i,label.c_str());
        }
    }
    void menu() {
        if (inMenu) return;
        inMenu=true;
        auto root=CreatePopupMenu();
        auto item=[](HMENU m,UINT id,const wchar_t* label,bool check=false,bool enabled=true){
            AppendMenuW(m,MF_STRING|(check?MF_CHECKED:0)|(enabled?0:MF_GRAYED),id,label);
        };
        auto sub=[&](const wchar_t* label){
            auto m=CreatePopupMenu(); AppendMenuW(root,MF_POPUP,UINT_PTR(m),label); return m;
        };
        auto divider=[&]{AppendMenuW(root,MF_SEPARATOR,0,nullptr);};
        item(root,showId,L"显示悬浮窗",visible);
        item(root,pauseId,paused?L"恢复采集":L"暂停采集");
        item(root,editId,editing?L"取消移动":L"拖动定位…",false,active());
        item(root,centerId,L"重置到主屏顶部");
        divider();
        auto fps=sub(L"帧率口径");
        item(fps,noFps,L"关闭",!cfg.fps);
        item(fps,modeBase,L"显示 FPS",cfg.fps && cfg.mode==Mode::Display);
        item(fps,modeBase+1,L"应用 FPS（需帧类型标记）",cfg.fps && cfg.mode==Mode::Application);
        item(fps,modeBase+2,L"提交 FPS",cfg.fps && cfg.mode==Mode::Present);
        auto label=lockHandle?std::wstring(L"跟随前台窗口"):L"锁定当前进程   "+std::to_wstring(pid);
        item(root,lockId,label.c_str(),false,cfg.fps && pid && creation);
        item(root,cpuId,L"CPU 使用率",cfg.cpu);
        item(root,heatId,L"CPU 温度",cfg.cpuTemperature);
        auto heat=sub(L"CPU 温度来源");
        item(heat,pawnId,L"PawnIO（默认）",!cfg.useHwinfo);
        item(heat,smId,L"HWiNFO 共享内存",cfg.useHwinfo);
        item(heat,authorizeId,client?L"重新启动 PawnIO 助手…":L"启动 PawnIO 助手…");
        item(root,ramId,L"内存使用率（RAM）",cfg.ram);
        auto net=sub(L"网络监控");
        item(net,downloadId,L"下载速度",cfg.download);
        item(net,uploadId,L"上传速度",cfg.upload);
        item(net,receivedId,L"累计接收",cfg.received);
        item(net,sentId,L"累计发送",cfg.sent);
        AppendMenuW(net,MF_SEPARATOR,0,nullptr);
        auto interfaces=s.network.interfaces;
        networkItems(net,interfaces);
        item(root,usageId,L"GPU 最忙引擎",cfg.usage);
        item(root,tempId,L"GPU 主温度",cfg.temperature);
        auto gpu=sub(L"选择显卡");
        auto choices=active() && (cfg.usage || cfg.temperature) ? worker->adaptersForMenu() : std::vector<Adapter>{};
        item(gpu,gpuBase,L"自动（仅单卡）",cfg.adapter.empty());
        for(size_t i=0;i<choices.size();++i) {
            auto& a=choices[i];
            auto desc=a.name+L"   ["+a.key.substr(a.key.find_last_of(L'-')+1)+L"]";
            item(gpu,gpuBase+1+UINT(i),desc.c_str(),cfg.adapter==a.key);
        }
        divider();
        auto font=sub(L"字号");
        for(int n:{10,12,14,16,18,20,22,24,28,32,36,40,48})
            item(font,fontBase+n,std::to_wstring(n).c_str(),cfg.font==n);
        item(root,colorId,L"文字颜色…");
        auto alpha=sub(L"文字不透明度");
        auto bg=sub(L"背景不透明度");
        for (int n=0;n<=100;n+=10) {
            auto pct=std::to_wstring(n)+L"%";
            if (n) item(alpha,alphaBase+n,pct.c_str(),cfg.opacity==n);
            item(bg,backgroundBase+n,pct.c_str(),cfg.background==n);
        }
        divider();
        item(root,statusId,L"采集状态…");
        item(root,retryId,L"重新检测",false,active());
        item(root,exitId,L"退出 FeatherHUD");
        POINT pt{}; GetCursorPos(&pt);
        SetForegroundWindow(control);
        UINT id=TrackPopupMenu(root,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,0,control,nullptr);
        DestroyMenu(root);
        PostMessageW(control,WM_NULL,0,0);
        inMenu=false;
        command(id, choices,interfaces);
    }
    void command(UINT id,const std::vector<Adapter>& choices={},std::shared_ptr<const NetworkList> interfaces={}) {
        if (id==networkMenuId) {
            interfaces=s.network.interfaces; // Pin the displayed list across the nested menu loop.
            auto menu=CreatePopupMenu();
            networkItems(menu,interfaces);
            POINT pt{}; GetCursorPos(&pt);
            id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,0,control,nullptr);
            DestroyMenu(menu);
            if (!id) return;
        }
        auto old=cfg;
        switch(id) {
        case 40: cfg=Settings{}; s={}; edit(false); break;
        case 41: cfg.fps=!cfg.fps; break;
        case downloadId: cfg.download=!cfg.download; break;
        case uploadId: cfg.upload=!cfg.upload; break;
        case receivedId: cfg.received=!cfg.received; break;
        case sentId: cfg.sent=!cfg.sent; break;
        case networkBase: cfg.networkKey.clear(); break;
        case showId: visible=!visible; break;
        case pauseId: paused=!paused; break;
        case editId: edit(!editing); break;
        case centerId: cfg.x=0; cfg.y=16; cfg.monitor.clear(); edit(false); break;
        case cpuId: cfg.cpu=!cfg.cpu; break;
        case ramId: cfg.ram=!cfg.ram; s.ram.reset(); break;
        case heatId: cfg.cpuTemperature=!cfg.cpuTemperature; s.heat={}; break;
        case pawnId: case smId: cfg.useHwinfo=id==smId; s.heat={}; break;
        case authorizeId: {
            auto next=std::make_shared<HeatClient>();
            if (next->start(control)) {
                cfg.useHwinfo=false;
                cfg.cpuTemperature=true;
                client=std::move(next);
                s.heat={};
            } else MessageBoxW(control,nativeStatus(next->sample().sensor),L"FeatherHUD · PawnIO",MB_OK);
            break;
        }
        case usageId: cfg.usage=!cfg.usage; break;
        case tempId: cfg.temperature=!cfg.temperature; break;
        case noFps: cfg.fps=false; break;
        case lockId:
            if (lockHandle) { CloseHandle(lockHandle); lockHandle=nullptr; }
            else {
                lockHandle=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
                if (lockHandle && created(lockHandle)!=creation) {
                    CloseHandle(lockHandle); lockHandle=nullptr;
                }
                if (!lockHandle) MessageBoxW(control,L"目标已退出或无法访问。",L"FeatherHUD",MB_OK);
            }
            break;
        case colorId: {
            static COLORREF palette[16]{};
            CHOOSECOLORW c{sizeof(c)};
            c.hwndOwner=control; c.rgbResult=cfg.color; c.lpCustColors=palette; c.Flags=CC_RGBINIT|CC_FULLOPEN;
            if (ChooseColorW(&c)) cfg.color=c.rgbResult;
            break;
        }
        case statusId: status(); break;
        case exitId: PostMessageW(control,WM_CLOSE,0,0); break;
        default:
            if (id>=modeBase && id<modeBase+3) { cfg.mode=Mode(id-modeBase); cfg.fps=true; }
            if (id>=fontBase+10 && id<=fontBase+48) cfg.font=id-fontBase;
            if (id>=alphaBase && id<=alphaBase+100) cfg.opacity=id-alphaBase;
            if (id>=backgroundBase && id<=backgroundBase+100) cfg.background=id-backgroundBase;
            if (id>=gpuBase && id<networkBase && id<=gpuBase+choices.size()) cfg.adapter=id==gpuBase?L"":choices[id-gpuBase-1].key;
            if (id>networkBase && interfaces && id-networkBase<=interfaces->size())
                cfg.networkKey=(*interfaces)[id-networkBase-1].key;
        }
        if (old.networkKey!=cfg.networkKey || old.hasNetwork()!=cfg.hasNetwork()) s.network={};
        if (!(old==cfg)) persist();
        if (!active() && editing) edit(false);
        if (id && id!=exitId && id!=statusId)
            update(id==retryId || id==lockId || old.mode!=cfg.mode || old.adapter!=cfg.adapter);
    }

    LRESULT message(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
        if (w==hud) {
            if (msg==WM_NCHITTEST && editing) return HTCAPTION;
            if (msg==WM_EXITSIZEMOVE) { moved(); return 0; }
            if (msg==WM_DPICHANGED) {
                if (editing) {
                    auto r=reinterpret_cast<RECT*>(lp);
                    SetWindowPos(hud,nullptr,r->left,r->top,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
                }
                PostMessageW(control,WM_APP+4,0,0);
                return 0;
            }
            if (msg==WM_CLOSE) { PostMessageW(control,WM_CLOSE,0,0); return 0; }
            return DefWindowProcW(w,msg,wp,lp);
        }
        if (w!=control) return DefWindowProcW(w,msg,wp,lp);
        if (restart && msg==restart) { icon(NIM_ADD); return 0; }
        switch (msg) {
        case settingsCommand: command(UINT(wp)); return 0;
        case trayMessage:
            if (lp==WM_RBUTTONUP) menu();
            if (lp==WM_LBUTTONUP) settingsWindow.show(control,cfg,s,visible,active());
            return 0;
        case WM_APP+4: paint(true); return 0;
        case updated:
            if (worker && worker->receive(unsigned(wp),s)) {
                if (lockHandle && WaitForSingleObject(lockHandle,0)!=WAIT_TIMEOUT) update();
                expire();
            }
            return 0;
        case foregroundChanged:
            if (!inMenu && active() && cfg.fps) SetTimer(control,focusTimer,250,nullptr);
            return 0;
        case WM_TIMER:
            if (wp==focusTimer) {
                KillTimer(control,focusTimer);
                if (active() && cfg.fps && !inMenu) {
                    auto old=pid;
                    auto oldCreation=creation;
                    target();
                    if (old!=pid || oldCreation!=creation) { s.fps.reset(); update(); }
                }
            }
            if (wp==expiryTimer) expire();
            return 0;
        case WM_DISPLAYCHANGE: update(true); return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp==WTS_SESSION_LOCK || wp==WTS_SESSION_UNLOCK) {
                locked=wp==WTS_SESSION_LOCK;
                update(true);
            }
            return 0;
        case WM_POWERBROADCAST:
            if (wp==PBT_APMSUSPEND || wp==PBT_APMRESUMEAUTOMATIC) {
                sleeping=wp==PBT_APMSUSPEND;
                update(true);
            } else if (wp==PBT_POWERSETTINGCHANGE) {
                auto p=reinterpret_cast<POWERBROADCAST_SETTING*>(lp);
                if (p && p->PowerSetting==GUID_CONSOLE_DISPLAY_STATE && p->DataLength==sizeof(DWORD)) {
                    screenOff=p->Data[0]==0;
                    update();
                }
            }
            return TRUE;
        case WM_ENDSESSION:
            if (wp) shutdown();
            return 0;
        case WM_CLOSE:
            shutdown();
            DestroyWindow(control);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(w,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
        if (m==WM_NCCREATE) SetWindowLongPtrW(w,GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams));
        auto app=reinterpret_cast<App*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        return app?app->message(w,m,a,b):DefWindowProcW(w,m,a,b);
    }
    void shutdown() {
        notifications=nullptr;
        if (hook) UnhookWinEvent(hook);
        if (power) UnregisterPowerSettingNotification(power);
        if (lockHandle) CloseHandle(lockHandle);
        hook=nullptr; power=nullptr; lockHandle=nullptr;
        WTSUnRegisterSessionNotification(control);
        icon(NIM_DELETE);
        settingsWindow.close();
        worker.reset();
        client.reset();
        if(hud) DestroyWindow(hud);
        hud=nullptr;
    }
    int run(HINSTANCE h) {
        WNDCLASSW cls{};
        cls.hInstance=h;
        cls.lpfnWndProc=proc;
        cls.lpszClassName=L"FeatherHUD.Window";
        cls.hCursor=LoadCursorW(nullptr,IDC_SIZEALL);
        if (!RegisterClassW(&cls)) return 1;
        control=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"FeatherHUD",WS_POPUP,
                                0,0,1,1,nullptr,nullptr,h,this);
        hud=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TRANSPARENT,
                            cls.lpszClassName,L"FeatherHUD Overlay",WS_POPUP,0,0,1,1,nullptr,nullptr,h,this);
        if (!control || !hud) return 2;
        worker=std::make_unique<Worker>(control);
        if (!worker->start()) return 3;
        notifications=control;
        icon(NIM_ADD);
        WTSRegisterSessionNotification(control,NOTIFY_FOR_THIS_SESSION);
        power=RegisterPowerSettingNotification(control,&GUID_CONSOLE_DISPLAY_STATE,DEVICE_NOTIFY_WINDOW_HANDLE);
        update();
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return int(msg.wParam);
    }
};
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    auto mutex=CreateMutexW(nullptr,FALSE,L"Local\\FeatherHUD.Instance");
    if (!mutex || GetLastError()==ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) { CloseHandle(mutex); return 4; }
    int result=0;
    try {
        hud::App app;
        result=app.run(instance);
    } catch (...) { result=5; }
    RoUninitialize();
    CloseHandle(mutex);
    if (result) MessageBoxW(nullptr,L"初始化失败，请检查系统组件。",L"FeatherHUD",MB_OK|MB_ICONERROR);
    return result;
}
