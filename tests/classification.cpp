#include "frame_filter.hpp"
#include <cstdio>
using namespace hud;
#define CHECK(expr) do { if (!(expr)) { std::printf("FAIL %d %s\n",__LINE__,#expr); return 1; } } while(0)

int main() {
    unsigned submissions=0, applications=0, displays=0;
    PresentEvent e;
    e.ProcessId=12;
    e.Runtime=Runtime::DXGI;
    auto count=[&](Mode mode, unsigned& n) {
        return classify(e,mode,12,100,[&](uint64_t t){ if (!t) return false; ++n; return true; });
    };
    for (int i=0; i<100; ++i) {
        e.PresentStartTime=100+i*10;
        e.FinalState=i<90 ? PresentResult::Presented : PresentResult::Discarded;
        e.Displayed={{FrameType::Application,e.PresentStartTime+1}};
        if (i<30) e.Displayed.emplace_back(FrameType::Intel_XEFG,e.PresentStartTime+2);
        if (i<5) e.Displayed.emplace_back(FrameType::Repeated,e.PresentStartTime+3);
        CHECK(count(Mode::Display,displays)==Classification::Ok);
        CHECK(count(Mode::Application,applications)==Classification::Ok);
        CHECK(count(Mode::Present,submissions)==Classification::Ok);
    }
    CHECK(submissions==100 && applications==90 && displays==120);
    e.FinalState=PresentResult::Presented;
    e.Displayed={{FrameType::NotSet,1110}};
    CHECK(count(Mode::Application,applications)==Classification::Unmarked);
    e.IsLost=true;
    CHECK(count(Mode::Display,displays)==Classification::Invalid);
    e.IsLost=false;
    e.PresentFailed=true;
    CHECK(count(Mode::Present,submissions)==Classification::Ok);
    e.PresentFailed=false;
    e.Runtime=Runtime::Other;
    CHECK(count(Mode::Present,submissions)==Classification::Ok);
    e.ProcessId=13;
    CHECK(count(Mode::Display,displays)==Classification::Ok);
    e.ProcessId=12;
    e.PresentStartTime=99;
    CHECK(count(Mode::Display,displays)==Classification::Ok);
    CHECK(submissions==100 && applications==90 && displays==120);
    puts("100 submitted, 90 application, 120 displayed. OK");
}
