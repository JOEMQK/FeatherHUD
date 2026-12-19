#include "settings_window.hpp"
#include <algorithm>
#include <cmath>
#include <windowsx.h>

namespace hud {
namespace {
constexpr int width = 960, height = 748;
constexpr UINT showOverlay = 1, cpu = 8, gpu = 9, gpuTemp = 10,
               heat = 14, ram = 15, authorize = 18, reset = 40, fps = 41;
constexpr COLORREF bg = RGB(18, 20, 23), panel = RGB(26, 30, 34),
                   line = RGB(43, 52, 58), white = RGB(239, 243, 246),
                   muted = RGB(167, 181, 191), green = RGB(167, 234, 202);

void fill(HDC dc, int x, int y, int w, int h, COLORREF color) {
    RECT r{x,y,x+w,y+h};
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc,&r,brush);
    DeleteObject(brush);
}
void text(HDC dc, int x, int y, int w, int h, const std::wstring& value,
          COLORREF color, int size, int weight=FW_NORMAL, UINT align=DT_LEFT) {
    HFONT font = CreateFontW(-size,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    auto previous = SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,color);
    RECT r{x,y,x+w,y+h};
    DrawTextW(dc,value.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|align);
    SelectObject(dc,previous);
    DeleteObject(font);
}
std::wstring value(Value v, const wchar_t* suffix=L"") {
    return v ? std::to_wstring(std::lround(*v)) + suffix : L"—";
}
void toggle(HDC dc,int y,bool enabled) {
    fill(dc,859,y+13,38,20,enabled?RGB(97,202,160):RGB(73,82,87));
    fill(dc,enabled?880:862,y+16,14,14,white);
}
void networkPanel(HDC dc,const Settings& cfg,const NetworkSample& net,bool active) {
    text(dc,224,72,450,44,L"网络监控",white,28,FW_BOLD);
    text(dc,224,121,694,22,L"每秒读取一张网卡，避免重复统计 VPN 和底层网络流量。",muted,13);
    fill(dc,224,172,708,74,panel);
    text(dc,240,184,188,24,L"监控网卡",white,14,FW_SEMIBOLD);
    text(dc,240,208,210,22,L"自动选择优先使用物理网卡",muted,12);
    const auto* card=net.current();
    bool automatic=cfg.networkKey.empty();
    std::wstring label=automatic?L"自动选择":L"手动指定";
    if (card) label+=L"   ·   "+card->name;
    else if (!automatic) label+=L"   ·   "+cfg.networkKey;
    fill(dc,478,190,438,38,RGB(48,59,66));
    text(dc,492,190,381,38,label,white,13);
    text(dc,877,190,34,38,L"▾",muted,16,FW_NORMAL,DT_CENTER);
    fill(dc,224,260,708,220,panel);
    fill(dc,225,261,706,35,RGB(32,38,43));
    text(dc,240,261,180,35,L"指标",muted,12,FW_SEMIBOLD);
    text(dc,478,261,170,35,L"统计范围",muted,12,FW_SEMIBOLD);
    text(dc,651,261,138,35,L"读数",muted,12,FW_SEMIBOLD,DT_RIGHT);
    text(dc,858,261,40,35,L"显示",muted,12,FW_SEMIBOLD,DT_CENTER);
    const wchar_t* names[]{L"下载速度",L"上传速度",L"累计接收",L"累计发送"};
    bool enabled[]{cfg.download,cfg.upload,cfg.received,cfg.sent};
    for (int i=0;i<4;++i) {
        int y=296+i*46;
        fill(dc,240,y,676,1,line);
        text(dc,240,y,190,46,names[i],white,14,FW_SEMIBOLD);
        text(dc,478,y,168,46,i<2?L"最近一个采样周期":L"网卡计数器累计",muted,12);
        auto reading=active && cfg.hasNetwork()?net.text(NetworkMetric(i)):L"--";
        text(dc,649,y,140,46,reading,reading==L"--"?muted:green,15,FW_SEMIBOLD,DT_RIGHT);
        toggle(dc,y,enabled[i]);
    }
    fill(dc,224,498,708,55,panel);
    std::wstring status=!cfg.hasNetwork()?L"网络采集已关闭":!active?L"采集已暂停":networkStatus(net.state);
    text(dc,240,503,660,21,L"Windows IP Helper   ·   "+status,
         active && cfg.hasNetwork() && net.state==NetworkState::Ready?green:muted,13,FW_SEMIBOLD);
    text(dc,240,524,668,20,L"累计值随网卡重置。关闭全部四项即停止网络采集。",muted,12);
}
}

