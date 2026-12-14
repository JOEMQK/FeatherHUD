#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace hud {
enum class Mode { Display, Application, Present };
struct Settings {
    bool fps = true, cpu = true, cpuTemperature = true, temperature = true, usage = true, ram = true;
    bool download = true, upload = true, received = false, sent = false;
    std::wstring networkKey; // InterfaceGuid, empty for automatic selection
    bool useHwinfo = false;
    Mode mode = Mode::Display;
    int font = 16, opacity = 100, background = 0;
    COLORREF color = RGB(255,255,255);
    int x = 0, y = 16; // DIP offset from top center
    std::wstring monitor, adapter; // empty = primary display and unambiguous GPU
    bool hasNetwork() const { return download || upload || received || sent; }
    bool hasUsage() const { return cpu || usage || ram || hasNetwork(); }
    bool any() const { return fps || cpuTemperature || temperature || hasUsage(); }
    bool operator==(const Settings&) const = default;
};
Settings load();
bool save(const Settings&);
Settings parse(const std::wstring&);
std::wstring serialize(const Settings&);

using Value = std::optional<double>;
inline uint64_t qpc() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
inline uint64_t frequency() {
    static const auto f = [] { LARGE_INTEGER v; QueryPerformanceFrequency(&v); return v.QuadPart; }();
    return f;
}

enum class ThermalState { Waiting, Missing, Denied, Busy, Invalid, Stale, Unsupported, Ambiguous, Package, Die,
                          Authorize, NativeError, NativePackage, Control };
struct CpuHeat {
    ThermalState state=ThermalState::Waiting;
    Value degrees{};
    uint64_t expires=0;
    DWORD sensor=0, instance=0, reading=0;
};
CpuHeat hwinfoHeat();
const wchar_t* nativeStatus(DWORD error);
const wchar_t* thermalStatus(ThermalState);

struct NetworkInterface {
    std::wstring name, key;
    uint64_t luid = 0;
    bool online = false, physical = false, tunnel = false;
    uint64_t metric = UINT64_MAX; // Best default route, including interface cost
    GUID guid{};
};
using NetworkList = std::vector<NetworkInterface>;
struct NetworkCounters {
    uint64_t luid = 0, at = 0, received = 0, sent = 0;
};
enum class NetworkState { Waiting, Offline, Missing, Error, Baseline, Reset, Ready, Stale };
enum class NetworkMetric { Download, Upload, Received, Sent };
struct NetworkSample {
    std::shared_ptr<const NetworkList> interfaces;
    size_t selected = SIZE_MAX;
    NetworkCounters counters;
    Value download, upload;
    NetworkState state = NetworkState::Waiting;
    const NetworkInterface* current() const {
        return interfaces && selected<interfaces->size() ? &(*interfaces)[selected] : nullptr;
    }
    std::wstring text(NetworkMetric metric) const;
    void invalidate(NetworkState reason) {
        counters={}; download.reset(); upload.reset(); state=reason;
    }
};
const wchar_t* networkStatus(NetworkState);

struct Snapshot {
    CpuHeat heat;
    NetworkSample network;
    Value fps, usage, temperature, cpu, ram;
    DWORD pid = 0;
    uint64_t lastFrame = 0, cpuAt = 0, usageAt = 0, temperatureAt = 0, ramAt = 0;
    std::wstring frameStatus, gpuStatus;
    uint64_t chain = 0;
    unsigned presentMode = 0, lost = 0, buffers = 0;
    std::array<unsigned,5> traceStats{};
};
struct CpuTimes { uint64_t idle, kernel, user; };
Value cpuDelta(CpuTimes a, CpuTimes b);
Value physicalMemoryPercent(uint64_t total, uint64_t available);
Value sampleRam();
class Cpu {
    std::optional<CpuTimes> previous;
public:
    Value sample();
};

struct Adapter {
    std::wstring name, key;
    LUID luid;
};
std::vector<Adapter> adapters();
class Gpu {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    Gpu();
    ~Gpu();
    void sample(const Settings&, bool usageDue, bool temperatureDue, Snapshot&);
    const std::vector<Adapter>& available() const;
};

class Frames {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    Frames();
    ~Frames();
    DWORD start(DWORD pid, Mode mode, uint64_t expectedCreation = 0);
    bool poll(Snapshot&);
    HANDLE process() const;
};

class Overlay {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    Overlay();
    ~Overlay();
    bool draw(HWND window, const Settings&, const Snapshot&, bool editing, bool force = false);
};
}
