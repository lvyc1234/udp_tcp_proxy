

#include <Poco/Environment.h>

#include "logger.h"
#include "thread_util.h"
#include "worker.h"
#include "worker_manager.h"

const char* WorkerManager::m_event_type_str[EVENT_TYPE_COUNT + 1] = {"NONE     ",
                                                                     "ADD_READ ",
                                                                     "ADD_WRITE",
                                                                     "REMOVE_READ",
                                                                     "REMOVE_WRITE",
                                                                     "ADD_TIMER",
                                                                     "REMOVE_TIMER",
                                                                     "INIT_UV_HANDLE_BY_FD",
                                                                     "INIT_UV_HANDLE_BY_ADDR",
                                                                     "NOTIFY_WORKER_CLOSE_ACTIVE",
                                                                     "NOTIFY_WORKER_CLOSE_PASSIVE",
                                                                     "NOTIFY_WORKER_CLOSE_NOW",
                                                                     "EVENT_TYPE_COUNT"};

WorkerManager::WorkerManager(ProxyManager* proxy_center) : m_uv_loop{}, m_proxy_manager(proxy_center) {}

WorkerManager::~WorkerManager() {}

int32_t WorkerManager::Init(int32_t thread_index)
{
    int32_t err              = 0;
    int32_t max_thread_count = Poco::Environment::processorCount();
    LOG_INFO("WorkerManager::Init max_thread_count:" << max_thread_count << ", thread_index:" << thread_index
                                                     << ", this:" << this);
    if (thread_index < -1 || thread_index >= max_thread_count) {
        LOG_ERROR("WorkerManager::Init fail invalid thread_index:" << thread_index);
        err = -1;
        return err;
    }
    if (thread_index >= 0 && thread_index < max_thread_count) {
        m_thread_index = thread_index;
    }
    Start();
    return err;
}

#if defined(__linux__) && !defined(__ANDROID__)
#    define _GNU_SOURCE
#    include <malloc.h>
#endif

void WorkerManager::OnTime(uv_timer_t* handle, int64_t now_time)
{
#if defined(__linux__) && !defined(__ANDROID__)
    malloc_trim(0);
#endif
}

