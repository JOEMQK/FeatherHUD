// Ordinary user. Produce real hardware presents and receive fixed-size benchmark
// records. The measurement process never opens output files as administrator.
#include "therm_protocol.hpp"
#include <shellapi.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
using Microsoft::WRL::ComPtr;
using namespace native;
#define REQUIRE(x) if (!(x)) { printf("scene error %d (%lu)\n",__LINE__,GetLastError()); return 1; }
int wmain() {
    setvbuf(stdout,nullptr,_IONBF,0);
    Names names(GetCurrentProcessId(),ticks());
    Handle pipe(CreateNamedPipeW(names.pipe.c_str(),PIPE_ACCESS_INBOUND|FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_NOWAIT|PIPE_REJECT_REMOTE_CLIENTS,1,0,65536,0,nullptr));
    REQUIRE(pipe.valid());
    HWND window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"FeatherHUD · D3D11",
        WS_POPUP,12,92,640,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(window);
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width=640; desc.BufferDesc.Height=128;
    desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;
    desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount=2;
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.OutputWindow=window; desc.Windowed=TRUE;
    ComPtr<IDXGISwapChain> chain;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    REQUIRE(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context)));
    ComPtr<ID3D11Texture2D> buffer;
    ComPtr<ID3D11RenderTargetView> view;
    REQUIRE(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&buffer))) &&
            SUCCEEDED(device->CreateRenderTargetView(buffer.Get(),nullptr,&view)));
    auto exe=executableDir()+L"FeatherBench.exe";
    SHELLEXECUTEINFOW se{};
    se.cbSize=sizeof(se); se.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    se.lpVerb=L"runas"; se.lpFile=exe.c_str(); se.lpParameters=names.key.c_str(); se.nShow=SW_HIDE;
    REQUIRE(ShellExecuteExW(&se));
    Handle test(se.hProcess);
    ShowWindow(window,SW_SHOWNOACTIVATE);
    unsigned frames=0;
    auto start=GetTickCount64();
    for (;;) {
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        char line[768]{};
        DWORD n=0;
        while(ReadFile(pipe.h,line,sizeof(line)-1,&n,nullptr) && n) fwrite(line,1,n,stdout);
        if (WaitForSingleObject(test.h,0)!=WAIT_TIMEOUT) break;
        REQUIRE(GetTickCount64()-start<340000);
        float color[]={0.012f,0.09f+0.0001f*float(frames%200),0.1f,1.f};
        ID3D11RenderTargetView* target=view.Get();
        context->OMSetRenderTargets(1,&target,nullptr);
        context->ClearRenderTargetView(target,color);
        REQUIRE(SUCCEEDED(chain->Present(1,0)));
        ++frames;
    }
    DWORD code=1;
    GetExitCodeProcess(test.h,&code);
    printf("scene frames=%u process exit=%lu\n",frames,code);
    return int(code);
}
