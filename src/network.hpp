#pragma once
#include "hud.hpp"
#include <atomic>

namespace hud {
size_t selectNetwork(const NetworkList&,const std::wstring& key);
void networkDelta(NetworkSample&,NetworkCounters next,uint64_t hz);
std::wstring formatBytes(double bytes,bool perSecond);

// The worker owns the cache. Windows change callbacks only set a dirty bit.
class Network {
    std::wstring key;
    std::atomic<bool> dirty{true};
    HANDLE interfaces=nullptr, routes=nullptr;
    ULONGLONG refreshAt=0;
    bool refresh(NetworkSample&,ULONGLONG now);
public:
    explicit Network(const std::wstring& key);
    ~Network();
    void sample(NetworkSample&);
};
}
