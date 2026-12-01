#pragma once
#include "app/atomic_text_file.h"
#ifndef _WIN32
#include <sys/file.h>
#include <sys/stat.h>
#endif

namespace locus::app {
// Nonblocking process-scoped lease on a regular file. Never follow links.
class ExclusiveFileLock {
public:
    ExclusiveFileLock()=default;
    ExclusiveFileLock(const ExclusiveFileLock&)=delete;
    ~ExclusiveFileLock(){
#ifdef _WIN32
        if(handle_!=INVALID_HANDLE_VALUE)CloseHandle(handle_);
#else
        if(fd_>=0)::close(fd_);
#endif
    }
    bool Open(const std::filesystem::path& path){
#ifdef _WIN32
        handle_=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        return handle_!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(handle_,&info)&&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
#else
        fd_=::open(path.c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);
        struct stat info{};
        return fd_>=0&&::fstat(fd_,&info)==0&&S_ISREG(info.st_mode)&&::flock(fd_,LOCK_EX|LOCK_NB)==0;
#endif
    }
private:
#ifdef _WIN32
    HANDLE handle_=INVALID_HANDLE_VALUE;
#else
    int fd_=-1;
#endif
};
} // namespace locus::app
