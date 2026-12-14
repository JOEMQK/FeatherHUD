#include "hud.hpp"
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>

namespace hud {
using namespace winrt::Windows::Data::Json;

Settings parse(const std::wstring& text) {
    Settings s;
    if (text.size() > 16384) return s;
    try {
        auto o = JsonObject::Parse(text);
        if (o.GetNamedNumber(L"schemaVersion") != 1) return {};
        auto number = [&](const wchar_t* key, int minimum, int maximum, int fallback) {
            auto value = o.GetNamedNumber(key,fallback);
            return value >= minimum && value <= maximum && int(value)==value ? int(value) : fallback;
        };
        s.font = number(L"fontSizeDip",10,48,s.font);
        int rgb = number(L"textColorRGB",0,0xffffff,0xffffff);
        s.color = RGB(rgb>>16,rgb>>8,rgb);
        s.opacity = number(L"textOpacity",10,100,s.opacity);
        s.background = number(L"backgroundOpacity",0,100,s.background);
        s.x = number(L"offsetXDip",-32768,32768,0);
        s.y = number(L"offsetYDip",-32768,32768,16);
        s.mode = Mode(number(L"fpsMode",0,2,0));
        s.monitor = o.GetNamedString(L"monitor",L"");
        s.adapter = o.GetNamedString(L"adapter",L"");
        if (s.monitor.size()>64 || s.adapter.size()>128) return {};
        s.fps = o.GetNamedBoolean(L"fps",true);
        s.cpu = o.GetNamedBoolean(L"cpu",true);
        s.temperature = o.GetNamedBoolean(L"gpuTemperature",true);
        s.usage = o.GetNamedBoolean(L"gpuUsage",true);
        s.cpuTemperature = o.GetNamedBoolean(L"cpuTemperature",s.cpu);
        s.useHwinfo = o.GetNamedString(L"cpuTemperatureSource",L"pawnio")==L"hwinfo";
        // Preserve a deliberately empty HUD when migrating older settings.
        s.ram = o.GetNamedBoolean(L"ram",s.cpu || s.cpuTemperature || s.fps || s.usage || s.temperature);
        // Add speeds to the old default layout, preserve custom subsets and empty HUDs.
        bool defaults=s.cpu && s.cpuTemperature && s.fps && s.usage && s.temperature && s.ram;
        s.download=o.GetNamedBoolean(L"download",defaults);
        s.upload=o.GetNamedBoolean(L"upload",defaults);
        s.received=o.GetNamedBoolean(L"received",false);
        s.sent=o.GetNamedBoolean(L"sent",false);
        s.networkKey=o.GetNamedString(L"networkInterface",L"");
        if (s.networkKey.size()>38) s.networkKey.clear();
    } catch (...) { return {}; }
    return s;
}
std::wstring serialize(const Settings& s) {
    JsonObject o;
    auto number = [&](const wchar_t* key, int value) { o.SetNamedValue(key,JsonValue::CreateNumberValue(value)); };
    number(L"schemaVersion",1);
    number(L"fontSizeDip",s.font);
    number(L"textColorRGB",GetRValue(s.color)<<16 | GetGValue(s.color)<<8 | GetBValue(s.color));
    number(L"textOpacity",s.opacity);
    number(L"backgroundOpacity",s.background);
    number(L"offsetXDip",s.x);
    number(L"offsetYDip",s.y);
    number(L"fpsMode",int(s.mode));
    o.SetNamedValue(L"monitor",JsonValue::CreateStringValue(s.monitor));
    o.SetNamedValue(L"adapter",JsonValue::CreateStringValue(s.adapter));
    o.SetNamedValue(L"fps",JsonValue::CreateBooleanValue(s.fps));
    o.SetNamedValue(L"cpu",JsonValue::CreateBooleanValue(s.cpu));
    o.SetNamedValue(L"cpuTemperature",JsonValue::CreateBooleanValue(s.cpuTemperature));
    o.SetNamedValue(L"cpuTemperatureSource",JsonValue::CreateStringValue(s.useHwinfo ? L"hwinfo" : L"pawnio"));
    o.SetNamedValue(L"ram",JsonValue::CreateBooleanValue(s.ram));
    o.SetNamedValue(L"download",JsonValue::CreateBooleanValue(s.download));
    o.SetNamedValue(L"upload",JsonValue::CreateBooleanValue(s.upload));
    o.SetNamedValue(L"received",JsonValue::CreateBooleanValue(s.received));
    o.SetNamedValue(L"sent",JsonValue::CreateBooleanValue(s.sent));
    o.SetNamedValue(L"networkInterface",JsonValue::CreateStringValue(s.networkKey));
    o.SetNamedValue(L"gpuTemperature",JsonValue::CreateBooleanValue(s.temperature));
    o.SetNamedValue(L"gpuUsage",JsonValue::CreateBooleanValue(s.usage));
    return std::wstring(o.Stringify());
}

static std::filesystem::path path() {
    PWSTR raw = nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&raw));
    std::filesystem::path root(raw);
    CoTaskMemFree(raw);
    return root / L"FeatherHUD" / L"settings.json";
}
Settings load() {
    try {
        std::ifstream in(path(),std::ios::binary | std::ios::ate);
        auto length = in.tellg();
        if (length <= 0 || length > 16384) return {};
        std::string bytes(size_t(length),'\0');
        if (!in.seekg(0).read(bytes.data(),length)) return {};
        return parse(std::wstring(winrt::to_hstring(bytes)));
    } catch (...) { return {}; }
}
bool save(const Settings& s) {
    try {
        auto dest = path();
        std::filesystem::create_directories(dest.parent_path());
        auto tmp = dest.wstring() + L".tmp";
        auto bytes = winrt::to_string(serialize(s));
        std::ofstream out(tmp,std::ios::binary);
        out << bytes;
        out.close();
        if (out && MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(tmp.c_str());
    } catch (...) {}
    return false;
}
}
