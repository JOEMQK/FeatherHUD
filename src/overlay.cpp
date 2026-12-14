#include "hud.hpp"
#include <algorithm>
#include <cmath>
#include <dwrite_1.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace hud {
namespace {
struct Renderer final : IDWriteTextRenderer {
    IDWriteBitmapRenderTarget1* bitmap{};
    IDWriteRenderingParams* params{};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** obj) override {
        *obj = nullptr;
        if (id!=__uuidof(IUnknown) && id!=__uuidof(IDWritePixelSnapping) && id!=__uuidof(IDWriteTextRenderer))
            return E_NOINTERFACE;
        *obj = static_cast<IDWriteTextRenderer*>(this);
        AddRef();
        return S_OK;
    }
    // Scoped to the synchronous IDWriteTextLayout::Draw invocation.
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*,BOOL* disabled) override {
        *disabled=FALSE; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*,DWRITE_MATRIX* m) override {
        return bitmap->GetCurrentTransform(m);
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*,float* scale) override {
        *scale=1; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*,FLOAT x,FLOAT y,DWRITE_MEASURING_MODE mode,
        const DWRITE_GLYPH_RUN* run,const DWRITE_GLYPH_RUN_DESCRIPTION*,IUnknown*) override {
        return bitmap->DrawGlyphRun(x,y,mode,run,params,RGB(255,255,255),nullptr);
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*,FLOAT,FLOAT,const DWRITE_UNDERLINE*,IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*,FLOAT,FLOAT,const DWRITE_STRIKETHROUGH*,IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*,FLOAT,FLOAT,IDWriteInlineObject*,BOOL,BOOL,IUnknown*) override { return E_NOTIMPL; }
};

struct Line {
    std::wstring text;
    std::array<DWRITE_TEXT_RANGE,10> spans{};
    int count = 0;
    void add(const wchar_t* name,const std::wstring& reading,const wchar_t* unit=L"") {
        if (count) text += L"   |   ";
        text += name;
        text += L" ";
        UINT32 start = UINT32(text.size());
        text += reading;
        spans[count++] = {start,UINT32(text.size())-start};
        text += unit;
    }
    void add(const wchar_t* name,Value value,const wchar_t* unit,const wchar_t* missing=L"--") {
        add(name,value ? std::to_wstring(std::lround(*value)) : missing,unit);
    }
};
}

