#pragma once
#include "hud.hpp"
#include "therm_protocol.hpp"
namespace hud {
class HeatClient {
    native::Handle pipe,request,ready,stop,process;
    DWORD sequence=0;
    bool pending=false;
    native::Code state=native::Code::Pending;
public:
    ~HeatClient();
    bool start(HWND owner);
    CpuHeat sample();
    HANDLE handle() const { return process.h; }
};
}
