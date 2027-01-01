#include "session_info.h"
#include "logger.h"
#include "proxy_node.h"
#include "worker.h"
#include "worker_manager.h"

const char* SessionInfo::m_session_close_type_str[SESSION_CLOSE_TYPE_COUNT] = {"NO_CLOSE", "ACTIVE_CLOSE",
                                                                               "PASSIVE_CLOSE", "NOW_CLOSE", "CLOSED"};

// SessionInfo::SessionInfo(ProxyNode* _proxy_node, const std::string& _session_uid) :
//   m_proxy_node(_proxy_node), m_session_uid(_session_uid)
//{}

SessionInfo::SessionInfo(ProxyNode* _proxy_node, const std::string& _session_uid, Worker* _first_back_worker,
                         Worker* _first_front_worker) :
  m_proxy_node(_proxy_node),
  m_session_uid(_session_uid),
  m_first_back_worker(_first_back_worker),
  m_first_front_worker(_first_front_worker)
{}

void SessionInfo::AddWorker(Worker* worker, WorkerManager* worker_manager)
{
    if (worker->GetIsFormalWorker()) {
        LOG_ERROR("SessionInfo::AddWorker fail the worker is formal "
                  << ", worker_name:" << worker->GetName() << ", worker:" << worker);
        return;
    }
    std::lock_guard<std::mutex> lock(m_workers_mutex);
    auto                        it = m_workers.find(worker);
    if (it != m_workers.end()) {
        LOG_ERROR("SessionInfo::AddWorker already exist worker:"
                  << worker << ", worker_name:" << worker->GetName() << ", worker_manager:" << it->second
                  << ", worker_manager thread:" << it->second->GetThreadIndex());
        it->second = worker_manager;
    } else {
        m_workers.emplace(worker, worker_manager);
    }
}

void SessionInfo::SetProxyNode(ProxyNode* proxy_node)
{
    if (m_proxy_node != nullptr) {
        LOG_ERROR("SessionInfo::SetProxyNode already exist proxy_node:" << m_proxy_node << ", info:["
                                                                        << m_proxy_node->ToString() << "]");
        return;
    }
    m_proxy_node = proxy_node;
}

bool SessionInfo::GetIsProducer() const
{
    return m_proxy_node->GetIsProducer();
}

void SessionInfo::ReportWorkerClosed(Worker* worker)
{
    LOG_DEBUG("SessionInfo::ReportWorkerClosed session_uid:" << m_session_uid << ", worker_name:" << worker->GetName()
                                                             << ", worker:" << worker);
    bool           is_empty       = false;
    Worker*        closed_worker  = nullptr;
    WorkerManager* worker_manager = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_workers_mutex);
        auto                        it = m_workers.find(worker);
        if (it == m_workers.end()) {
            LOG_ERROR("SessionInfo::ReportWorkerCloseFinish session_uid:" << m_session_uid << ",not found "
                                                                          << ", worker_name:" << worker->GetName()
                                                                          << ", worker:" << worker);
            return;
        }
        worker_manager = it->second;
        m_workers.erase(it);

        if (m_workers.empty()) {
            is_empty = true;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_closed_workers_mutex);
        m_closed_workers.emplace(worker, worker_manager);
        if (!is_empty) {
            return;
        }

        LOG_DEBUG("SessionInfo::ReportWorkerClosed session_uid:"
                  << m_session_uid << ", the last worker:" << worker << ", worker_name:" << worker->GetName()
                  << ", closed finish will emplace all worker to m_wait_release_workers");
        {
            std::lock_guard<std::mutex> lock(m_wait_release_workers_mutex);
            for (auto it = m_closed_workers.begin(); it != m_closed_workers.end(); ++it) {
                Worker* worker          = it->first;
                auto    it_wait_release = m_wait_release_workers.find(worker);
                if (it_wait_release != m_wait_release_workers.end()) {
                    LOG_ERROR("SessionInfo::ReportWorkerClosed worker is already in m_wait_release_workers "
                              << ", worker_name:" << worker->GetName() << ", worker:" << worker);
                    poco_assert(false);
                    continue;
                }
                m_wait_release_workers.emplace(worker);
                LOG_LYC_INFO("lyc_debug ERROR SessionInfo::ReportWorkerClosed m_wait_release_workers emplace  "
                             << ", worker_name:" << worker->GetName() << ", worker:" << worker);
            }
        }
        m_closed_workers.clear();
        m_proxy_node->AddWaitCloseSession(this);
    }
}

int32_t SessionInfo::ReportSessionNeedClose(Worker* worker, int64_t bytes, bool is_active)
{
    LOG_DEBUG("SessionInfo::ReportSessionNeedClose session_uid:"
              << m_session_uid << ", already close:" << m_close_type << ", m_notify_close_now:" << m_notify_close_now
              << ", param is_active:" << is_active << ", bytes:" << bytes << ", worker:" << worker
              << ", worker_name:" << worker->GetName());
    int32_t err = 0;
    {
        std::lock_guard<std::mutex> lock(m_workers_mutex);
        auto                        it = m_workers.find(worker);
        if (it == m_workers.end()) {
            err = -1;
            LOG_ERROR("SessionInfo::ReportSessionNeedClose not found session_uid:"
                      << m_session_uid << ", param is_active:" << is_active << ", worker_name:" << worker->GetName()
                      << ", worker:" << worker);
            return err;
        }
    }
    std::lock_guard<std::mutex> lock(m_session_life_cycle_mutex);
    if (m_close_type == NO_CLOSE) {
        if (is_active) {
            m_close_type = ACTIVE_CLOSE;
        } else {
            m_close_type = PASSIVE_CLOSE;
        }
        m_session_life_cycle = LIFE_WAIT_CLOSE;
        m_session_bytes      = bytes;
        m_begin_close_time   = TimerUv::GetCurrentMs();
        CloseNotifyWorker(is_active);
    } else if (!is_active && m_close_type == ACTIVE_CLOSE && !m_notify_close_now) {
        NotifyWorkerNowClose();
    } else if (is_active && m_close_type == PASSIVE_CLOSE && !m_notify_close_now) {
        NotifyWorkerNowClose();
    } else {
        LOG_DEBUG("SessionInfo::ReportSessionNeedClose session_uid:"
                  << m_session_uid << ", m_close_type:" << m_close_type << ", m_notify_close_now:" << m_notify_close_now
                  << ", param is_active:" << is_active << ", worker_name:" << worker->GetName()
                  << ", worker:" << worker);
    }

    return err;
}