struct Overlay::Impl {
    ComPtr<IDWriteFactory> factory;
    ComPtr<IDWriteGdiInterop> interop;
    ComPtr<IDWriteRenderingParams> params;
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteBitmapRenderTarget1> target;
    Settings previous;
    std::wstring previousText;
    int font = 0;
    bool editing = false;
    int width = 0, height = 0;
    bool init(int px) {
        if (!factory && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(factory.GetAddressOf())))) return false;
        if (!interop && FAILED(factory->GetGdiInterop(&interop))) return false;
        if (!params && FAILED(factory->CreateRenderingParams(&params))) return false;
        if (!format || font != px) {
            if (FAILED(factory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(px),L"en-us",&format))) return false;
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font=px;
        }
        return true;
    }

    bool paint(HWND hwnd,const Settings& cfg,const Snapshot& s,bool edit,bool force) {
        Line line;
        if (cfg.fps) line.add(cfg.mode==Mode::Display ? L"Display FPS" : cfg.mode==Mode::Application ? L"App FPS" : L"Present FPS",s.fps,L"");
        if (cfg.usage) line.add(L"GPU Max",s.usage,L"%");
        if (cfg.temperature) line.add(L"GPU",s.temperature,L"°C");
        if (cfg.cpu) line.add(L"CPU",s.cpu,L"%");
        if (cfg.cpuTemperature && s.heat.state==ThermalState::Authorize)
            line.add(L"CPU Temp",{},L"",L"待授权");
        else if (cfg.cpuTemperature) line.add(s.heat.state==ThermalState::Die ? L"CPU Die" :
            s.heat.state==ThermalState::Control ? L"CPU Tctl" :
            (s.heat.state==ThermalState::Package || s.heat.state==ThermalState::NativePackage) ?
            L"CPU Pkg" : L"CPU Temp",s.heat.degrees,L"°C");
        if (cfg.ram) line.add(L"RAM",s.ram,L"%");
        if (cfg.download) line.add(L"↓",s.network.text(NetworkMetric::Download));
        if (cfg.upload) line.add(L"↑",s.network.text(NetworkMetric::Upload));
        if (cfg.received) line.add(L"RX",s.network.text(NetworkMetric::Received));
        if (cfg.sent) line.add(L"TX",s.network.text(NetworkMetric::Sent));
        int px=MulDiv(cfg.font,GetDpiForWindow(hwnd),96);
        if (!force && px==font && cfg==previous && edit==editing && line.text==previousText) return true;
        if (line.text.empty() || !init(px)) return false;
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(factory->CreateTextLayout(line.text.c_str(),UINT32(line.text.size()),format.Get(),8192,512,&layout))) return false;
        for(int i=0;i<line.count;++i) layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD,line.spans[i]);
        DWRITE_TEXT_METRICS tm{};
        if (FAILED(layout->GetMetrics(&tm))) return false;
        int padding = std::max(3,px/3);
        int w = int(std::ceil(tm.width))+padding*2, h=int(std::ceil(tm.height))+padding;
        // Keep a small reserve for changing digits. Never shrink on an ordinary sample.
        if (height==h && cfg==previous) w=std::max(w,width);
        else w+=px;
        if (!target || w!=width || h!=height) {
            ComPtr<IDWriteBitmapRenderTarget> base;
            if (FAILED(interop->CreateBitmapRenderTarget(nullptr,w,h,&base)) || FAILED(base.As(&target))) return false;
            if (FAILED(target->SetPixelsPerDip(1)) || FAILED(target->SetTextAntialiasMode(DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE))) return false;
            width=w; height=h;
        }
        auto dc=target->GetMemoryDC();
        DIBSECTION dib{};
        if (!GetObjectW(GetCurrentObject(dc,OBJ_BITMAP),sizeof(dib),&dib) || !dib.dsBm.bmBits ||
            dib.dsBm.bmBitsPixel!=32 || dib.dsBm.bmWidthBytes!=w*4) return false;
        auto* pixels=static_cast<uint32_t*>(dib.dsBm.bmBits);
        GdiFlush();
        std::fill_n(pixels,w*h,0u);
        Renderer renderer;
        renderer.bitmap=target.Get();
        renderer.params=params.Get();
        if (FAILED(layout->Draw(nullptr,&renderer,float(padding),float(padding)/2))) return false;
        GdiFlush();
        unsigned bg=unsigned(edit?std::max(cfg.background,55):cfg.background)*255/100;
        unsigned ink=0;
        for(int i=0;i<w*h;++i) {
            unsigned a=(pixels[i]>>24)*cfg.opacity/100;
            ink |= a;
            unsigned alpha=a+(bg*(255-a)+127)/255;
            auto channel=[a](unsigned c){return (a*c+127)/255;};
            pixels[i]=(alpha<<24)|(channel(GetRValue(cfg.color))<<16)|
                      (channel(GetGValue(cfg.color))<<8)|channel(GetBValue(cfg.color));
        }
        if (!ink) return false;
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        SIZE size{w,h};
        POINT src{};
        if (!UpdateLayeredWindow(hwnd,nullptr,nullptr,&size,dc,&src,0,&blend,ULW_ALPHA)) return false;
        previous=cfg;
        previousText=std::move(line.text);
        editing=edit;
        return true;
    }
};
Overlay::Overlay():p(std::make_unique<Impl>()) {}
Overlay::~Overlay() = default;
bool Overlay::draw(HWND window,const Settings& cfg,const Snapshot& s,bool edit,bool force) {
    return p->paint(window,cfg,s,edit,force);
}
}
