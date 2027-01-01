#ifndef __THREAD_UTIL_H__
#define __THREAD_UTIL_H__

#include <string>
#include <thread>

// #if defined(_WIN32)
// #    include <Windows.h>
// #    include <processthreadsapi.h>
// #elif defined(__linux__)
// #    include <pthread.h>
// #    include <sched.h>
// #    include <sys/syscall.h>
// #    include <unistd.h>
// #elif defined(__APPLE__)
// #    include <pthread.h>
// #endif

#ifdef _WIN32
#    define WIN32_LEAN_AND_MEAN
#endif
#ifdef _WIN32
#    include <windows.h> // must come before processthreadsapi.h
#endif
#ifdef _WIN32
#    include <processthreadsapi.h>
#endif
#ifdef _WIN32
#    include <stringapiset.h>
#endif
#ifdef _WIN32
#    include <cstring>
#else
#    include <pthread.h>
#    include <sched.h>
#    include <unistd.h> // gettid (Android)
#endif

class ThreadUtil
{
public:
    /**
     * 绑定线程到指定 CPU 核心
     */
    static bool setThreadCore(std::thread& t, int coreId)
    {
        if (coreId < 0)
            return false;

#if defined(_WIN32)
        DWORD_PTR mask   = 1ULL << coreId;
        HANDLE    handle = (HANDLE)t.native_handle();
        return SetThreadAffinityMask(handle, mask) != 0;

#elif defined(__linux__)

#    if defined(__ANDROID__)

        pid_t tid = gettid();

        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(coreId, &cpuset);

        int ret = sched_setaffinity(tid, sizeof(cpu_set_t), &cpuset);
        return (ret == 0);

#    else // glibc Linux

        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(coreId, &cpuset);

        int ret = pthread_setaffinity_np(t.native_handle(), sizeof(cpu_set_t), &cpuset);
        return (ret == 0);

#    endif

#elif defined(__APPLE__)
        // macOS 不支持 CPU 亲和性绑定
        (void)t;
        (void)coreId;
        return false;

#else
        (void)t;
        (void)coreId;
        return false;
#endif
    }

    /**
     * 设置线程名称
     */
    static void setThreadName(std::thread& thread, const std::string& name)
    {
#if defined(_WIN32)
        using SetThreadDescriptionFunc = HRESULT(WINAPI*)(HANDLE, PCWSTR);

        static SetThreadDescriptionFunc setThreadDescription = reinterpret_cast<SetThreadDescriptionFunc>(
            GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetThreadDescription"));

        if (setThreadDescription) {
            int          len = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, nullptr, 0);
            std::wstring wname(len, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, &wname[0], len);
            setThreadDescription(thread.native_handle(), wname.c_str());
        }

#elif defined(__linux__)
        pthread_setname_np(thread.native_handle(), name.substr(0, 15).c_str());

#elif defined(__APPLE__)
        if (pthread_equal(pthread_self(), thread.native_handle())) {
            pthread_setname_np(name.substr(0, 63).c_str());
        } else {
            // macOS 不能给其他线程设名
        }

#else
        (void)thread;
        (void)name;
#endif
    }

#if defined(_WIN32)
private:
#    pragma pack(push, 8)
    struct THREADNAME_INFO
    {
        DWORD  dwType;
        LPCSTR szName;
        DWORD  dwThreadID;
        DWORD  dwFlags;
    };
#    pragma pack(pop)

    static void SetThreadNameFallback(DWORD dwThreadID, const char* threadName)
    {
        THREADNAME_INFO info = {0x1000, threadName, dwThreadID, 0};
        __try {
            RaiseException(0x406D1388, 0, sizeof(info) / sizeof(ULONG_PTR), (ULONG_PTR*)&info);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
#endif
};

#endif // !__THREAD_UTIL_H__
