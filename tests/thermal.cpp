#include "cpu_heat.hpp"
#include "therm_client.hpp"
#include "therm_decode.hpp"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>
using namespace hud;
#define CHECK(x) do { if (!(x)) { printf("Failure at %d: %s\n",__LINE__,#x); return 1; } } while (0)
template<class T> void put(char* p,T v) { memcpy(p,&v,sizeof(v)); }

int main(int argc,char** argv) {
    if (argc==2 && std::string(argv[1])=="--probe") {
        auto t=hwinfoHeat();
        printf("CPU source status %d. ",int(t.state));
        if (t.degrees) printf("%.1f C\n",*t.degrees);
        else puts("No confirmed temperature");
        return 0;
    }
    if (argc==2 && std::string(argv[1])=="--pawnio") {
        HeatClient client;
        bool ok=client.start(nullptr);
        for (int i=0;i<4;++i) {
            auto t=client.sample();
            printf("started=%d code=%lu model=%08lx sample=%lu degrees=%.3f\n",ok,
                t.sensor,t.instance,t.reading,t.degrees.value_or(-1));
            if (!t.degrees) return 2;
            if (i<3) Sleep(2000);
        }
        return 0;
    }
    using native::Chip;
    using native::Code;
    CHECK(native::chip("GenuineIntel",0x90675,0x41)==Chip::Intel);
    CHECK(native::chip("GenuineIntel",0x90675,1)==Chip::Unknown);
    CHECK(native::chip("AuthenticAMD",0x870f10,0)==Chip::Amd);
    CHECK(native::chip("AuthenticAMD",0xa20f12,0)==Chip::Amd);
    CHECK(native::chip("AuthenticAMD",0xa60f12,0)==Chip::Amd);
    CHECK(native::chip("AuthenticAMD",0x800f12,0)==Chip::Unknown);
    CHECK(native::chip("Unknown",0x90675,0x41)==Chip::Unknown);
    int32_t milliC=0;
    CHECK(native::intel(100<<16,0x80000000u|(55<<16),milliC)==Code::IntelPackage && milliC==45000);
    CHECK(native::intel(0,0x80000000u,milliC)==Code::Invalid);
    CHECK(native::intel(100<<16,55<<16,milliC)==Code::Invalid);
    CHECK(native::intel(100<<16,0xffffffff,milliC)==Code::Invalid);
    CHECK(native::intel(95<<16,0x80000000u|(95<<16),milliC)==Code::Invalid);
    CHECK(native::amd(400u<<21,milliC)==Code::AmdControl && milliC==50000);
    CHECK(native::amd((792u<<21)|(1u<<19),milliC)==Code::AmdControl && milliC==50000);
    CHECK(native::amd((792u<<21)|(3u<<16),milliC)==Code::AmdControl && milliC==50000);
    CHECK(native::amd(0xffffffff,milliC)==Code::Invalid);
    CHECK(native::amd(0,milliC)==Code::Invalid);
    using enum ThermalState;
    auto base=L"Local\\FeatherHUD.test."+std::to_wstring(GetCurrentProcessId());
    auto gate=base+L".mutex";
    auto read=[&]{ return sm2::read(base.c_str(),gate.c_str()); };
    CHECK(read().state==Missing);
    HANDLE file=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,4096,base.c_str());
    CHECK(file && GetLastError()!=ERROR_ALREADY_EXISTS);
    auto p=static_cast<char*>(MapViewOfFile(file,FILE_MAP_WRITE,0,0,4096));
    CHECK(p && read().state==Missing);
    HANDLE lock=CreateMutexW(nullptr,FALSE,gate.c_str());
    CHECK(lock && GetLastError()!=ERROR_ALREADY_EXISTS);
    auto now=std::time(nullptr);
    memcpy(p,"HWiS",4);
    put(p+4,2u); put(p+8,1u); put(p+12,now);
    put(p+20,48u); put(p+24,392u); put(p+28,1u);
    put(p+32,440u); put(p+36,460u); put(p+40,1u);
    auto s=p+48, r=p+440;
    put(s,100u); put(s+4,2u);
    strcpy_s(s+8,128,"CPU [#0]: Intel Core i5-12400F: DTS");
    put(r,1u); put(r+4,0u); put(r+8,0x1000001u);
    strcpy_s(r+12,128,"CPU Package");
    strcpy_s(r+444,16,"°C");
    put(r+284,65.5);
    auto t=read();
    CHECK(t.state==Package && t.degrees==65.5 && t.expires>qpc());
    CHECK(t.sensor==100 && t.instance==2 && t.reading==0x1000001);
    strcpy_s(r+12,128,"Core Max");
    strcpy_s(r+140,128,"CPU Package");
    CHECK(read().state==Unsupported);
    strcpy_s(s+8,128,"CPU [#0]: AMD Ryzen 7: Enhanced");
    strcpy_s(r+12,128,"CPU (Tctl/Tdie)");
    CHECK(read().state==Unsupported);
    strcpy_s(r+12,128,"CPU Die (average)");
    CHECK(read().state==Die && read().degrees==65.5);
    put(r+284,std::numeric_limits<double>::quiet_NaN());
    CHECK(read().state==Invalid);
    put(r+284,54.);
    strcpy_s(r+444,16,"°F");
    CHECK(read().state==Invalid);
    strcpy_s(r+444,16,"℃");
    put(p+40,2u);
    memcpy(r+460,r,460);
    CHECK(read().state==Ambiguous);
    put(p+40,1u);
    put(p+12,now-10);
    CHECK(read().state==Stale);
    put(p+12,now+60);
    CHECK(read().state==Stale);
    put(p+12,now);
    put(r+4,1u);
    CHECK(read().state==Invalid);
    put(r+4,0u);
    put(p+32,0xfffffff0u);
    CHECK(read().state==Invalid);
    put(p+32,8192u);
    CHECK(read().state==Invalid);
    put(p+32,440u);
    put(p+4,1u); put(p+24,264u); put(p+36,316u);
    strcpy_s(r+268,16,"\xB0" "C");
    CHECK(read().state==Die && read().degrees==54.);
    memcpy(p,"DEAD",4);
    CHECK(read().state==Stale);
    UnmapViewOfFile(p);
    CloseHandle(file);
    CloseHandle(lock);
    CHECK(read().state==Missing);
    puts("SM2 temperature checks passed");
}
