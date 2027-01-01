

#include <Poco/Environment.h>

#include "logger.h"
#include "session_info.h"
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

WorkerManager::WorkerManager(ProxyManager* proxy_center) : m_proxy_manager(proxy_center) {}

WorkerManager::~WorkerManager()
{
    StopLoop();
}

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
    return Start();
}

void WorkerManager::OnAsync(uv_async_t* handle)
{
    while (auto* async_event_info = NextUvAsyncTask()) {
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
                        "WorkerManager::OnAsync INIT_UV_HANDLE_BY_ADDR worker_manager_task_event_info->data is nullptr"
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
            case WorkerManager::NOTIFY_WORKER_CLOSE_ACTIVE:
                worker_manager_task_event_info->worker->OnNotifyCloseEvent(&m_uv_loop, SessionInfo::ACTIVE_CLOSE);
                break;
            case WorkerManager::NOTIFY_WORKER_CLOSE_PASSIVE:
                worker_manager_task_event_info->worker->OnNotifyCloseEvent(&m_uv_loop, SessionInfo::PASSIVE_CLOSE);
                break;
            case WorkerManager::NOTIFY_WORKER_CLOSE_NOW:
                worker_manager_task_event_info->worker->OnNotifyCloseEvent(&m_uv_loop, SessionInfo::NOW_CLOSE);
                break;
            default: {
                LOG_ERROR("WorkerManager::OnAsync worker_manager_task_event_info->type is invalid type:"
                          << worker_manager_task_event_info->type << ", "
                          << GetEventTypeStr(worker_manager_task_event_info->type));
                poco_assert(false);
                break;
            }
        }
    }
}

int32_t WorkerManager::Start()
{
    int err = StartLoop(this);
    if (err) {
        return err;
    }
    ThreadUtil::setThreadName(m_thread, "WorkerManager" + std::to_string(GetThreadIndex()));
    if (GetThreadIndex() >= 0) {
        bool res = ThreadUtil::setThreadCore(m_thread, GetThreadIndex());
        if (!res) {
            LOG_WARN("WorkerManager::Init setThreadCore m_thread:" << GetThreadIndex() << ", fail this:" << this);
        } else {
            LOG_INFO("WorkerManager::Init setThreadCore m_thread:" << GetThreadIndex() << ", success this:" << this);
        }
    }
    return 0;
}