void WorkerManager::OnAsync(uv_async_t* handle)
{
    UvAsyncEventInfo*                     async_event_info = nullptr;
    std::unordered_set<UvAsyncEventInfo*> uv_async_event_set;
    SwapValidUvAsyncTask(uv_async_event_set);
    bool                                            need_flush = false;
    std::unordered_set<UvAsyncEventInfo*>::iterator it;
    for (it = uv_async_event_set.begin(); it != uv_async_event_set.end(); ++it) {
        async_event_info = *it;
        if (async_event_info->type == UvAsyncEventInfo::WORKER) {
            WorkerTaskEventInfo* worker_task_event_info = async_event_info->worker_task_event_info;
            worker_task_event_info->worker->OnTaskEvent(worker_task_event_info);
            continue;
        } else if (async_event_info->type == UvAsyncEventInfo::NONE) {
            LOG_ERROR("WorkerManager::OnAsync type is UvAsyncEventInfo::NONE");
            poco_assert(false);
            continue;
        }

        WorkerManagerTaskEventInfo* worker_manager_task_event_info = async_event_info->worker_manager_task_event_info;
        // LOG_LYC_INFO("WorkerManager::OnAsyn type:"
        //              << worker_manager_task_event_info->type << ", " <<
        //              GetEventTypeStr(worker_manager_task_event_info->type)
        //              << ", event_info:" << worker_manager_task_event_info << ", worker_manager:" << this << ",
        //              worker_name:"
        //              << worker_manager_task_event_info->worker->GetName() << ", worker:" <<
        //              worker_manager_task_event_info->worker);
        switch (worker_manager_task_event_info->type) {
            case WorkerManager::ADD_READ: {
                worker_manager_task_event_info->worker->OnUpdateReadEvent(&m_uv_loop, true);
                break;
            }
            case WorkerManager::ADD_WRITE: {
                worker_manager_task_event_info->worker->OnUpdateWriteEvent(&m_uv_loop, true);
                break;
            }
            case WorkerManager::REMOVE_READ: {
                worker_manager_task_event_info->worker->OnUpdateReadEvent(&m_uv_loop, false);
                break;
            }
            case WorkerManager::REMOVE_WRITE: {
                worker_manager_task_event_info->worker->OnUpdateWriteEvent(&m_uv_loop, false);
                break;
            }
            case WorkerManager::ADD_TIMER: {
                worker_manager_task_event_info->worker->OnUpdateTimerEvent(&m_uv_loop, true);
                break;
            }
            case WorkerManager::REMOVE_TIMER: {
                worker_manager_task_event_info->worker->OnUpdateTimerEvent(&m_uv_loop, false);
                break;
            }
            case WorkerManager::INIT_UV_HANDLE_BY_FD: {
                if (worker_manager_task_event_info->data == nullptr) {
                    LOG_ERROR(
                        "WorkerManager::OnAsync INIT_UV_HANDLE_BY_FD worker_manager_task_event_info->data is nullptr"
                        << ", worker_manager_task_event_info:" << worker_manager_task_event_info << ", this:" << this);
                    break;
                }
                uv_os_sock_t* fd                     = (uv_os_sock_t*)worker_manager_task_event_info->data;
                worker_manager_task_event_info->data = nullptr;
                worker_manager_task_event_info->worker->OnInitUvHandleByFdEvent(&m_uv_loop, *fd);
                delete fd;
                fd = nullptr;
                break;
            }
            case WorkerManager::INIT_UV_HANDLE_BY_ADDR: {
                if (worker_manager_task_event_info->data == nullptr) {
                    LOG_ERROR(
                        "WorkerManager::OnAsync INIT_UV_HANDLE_BY_FD worker_manager_task_event_info->data is nullptr"
                        << ", worker_manager_task_event_info:" << worker_manager_task_event_info << ", this:" << this);
                    break;
                }
                Poco::Net::SocketAddress* addr       = (Poco::Net::SocketAddress*)worker_manager_task_event_info->data;
                worker_manager_task_event_info->data = nullptr;
                worker_manager_task_event_info->worker->OnInitUvHandleByAddrEvent(&m_uv_loop, *addr);
                delete addr;
                addr = nullptr;
                break;
            }
            case WorkerManager::NOTIFY_WORKER_CLOSE_ACTIVE: {
                if (worker_manager_task_event_info->data == nullptr) {
                    LOG_ERROR(
                        "WorkerManager::OnAsync NOTIFY_WORKER_CLOSE_ACTIVE worker_manager_task_event_info->data is nullptr"
                        << ", worker_manager_task_event_info:" << worker_manager_task_event_info
                        << ", &worker_manager_task_event_info->data:" << &worker_manager_task_event_info->data
                        << ", worker_manager_task_event_info->data:" << worker_manager_task_event_info->data
                        << ", this:" << this);
                    break;
                }
                int8_t* close_type                   = (int8_t*)worker_manager_task_event_info->data;
                worker_manager_task_event_info->data = nullptr;
                worker_manager_task_event_info->worker->OnNotifyCloseEvent(&m_uv_loop, *close_type);
                delete close_type;
                close_type = nullptr;
                need_flush = true;
                break;
            }
            case WorkerManager::NOTIFY_WORKER_CLOSE_PASSIVE: {
                if (worker_manager_task_event_info->data == nullptr) {
                    LOG_ERROR(
                        "WorkerManager::OnAsync NOTIFY_WORKER_CLOSE_PASSIVE worker_manager_task_event_info->data is nullptr"
                        << ", worker_manager_task_event_info:" << worker_manager_task_event_info << ", this:" << this);
                    break;
                }
                int8_t* close_type                   = (int8_t*)worker_manager_task_event_info->data;
                worker_manager_task_event_info->data = nullptr;
                worker_manager_task_event_info->worker->OnNotifyCloseEvent(&m_uv_loop, *close_type);
                delete close_type;
                close_type = nullptr;
                need_flush = true;
                break;
            }
            case WorkerManager::NOTIFY_WORKER_CLOSE_NOW: {
                if (worker_manager_task_event_info->data == nullptr) {
                    LOG_ERROR(
                        "WorkerManager::OnAsync NOTIFY_WORKER_CLOSE_NOW worker_manager_task_event_info->data is nullptr"
                        << ", worker_manager_task_event_info:" << worker_manager_task_event_info << ", this:" << this);
                    break;
                }
                int8_t* close_type                   = (int8_t*)worker_manager_task_event_info->data;
                worker_manager_task_event_info->data = nullptr;
                worker_manager_task_event_info->worker->OnNotifyCloseEvent(&m_uv_loop, *close_type);
                delete close_type;
                close_type = nullptr;
                need_flush = true;
                break;
            }
            default: {
                LOG_ERROR("WorkerManager::OnAsync worker_manager_task_event_info->type is invalid type:"
                          << worker_manager_task_event_info->type << ", "
                          << GetEventTypeStr(worker_manager_task_event_info->type));
                poco_assert(false);
                break;
            }
        }
        if (need_flush) {
            poco_assert(it != uv_async_event_set.end());
            ++it;
            break;
        }
    }
    if (need_flush) {
        std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
        std::ostringstream          intersection;
        int32_t                     intersection_size = 0;
        std::lock_guard<std::mutex> lockwait(m_wait_remove_uv_async_event_set_mutex);
        int32_t                     size = m_uv_async_event_set.size();
        for (; it != uv_async_event_set.end(); ++it) {
            m_uv_async_event_set.emplace(*it);
            if (m_wait_remove_uv_async_event_set.count(*it) > 0) {
                intersection << std::hex << std::showbase << reinterpret_cast<const void*>(*it);
                ++intersection_size;
            }
        }
        LOG_LYC_INFO("lyc_debug ERROR WorkerManager::OnAsync need_flush"
                     << ", uv_async_event_set.size():" << uv_async_event_set.size()
                     << ", old m_uv_async_event_set.size():" << size
                     << ", now m_uv_async_event_set.size():" << m_uv_async_event_set.size()
                     << ", intersection_size:" << intersection_size << ", intersection:" << intersection.str());
        uv_async_send(m_uv_async);
    }
}