void SessionInfo::CloseNotifyWorker(bool is_active)
{
    if (is_active) {
        NotifyWorkerActiveClose();
    } else {
        NotifyWorkerPassiveClose();
    }
}

void SessionInfo::NotifyWorkerActiveClose()
{
    {
        std::lock_guard<std::mutex> lock(m_workers_mutex);
        for (auto it = m_workers.begin(); it != m_workers.end(); ++it) {
            Worker* worker = it->first;
            LOG_DEBUG("SessionInfo::NotifyWorkerActiveClose session_id:" << m_session_uid << ", worker_name:"
                                                                         << worker->GetName() << ", worker:" << worker);
            worker->NotifyClose(ACTIVE_CLOSE);
        }
    }
}

void SessionInfo::NotifyWorkerPassiveClose()
{
    {
        std::lock_guard<std::mutex> lock(m_workers_mutex);
        for (auto it = m_workers.begin(); it != m_workers.end(); ++it) {
            Worker* worker = it->first;
            LOG_DEBUG("SessionInfo::NotifyWorkerPassiveClose session_id:"
                      << m_session_uid << ", worker_name:" << worker->GetName() << ", worker:" << worker);
            worker->NotifyClose(PASSIVE_CLOSE);
        }
    }
}

void SessionInfo::NotifyWorkerNowClose()
{
    m_notify_close_now                         = true;
    Worker*                     closed_worker  = nullptr;
    WorkerManager*              worker_manager = nullptr;
    std::lock_guard<std::mutex> lock(m_workers_mutex);
    std::lock_guard<std::mutex> lock_closed_workers(m_closed_workers_mutex);
    for (auto it = m_workers.begin(); it != m_workers.end(); ++it) {
        Worker* worker = it->first;
        LOG_DEBUG("SessionInfo::NotifyWorkerNowClose session_id:" << m_session_uid << ", worker_name:"
                                                                  << worker->GetName() << ", worker:" << worker);
        worker->NotifyClose(NOW_CLOSE);
        // m_closed_workers.emplace(worker, it->second);
    }
    LOG_LYC_INFO("SessionInfo::NotifyWorkerNowClose session_id:" << m_session_uid << ", finish");
    // m_workers.clear();
    //  for (auto it = m_closed_workers.begin(); it != m_closed_workers.end(); ++it) {
    //      closed_worker = it->first;
    //      worker_manager    = it->second;
    //      worker_manager->AddNeedReleaseWorker(closed_worker, m_can_close_time);
    //      LOG_DEBUG("SessionInfo::NotifyWorkerNowClose session_id:" << m_session_uid
    //                                                                << ", AddNeedReleaseWorker worker:" <<
    //                                                                closed_worker
    //                                                                << ", worker_name:" << closed_worker->GetName());
    //  }
    //  LOG_DEBUG("SessionInfo::NotifyWorkerNowClose session_id:" << m_session_uid << ", AddNeedReleaseWorker worker
    //  count:"
    ////                                                           << m_closed_workers.size());
    // m_closed_workers.clear();

    // if (m_proxy_node->GetIsProducer()) {
    //     std::string socket_addr_str = m_proxy_node->GetProxyNodeAddr().toString();
    //     m_proxy_node->RemoveSessionByAddrStr(socket_addr_str);
    // } else {
    //     std::string peer_addr_str = m_proxy_node->GetProxyNodeAddr().toString();
    //     m_proxy_node->RemoveSessionByAddrStr(peer_addr_str);
    // }
    // will_release_session_info = this;
}

void SessionInfo::ReleaseWorker()
{

    LOG_DEBUG("SessionInfo::ReleaseWorker session_uid:" << m_session_uid << ", closed finish will delete all worker");
    std::lock_guard<std::mutex> lock(m_wait_release_workers_mutex);
    for (auto it = m_wait_release_workers.begin(); it != m_wait_release_workers.end(); ++it) {
        Worker* worker = *it;
        LOG_LYC_INFO("lyc_debug ERROR SessionInfo::ReleaseWorker delete "
                     << ", worker_name:" << worker->GetName() << ", worker:" << worker);
        delete worker;
    }
    m_wait_release_workers.clear();
}

void SessionInfo::SetEncryptWorker(Worker* worker)
{
    if (m_encrypt_worker != nullptr) {
        LOG_ERROR("SessionInfo::SetEncryptWorker fail m_encrypt_worker not null "
                  << ", worker_name:" << worker->GetName() << ", worker:" << worker << ", session_uid:" << m_session_uid
                  << ", m_encrypt_worker:" << m_encrypt_worker << ", this:" << this);
        return;
    }
    m_encrypt_worker = worker;
}
