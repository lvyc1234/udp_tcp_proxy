#ifndef __WORKER_MANAGER_H__
#define __WORKER_MANAGER_H__

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <unordered_map>
#include <unordered_set>

#include "async_set_handle.h"
#include "timer_uv.h"
#include "uv.h"

class ProxyManager;
class Worker;
struct UvAsyncEventInfo;

class WorkerManager: public AsyncSetHandle<UvAsyncEventInfo>, public TimerUv
{
public:
    enum EventType
    {
        NONE     = 0,
        ADD_READ = 1,
        ADD_WRITE,
        REMOVE_READ,
        REMOVE_WRITE,
        ADD_TIMER,
        REMOVE_TIMER,
        INIT_UV_HANDLE_BY_FD,
        INIT_UV_HANDLE_BY_ADDR,
        NOTIFY_WORKER_CLOSE_ACTIVE,
        NOTIFY_WORKER_CLOSE_PASSIVE,
        NOTIFY_WORKER_CLOSE_NOW,

        EVENT_TYPE_COUNT
    };
    static const char* m_event_type_str[EVENT_TYPE_COUNT + 1];

public:
    WorkerManager(ProxyManager* proxy_center);
    ~WorkerManager();

    int32_t Init(int32_t thread_index = -1);
    void    Start();

    int32_t GetThreadIndex() const { return m_thread_index; }

    uv_loop_t& GetUvLoop() { return m_uv_loop; }

    void AddTimerWorker(Worker* worker);

    static std::string ToHexString(const char* buffer, const int32_t& len)
    {
        if (len <= 0 || buffer == nullptr) {
            return "";
        }

        std::ostringstream oss;
        oss << std::hex << std::setfill('0') << std::nouppercase;

        for (int32_t i = 0; i < len; ++i) {
            oss << std::setw(2) << static_cast<unsigned int>(static_cast<unsigned char>(buffer[i]));
            if (i != len - 1) {
                oss << " ";
            }
        }

        return oss.str();
    }
    static std::string ToHexString(const unsigned char* buffer, const int32_t& len)
    {
        return ToHexString((const char*)buffer, len);
    }
    static std::string ToHexString(const std::string& buffer)
    {
        return ToHexString((const char*)&buffer[0], buffer.size());
    }
    static std::string GetEventTypeStr(EventType type) { return m_event_type_str[type]; }
    static void        TimerEventCb(uv_timer_t* timer_handle)
    {
        WorkerManager* worker_manager = reinterpret_cast<WorkerManager*>(timer_handle->data);
        worker_manager->OnTime(timer_handle, WorkerManager::GetCurrentMs());
    }

private:
    void OnTime(uv_timer_t* handle, int64_t now_time);
    void OnAsync(uv_async_t* handle);
    void Loop();

private:
    ProxyManager*               m_proxy_manager = nullptr;
    int32_t                     m_thread_index  = -1;
    std::thread                 m_thread;
    uv_loop_t                   m_uv_loop;
    bool                        m_uv_loop_running = false;
    std::unordered_set<Worker*> m_timer_workers;
    std::mutex                  m_timer_workers_mutex;
};

struct WorkerManagerTaskEventInfo
{
    WorkerManager::EventType type   = WorkerManager::NONE;
    Worker*                  worker = nullptr;
    void*                    data   = nullptr;
};

struct WorkerTaskEventInfo;
struct UvAsyncEventInfo
{
    enum EventType
    {
        NONE,
        WORKER_MANAGER,
        WORKER,
    };
    EventType type = NONE;
    union
    {
        WorkerManagerTaskEventInfo* worker_manager_task_event_info;
        WorkerTaskEventInfo*        worker_task_event_info;
    };
};

#endif // !__WORKER_MANAGER_H__