void WorkerManager::Start()
{
    if (m_uv_loop_running) {
        return;
    }
    LOG_INFO("WorkerManager::Start this:" << this);
    m_uv_loop_running = true;
    m_thread          = std::thread(&WorkerManager::Loop, this);
    ThreadUtil::setThreadName(m_thread, "WorkerManager" + std::to_string(GetThreadIndex()));
    if (GetThreadIndex() >= 0) {
        bool res = ThreadUtil::setThreadCore(m_thread, GetThreadIndex());
        if (!res) {
            LOG_WARN("WorkerManager::Init setThreadCore m_thread:" << GetThreadIndex() << ", fail this:" << this);
        } else {
            LOG_INFO("WorkerManager::Init setThreadCore m_thread:" << GetThreadIndex() << ", success this:" << this);
        }
    }
}

void WorkerManager::Loop()
{
    LOG_INFO("WorkerManager::Loop begin uv_loop_thread_index:" << GetThreadIndex() << ", m_uv_loop_running:"
                                                               << m_uv_loop_running << ", this:" << this);

    uv_loop_init(&m_uv_loop);
    m_uv_loop.data = this;
    InitUvAsyncEvent(&m_uv_loop);
    LOG_INFO("WorkerManager::Loop InitUvAsyncEvent finish uv_loop_thread_index:"
             << GetThreadIndex() << ", &m_uv_loop:" << &m_uv_loop << ", m_uv_loop_running:" << m_uv_loop_running
             << ", this:" << this);

    StartTimerUv(&m_uv_loop, 500, 5000);

    // uv_write_t* req = malloc(sizeof(uv_write_t));
    // uv_write(req, stream, write_buf, 1, on_write);
    // uv_udp_send();
    m_uv_loop_running = true;
    uv_run(&m_uv_loop, UV_RUN_DEFAULT);
    LOG_INFO("WorkerManager::Loop end uv_loop_thread_index:" << GetThreadIndex() << ", this:" << this);
}
