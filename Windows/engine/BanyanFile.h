// RawLens for Windows · GPL-3.0-only
#pragma once
#include "BanyanPort.h"
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace banyan::port {
// Read-only, position-independent file access. Never use a shared seek
// position: Sony tiles, Canon bands and DNG strips can be decoded in parallel.
class File {
#ifdef _WIN32
    HANDLE handle=INVALID_HANDLE_VALUE;
    struct ReadEvent {
        HANDLE value=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        ~ReadEvent(){if(value)CloseHandle(value);}
    };
    static std::wstring widePath(const char* utf8){
        int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8,-1,nullptr,0);
        if(n<=1)return {};
        std::wstring path(size_t(n),L'\0');
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8,-1,path.data(),n))return {};
        path.resize(size_t(n-1));
        std::replace(path.begin(),path.end(),L'/',L'\\');
        if(path.size()<MAX_PATH || path.rfind(L"\\\\?\\",0)==0)return path;
        DWORD len=GetFullPathNameW(path.c_str(),0,nullptr,nullptr);
        if(!len)return {};
        std::wstring full(len,L'\0');
        DWORD chars=GetFullPathNameW(path.c_str(),len,full.data(),nullptr);
        if(!chars || chars>=len)return {};
        full.resize(chars);
        return full.rfind(L"\\\\",0)==0 ? L"\\\\?\\UNC\\"+full.substr(2) : L"\\\\?\\"+full;
    }
#else
    int handle=-1;
#endif
    uint64_t bytes=0;
public:
    explicit File(const char* path){
        if(!path || !*path)return;
#ifdef _WIN32
        const auto wide=widePath(path);
        if(wide.empty())return;
        handle=CreateFileW(wide.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                           nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
        if(handle==INVALID_HANDLE_VALUE)return;
        LARGE_INTEGER length{};
        if(GetFileType(handle)==FILE_TYPE_DISK && GetFileSizeEx(handle,&length) && length.QuadPart>0)
            bytes=uint64_t(length.QuadPart);
#else
        handle=::open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK);
        struct stat s{};
        if(handle>=0 && !fstat(handle,&s) && S_ISREG(s.st_mode) && s.st_size>0)
            bytes=uint64_t(s.st_size);
#endif
    }
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    ~File(){
#ifdef _WIN32
        if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);
#else
        if(handle>=0)::close(handle);
#endif
    }
    uint64_t length()const{return bytes;}
    bool read(uint64_t at,void* data,size_t n)const{
        if(at>bytes || n>bytes-at || (!data && n))return false;
        auto out=static_cast<uint8_t*>(data);
        while(n){
            const size_t chunk=std::min<size_t>(n,8u<<20);
#ifdef _WIN32
            // One event per calling thread. The OVERLAPPED and destination
            // remain alive until the operation completes, even on a short read.
            thread_local ReadEvent done;
            if(!done.value)return false;
            OVERLAPPED io{};
            io.Offset=DWORD(at);
            io.OffsetHigh=DWORD(at>>32);
            io.hEvent=done.value;
            DWORD got=0;
            if(!ReadFile(handle,out,DWORD(chunk),&got,&io) && GetLastError()!=ERROR_IO_PENDING)return false;
            if(!GetOverlappedResult(handle,&io,&got,TRUE) || !got)return false;
#else
            auto got=::pread(handle,out,chunk,off_t(at));
            if(got<0 && errno==EINTR)continue;
            if(got<=0)return false;
#endif
            at+=size_t(got);n-=size_t(got);out+=size_t(got);
        }
        return true;
    }
};
}