void SettingsWindow::draw(HDC target) {
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target,width,height);
    auto previous = SelectObject(dc,bitmap);
    fill(dc,0,0,width,height,bg);
    fill(dc,0,0,width,52,RGB(27,31,35));
    fill(dc,0,52,196,696,RGB(23,27,31));
    fill(dc,16,13,26,26,RGB(34,65,55));
    text(dc,16,13,26,26,L"F",green,14,FW_BOLD,DT_CENTER);
    text(dc,52,0,130,52,L"FeatherHUD",white,17,FW_BOLD);
    text(dc,180,0,120,52,L"性能监控",muted,13);
    text(dc,803,0,60,52,L"V1.0",muted,12);
    text(dc,912,0,40,52,L"×",white,20,FW_NORMAL,DT_CENTER);
    text(dc,22,72,100,20,L"设置",muted,11,FW_SEMIBOLD);
    fill(dc,14,networkPage?145:99,168,40,RGB(34,55,47));
    text(dc,30,99,150,40,L"●   监控指标",networkPage?muted:green,13,FW_SEMIBOLD);
    text(dc,30,145,150,40,L"↕   网络监控",networkPage?green:muted,13,FW_SEMIBOLD);
    std::wstring values[]{value(snapshot.fps),value(snapshot.usage,L"%"),value(snapshot.temperature,L"°C"),
        value(snapshot.cpu,L"%"),value(snapshot.heat.degrees,L"°C"),value(snapshot.ram,L"%")};
    if (snapshot.heat.state==ThermalState::Authorize && settings.cpuTemperature) values[4]=L"待授权";
    if (networkPage) networkPanel(dc,settings,snapshot.network,active);
    else {
        text(dc,224,72,450,44,L"监控指标",white,28,FW_BOLD);
        text(dc,224,121,600,22,L"选择要显示在悬浮层上的指标，并查看每项数据的来源。",muted,13);
        fill(dc,224,172,708,312,panel);
        fill(dc,225,173,706,35,RGB(32,38,43));
        text(dc,240,173,200,35,L"指标",muted,12,FW_SEMIBOLD);
        text(dc,478,173,200,35,L"采集来源",muted,12,FW_SEMIBOLD);
        text(dc,729,173,60,35,L"读数",muted,12,FW_SEMIBOLD,DT_RIGHT);
        text(dc,858,173,40,35,L"显示",muted,12,FW_SEMIBOLD,DT_CENTER);
        const wchar_t* labels[]{settings.mode==Mode::Display?L"显示帧率":settings.mode==Mode::Present?L"提交帧率":L"应用帧率",
            L"GPU 最忙引擎",L"GPU 温度",L"CPU 使用率",L"CPU 封装温度",L"内存使用率"};
        const wchar_t* sources[]{L"PresentMon · ETW",L"DXCore",L"WDDM",L"Windows",
            settings.useHwinfo?L"HWiNFO":L"PawnIO",L"Windows · 物理内存"};
        bool enabled[]{settings.fps,settings.usage,settings.temperature,settings.cpu,settings.cpuTemperature,settings.ram};
        for (int i=0;i<6;++i) {
            int y=208+i*46;
            if (i==4 && settings.cpuTemperature && snapshot.heat.state==ThermalState::Authorize)
                fill(dc,225,y,706,46,RGB(36,34,29));
            fill(dc,240,y,676,1,line);
            text(dc,240,y,200,46,labels[i],white,14,FW_SEMIBOLD);
            text(dc,478,y,210,46,sources[i],muted,12);
            text(dc,725,y,64,46,enabled[i]?values[i]:L"—",i==4&&!snapshot.heat.degrees?RGB(242,204,134):green,
                15,FW_SEMIBOLD,DT_RIGHT);
            toggle(dc,y,enabled[i]);
        }
        if (settings.cpuTemperature && !settings.useHwinfo &&
            snapshot.heat.state==ThermalState::Authorize) {
            fill(dc,224,498,708,55,RGB(34,32,25));
            text(dc,240,503,440,21,L"CPU 温度需要授权",RGB(242,209,153),13,FW_SEMIBOLD);
            text(dc,240,524,500,20,L"启动 PawnIO 助手，在 Windows 提示中确认。",RGB(211,189,152),11);
            fill(dc,786,509,130,32,RGB(234,195,122));
            text(dc,786,509,130,32,L"启动采集助手",RGB(41,31,17),13,FW_BOLD,DT_CENTER);
        } else {
            fill(dc,224,498,708,55,panel);
            text(dc,240,498,660,55,!settings.cpuTemperature?L"CPU 温度采集已关闭":
                !active?L"采集已暂停":snapshot.heat.state==ThermalState::NativeError?
                nativeStatus(snapshot.heat.sensor):thermalStatus(snapshot.heat.state),muted,12);
        }
    }
    fill(dc,224,568,708,112,RGB(25,33,39));
    text(dc,240,577,200,25,L"悬浮层预览",white,14,FW_BOLD);
    text(dc,799,577,117,25,L"当前数据",muted,11,FW_NORMAL,DT_RIGHT);
    fill(dc,240,609,676,56,RGB(39,63,86));
    fill(dc,251,614,654,46,RGB(28,42,56));
    std::wstring preview;
    auto add=[&](const wchar_t* label,const std::wstring& v) {
        if (!preview.empty()) preview+=L"   |   ";
        preview+=label; preview+=L" "; preview+=v;
    };
    if (settings.fps) add(L"FPS",values[0]);
    if (settings.usage) add(L"GPU Max",values[1]);
    if (settings.temperature) add(L"GPU",values[2]);
    if (settings.cpu) add(L"CPU",values[3]);
    if (settings.cpuTemperature) add(L"CPU Temp",values[4]);
    if (settings.ram) add(L"RAM",values[5]);
    bool twoLines=settings.hasNetwork() && !preview.empty();
    text(dc,255,614,646,twoLines?23:46,preview,white,12,FW_NORMAL,DT_CENTER);
    if (settings.hasNetwork()) {
        preview.clear();
        const auto& net=snapshot.network;
        if (settings.download) add(L"↓",net.text(NetworkMetric::Download));
        if (settings.upload) add(L"↑",net.text(NetworkMetric::Upload));
        if (settings.received) add(L"RX",net.text(NetworkMetric::Received));
        if (settings.sent) add(L"TX",net.text(NetworkMetric::Sent));
        text(dc,255,twoLines?637:614,646,twoLines?23:46,preview,white,12,FW_NORMAL,DT_CENTER);
    }
    fill(dc,224,696,708,1,line);
    text(dc,224,704,460,32,networkPage?L"↓ 下载    ↑ 上传    RX 累计接收    TX 累计发送":L"关闭指标会停止对应采集",muted,11);
    fill(dc,714,706,92,28,RGB(36,42,47));
    text(dc,714,706,92,28,L"恢复默认",white,12,FW_NORMAL,DT_CENTER);
    fill(dc,815,706,117,28,RGB(37,66,56));
    text(dc,815,706,117,28,visible?L"隐藏悬浮层":L"显示悬浮层",green,12,FW_SEMIBOLD,DT_CENTER);
    RECT client{};
    GetClientRect(hwnd,&client);
    SetStretchBltMode(target,HALFTONE);
    StretchBlt(target,0,0,client.right,client.bottom,dc,0,0,width,height,SRCCOPY);
    SelectObject(dc,previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void SettingsWindow::show(HWND ownerWindow,const Settings& cfg,const Snapshot& s,bool shown,bool isActive) {
    owner=ownerWindow;
    update(cfg,s,shown,isActive);
    if (!hwnd) {
        WNDCLASSW wc{};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=proc;
        wc.lpszClassName=L"FeatherHUD.Settings";
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        RegisterClassW(&wc);
        UINT dpi=GetDpiForSystem();
        RECT r{0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96)};
        AdjustWindowRectExForDpi(&r,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,FALSE,0,dpi);
        hwnd=CreateWindowExW(0,wc.lpszClassName,L"FeatherHUD 设置",
            WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
            CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,owner,nullptr,wc.hInstance,this);
    }
    if (hwnd) { ShowWindow(hwnd,SW_SHOWNORMAL); SetForegroundWindow(hwnd); }
}
void SettingsWindow::update(const Settings& cfg,const Snapshot& s,bool shown,bool isActive) {
    settings=cfg; snapshot=s; visible=shown; active=isActive;
    if (hwnd && IsWindowVisible(hwnd)) InvalidateRect(hwnd,nullptr,FALSE);
}
void SettingsWindow::close() { if (hwnd) DestroyWindow(hwnd); hwnd=nullptr; }
LRESULT CALLBACK SettingsWindow::proc(HWND w,UINT m,WPARAM a,LPARAM b) {
    if (m==WM_NCCREATE) {
        auto self=static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);
        self->hwnd=w;
        SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    auto self=reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    return self?self->message(m,a,b):DefWindowProcW(w,m,a,b);
}
LRESULT SettingsWindow::message(UINT m,WPARAM a,LPARAM b) {
    switch(m) {
    case WM_PAINT: { PAINTSTRUCT ps{}; auto dc=BeginPaint(hwnd,&ps); draw(dc); EndPaint(hwnd,&ps); return 0; }
    case WM_PRINTCLIENT: draw(reinterpret_cast<HDC>(a)); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_DPICHANGED: {
        auto rect=reinterpret_cast<RECT*>(b);
        SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);
        return 0;
    }
    case WM_LBUTTONUP: {
        RECT r{}; GetClientRect(hwnd,&r);
        if (!r.right || !r.bottom) return 0;
        int x=MulDiv(GET_X_LPARAM(b),width,r.right), y=MulDiv(GET_Y_LPARAM(b),height,r.bottom);
        UINT command=0;
        if (x>=14 && x<182 && ((y>=99 && y<139) || (y>=145 && y<185))) {
            networkPage=y>=145;
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        if (networkPage && x>=478 && x<916 && y>=190 && y<228) command=networkMenuId;
        else if (networkPage && x>=224 && x<932 && y>=296 && y<480) {
            constexpr UINT commands[]{downloadId,uploadId,receivedId,sentId};
            command=commands[(y-296)/46];
        } else if (!networkPage && x>=224 && x<932 && y>=208 && y<484) {
            constexpr UINT commands[]{fps,gpu,gpuTemp,cpu,heat,ram};
            command=commands[(y-208)/46];
        } else if (!networkPage && x>=786 && x<916 && y>=509 && y<541 && settings.cpuTemperature &&
                   !settings.useHwinfo && snapshot.heat.state==ThermalState::Authorize) command=authorize;
        else if (y>=706 && y<734 && x>=714 && x<806) command=reset;
        else if (y>=706 && y<734 && x>=815 && x<932) command=showOverlay;
        else if (x>=912 && y<52) { ShowWindow(hwnd,SW_HIDE); return 0; }
        if (command) SendMessageW(owner,settingsCommand,command,0);
        return 0;
    }
    case WM_CLOSE: ShowWindow(hwnd,SW_HIDE); return 0;
    case WM_NCDESTROY: { HWND old=hwnd; hwnd=nullptr; return DefWindowProcW(old,m,a,b); }
    }
    return DefWindowProcW(hwnd,m,a,b);
}
}
