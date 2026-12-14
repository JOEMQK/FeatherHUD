#include "pawn_sampler.hpp"

namespace {
bool sameUser(HANDLE parent) {
    native::Handle a,b;
    if (!OpenProcessToken(parent,TOKEN_QUERY,&a.h) ||
        !OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&b.h)) return false;
    alignas(TOKEN_USER) BYTE x[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
    alignas(TOKEN_USER) BYTE y[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
    DWORD n=0;
    return GetTokenInformation(a.h,TokenUser,x,sizeof(x),&n) &&
        GetTokenInformation(b.h,TokenUser,y,sizeof(y),&n) &&
        EqualSid(reinterpret_cast<TOKEN_USER*>(x)->User.Sid,reinterpret_cast<TOKEN_USER*>(y)->User.Sid);
}
}

int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR args,int) {
    using namespace native;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    DWORD pid=0,session=0,self=0;
    uint64_t nonce=0;
    if (swscanf_s(args,L"%lu-%llu",&pid,&nonce)!=2 || !pid || !nonce) return 1;
    Names names(pid,nonce);
    if (names.key!=args) return 1;
    Handle parent(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    if (!parent.valid() || !sameUser(parent.h) || !ProcessIdToSessionId(pid,&session) ||
        !ProcessIdToSessionId(GetCurrentProcessId(),&self) || self!=session) return 2;
    Handle request(OpenEventW(SYNCHRONIZE,FALSE,names.request.c_str()));
    Handle stop(OpenEventW(SYNCHRONIZE,FALSE,names.stop.c_str()));
    Handle ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,names.ready.c_str()));
    if (!request.valid() || !ready.valid() || !stop.valid()) return 3;
    Handle pipe(CreateFileW(names.pipe.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                            SECURITY_SQOS_PRESENT|SECURITY_ANONYMOUS,nullptr));
    ULONG server=0;
    if (!pipe.valid() || !GetNamedPipeServerProcessId(pipe.h,&server) || server!=pid) return 4;
    DWORD pipeMode=PIPE_NOWAIT;
    if (!SetNamedPipeHandleState(pipe.h,&pipeMode,nullptr,nullptr)) return 4;
    HANDLE waits[]{parent.h,stop.h,request.h};
    DWORD seq=0;
    Sampler cpu;
    if (!SetEvent(ready.h)) return 5;
    ULONGLONG next=0;
    while (WaitForMultipleObjects(3,waits,FALSE,INFINITE)==WAIT_OBJECT_0+2) {
        auto now=GetTickCount64();
        if (now<next && WaitForMultipleObjects(2,waits,FALSE,DWORD(next-now))!=WAIT_TIMEOUT) break;
        auto result=cpu.poll(++seq);
        next=GetTickCount64()+1950;
        DWORD sent=0;
        if (!WriteFile(pipe.h,&result,sizeof(result),&sent,nullptr) || sent!=sizeof(result) ||
            !SetEvent(ready.h)) break;
    }
    return 0;
}
