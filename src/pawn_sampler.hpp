#pragma once
#include "therm_decode.hpp"
#include <intrin.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <vector>

namespace native {
class Sampler {
    HMODULE library=nullptr;
    HANDLE device=nullptr;
    using Execute=HRESULT(WINAPI*)(HANDLE,PCSTR,const ULONG64*,SIZE_T,PULONG64,SIZE_T,PSIZE_T);
    Execute execute=nullptr;
    HRESULT (WINAPI* closeDevice)(HANDLE)=nullptr;
    Handle bus;
    Chip kind=Chip::Unknown;
    Code init=Code::Pending;
    DWORD signature=0;

    // Pin the installed x64 restricted driver, ABI library and released modules.
    // The file stays locked against replacement while the DLL is being loaded.
    static bool verified(const std::wstring& path,const char* digest,Handle& file,
                         std::vector<UCHAR>& data) {
        file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (!file.valid() || GetFileType(file.h)!=FILE_TYPE_DISK) return false;
        LARGE_INTEGER length{};
        if (!GetFileSizeEx(file.h,&length) || length.QuadPart<=0 || length.QuadPart>4*1024*1024) return false;
        data.resize(size_t(length.QuadPart));
        DWORD size=0;
        if (!ReadFile(file.h,data.data(),DWORD(data.size()),&size,nullptr) || size!=data.size()) return false;
        UCHAR bytes[32]{};
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,data.data(),size,bytes,sizeof(bytes))<0) return false;
        constexpr char hex[]="0123456789ABCDEF";
        for (auto b:bytes) if (hex[b>>4]!=*digest++ || hex[b&15]!=*digest++) return false;
        return true;
    }
    Code open() {
        int regs[4]{};
        __cpuid(regs,0);
        if (regs[0]<6) return Code::Unsupported;
        char vendor[13]{};
        memcpy(vendor,regs+1,4); memcpy(vendor+4,regs+3,4); memcpy(vendor+8,regs+2,4);
        __cpuid(regs,1);
        signature=regs[0];
        __cpuid(regs,6);
        kind=chip(vendor,signature,regs[0]);
        if (kind==Chip::Unknown) return Code::Unsupported;
        DWORD bytes=0;
        GetLogicalProcessorInformationEx(RelationProcessorPackage,nullptr,&bytes);
        if (!bytes || bytes>65536) return Code::Topology;
        std::vector<UCHAR> data(bytes);
        auto topology=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(data.data());
        if (!GetLogicalProcessorInformationEx(RelationProcessorPackage,topology,&bytes) ||
            topology->Size!=bytes || topology->Processor.GroupCount!=1) return Code::Topology;

        wchar_t image[MAX_PATH]{},root[MAX_PATH]{},programs[MAX_PATH]{};
        DWORD cb=sizeof(image);
        if (RegGetValueW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Services\\PawnIO",L"ImagePath",
            RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,image,&cb)!=ERROR_SUCCESS ||
            _wcsnicmp(image,L"\\SystemRoot\\",12) || wcsstr(image,L"..") ||
            !GetSystemWindowsDirectoryW(root,MAX_PATH)) return Code::Driver;
        Handle driver,dll,blob;
        if (!verified(std::wstring(root)+(image+11),
            "FCA6E7D58B0CF38DBB913A2B9E532F48629145D395F454B16A9F58E97B8D3940",driver,data)) return Code::Driver;
        cb=sizeof(programs);
        if (RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion",
            L"ProgramFilesDir",RRF_RT_REG_SZ,nullptr,programs,&cb)!=ERROR_SUCCESS) return Code::Library;
        std::wstring path=std::wstring(programs)+L"\\PawnIO\\PawnIOLib.dll";
        if (!verified(path,"D71F62627D66983BB9F5B1C269F27BCD8C1B8A46E794377A6330F84C198F4443",dll,data)) return Code::Library;
        library=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) return Code::Library;
        using Version=HRESULT(WINAPI*)(PULONG);
        using Open=HRESULT(WINAPI*)(PHANDLE);
        using Load=HRESULT(WINAPI*)(HANDLE,const UCHAR*,SIZE_T);
        auto version=reinterpret_cast<Version>(GetProcAddress(library,"pawnio_version"));
        auto start=reinterpret_cast<Open>(GetProcAddress(library,"pawnio_open"));
        auto load=reinterpret_cast<Load>(GetProcAddress(library,"pawnio_load"));
        execute=reinterpret_cast<Execute>(GetProcAddress(library,"pawnio_execute"));
        closeDevice=reinterpret_cast<decltype(closeDevice)>(GetProcAddress(library,"pawnio_close"));
        ULONG v=0;
        if (!version || !start || !load || !execute || !closeDevice ||
            FAILED(version(&v)) || v!=0x20000) return Code::Library;
        auto dir=executableDir();
        bool isIntel=kind==Chip::Intel;
        if (dir.empty() || !verified(dir+(isIntel?L"IntelMSR.bin":L"AMDFamily17.bin"),
            isIntel?"30A5A302283DE1E080DFEE99E686ECA91D7E53E911095CB91A320FB961F1CE12":
                    "DAE74615761B78BDF064DFB3E136252DDCC6FC727D88F14738D0E5800D427A91",
            blob,data)) return Code::Module;
        if (FAILED(start(&device)) || !device) return Code::Access;
        DWORD actual=0,got=0;
        if (!DeviceIoControl(device,CTL_CODE(41394u,0x861,METHOD_BUFFERED,FILE_ANY_ACCESS),
            nullptr,0,&actual,sizeof(actual),&got,nullptr) || got!=sizeof(actual) || actual!=0x20200)
            return Code::Driver;
        if (FAILED(load(device,data.data(),data.size()))) return Code::Module;
        if (!isIntel) {
            bus.h=CreateMutexExW(nullptr,L"Global\\Access_PCI",0,SYNCHRONIZE|MUTEX_MODIFY_STATE);
            if (!bus.valid()) return Code::Access;
        }
        return Code::Pending;
    }
    bool read(ULONG64 index,DWORD& value) const {
        ULONG64 raw=0;
        SIZE_T count=0;
        if (execute(device,kind==Chip::Intel?"ioctl_read_msr":"ioctl_read_smn",
            &index,1,&raw,1,&count)!=S_OK || count!=1) return false;
        value=DWORD(raw);
        return true;
    }
    Code sample(int32_t& value) {
        DWORD a=0,b=0;
        if (kind==Chip::Intel) {
            PROCESSOR_NUMBER processor{};
            GetCurrentProcessorNumberEx(&processor);
            GROUP_AFFINITY old{},one{};
            one.Group=processor.Group;
            one.Mask=KAFFINITY(1)<<processor.Number;
            if (!SetThreadGroupAffinity(GetCurrentThread(),&one,&old)) return Code::Topology;
            bool ok=read(0x1a2,a) && read(0x1b1,b);
            if (!SetThreadGroupAffinity(GetCurrentThread(),&old,nullptr)) return Code::Topology;
            return ok?intel(a,b,value):Code::Read;
        }
        auto wait=WaitForSingleObject(bus.h,10);
        if (wait==WAIT_ABANDONED) { ReleaseMutex(bus.h); return Code::Busy; }
        if (wait!=WAIT_OBJECT_0) return Code::Busy;
        bool ok=read(0x59800,a);
        ReleaseMutex(bus.h);
        return ok?amd(a,value):Code::Read;
    }
public:
    Sampler(){ init=open(); }
    ~Sampler(){ if (device && closeDevice) closeDevice(device); if (library) FreeLibrary(library); }
    Reading poll(DWORD seq) {
        Reading r{};
        r.sequence=seq;
        r.signature=signature;
        r.timestamp=ticks();
        r.code=init==Code::Pending?sample(r.milliC):init;
        return r;
    }
};
}
