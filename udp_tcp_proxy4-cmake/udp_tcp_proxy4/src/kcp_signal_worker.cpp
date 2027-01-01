
#include "Poco/Random.h"

#include "kcp_signal_worker.h"
#include "proxy_node.h"

KcpSignalWorker::KcpSignalWorker(ProxyNode* proxy_node)
{
    SetIsFormalWorker(proxy_node);
}

KcpSignalWorker::~KcpSignalWorker() {}

int32_t KcpSignalWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    LOG_INFO("KcpSignalWorker::Init begin"
             << ", this:" << this);
    SetName("KcpSignalWorker");
    Worker::Init(worker_manager, session_info);
    SetBack(this);
    SetCanWrite(this, true);

    Poco::Random rnd;
    rnd.seed();
    m_conv_index     = 100000 + rnd.next(100000);
    m_first_msg      = "first_kcp_signal_msg";
    m_worker_manager = worker_manager;
    m_session_info   = nullptr;
    m_thread_index   = worker_manager->GetThreadIndex();

    InitReadMsgPool();
    InitReadTask(1);
    InitWriteTask(1);
    InitKcp(1);
    m_kcp_can_recv           = true;
    m_kcp_can_send           = true;
    m_last_kcp_recv_msg_time = GetCurrentMs();
    StartTime();
    LOG_INFO("KcpSignalWorker::Init finish"
             << ", m_proxy_node:" << m_proxy_node << ", proxy_uid:" << m_proxy_node->GetProxyUid() << m_thread_index
             << ", this:" << this);
    return 0;
}

int32_t KcpSignalWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    int32_t    ret               = 0;
    int32_t    offset            = 0;
    int32_t    remain            = 0;
    uint32_t   conv              = 0;
    int32_t    first_package_len = 0;
    KcpWorker* kcp_worker        = nullptr;

    if (buffer == nullptr || len <= 0) {
        LOG_WARN("KcpSignalWorker::InputDataFromFront invalid buffer or len");
        ret = len;
        return ret;
    }
    AddRecvFromFrontCount(len);

    while (offset < len) {
        remain = len - offset;
        if (remain <= 0) {
            break;
        }

        conv              = DecodeKcpConv(buffer + offset, remain);
        first_package_len = DecodeKcpFirstPackageLen(buffer + offset, remain) + KCP_HEAD_LEN;

        if (first_package_len < 0 || first_package_len > m_kcp->mtu || first_package_len > remain) {
            LOG_WARN("KcpSignalWorker::InputDataFromFront first_package_len invalid or too large "
                     << ", first_package_len:" << first_package_len << ", m_kcp->mtu:" << m_kcp->mtu
                     << ", remain:" << remain << ", conv:" << conv);
            ret = len;
            return ret;
        }
        //{
        //    int32_t first_package_data_len = first_package_len - KCP_HEAD_LEN;
        //    if (first_package_data_len > 0) {

        //        std::string msg = std::string((const char*)buffer + offset, first_package_len);
        //        std::string msg_hex =
        //            WorkerManager::ToHexString((const char*)buffer + offset + KCP_HEAD_LEN, first_package_data_len);
        //        LOG_LYC_INFO("lyc_debug KcpSignalWorker::InputDataFromFront conv:"
        //                     << conv << ", first_package_data_len:" << first_package_data_len << ", msg_hex:" <<
        //                     msg_hex
        //                     << ", msg:" << msg);
        //    }
        //}

        if (conv == m_conv) {
            int64_t now_time         = GetCurrentMs();
            m_last_kcp_recv_msg_time = now_time;
            KcpInput(buffer + offset, first_package_len);
            offset += first_package_len;
            AddReadTask();
            AddWriteTask();
            continue;
        }

        kcp_worker = nullptr;
        {
            std::lock_guard<std::mutex> lock(m_covn_kcp_workers_mutex);
            auto                        it = m_covn_kcp_workers.find(conv);
            if (it != m_covn_kcp_workers.end()) {
                kcp_worker = it->second;
            }
        }

        if (kcp_worker == nullptr) {
            bool is_closed = false;
            LOG_WARN("KcpSignalWorker::InputDataFromFront not found conv:" << conv);
            {
                std::lock_guard<std::mutex> lock(m_closed_time_kcp_workers_mutex);
                is_closed = m_closed_kcp_worker_time.count(conv) != 0;
            }
            if (!is_closed) {
                std::lock_guard<std::mutex> lock(m_wait_close_time_kcp_workers_mutex);
                is_closed = m_wait_close_kcp_worker_time.count(conv) != 0;
            }
            if (!is_closed) {
                LOG_WARN("KcpSignalWorker::InputDataFromFront not found conv:" << conv);
            }
            ret = len;
            return ret;
        }

        // LOG_LYC_TRACE("KcpSignalWorker::InputDataFromFront kcp_worker:"
        //               << kcp_worker << ", conv:" << conv << ", recv len:" << len
        //               << ", msg:" << std::string((const char*)buffer + offset, first_package_len));
        if (kcp_worker->CanWrite(this)) {
            kcp_worker->InputDataFromFront(buffer + offset, first_package_len);
            AddOutputToBackCount(first_package_len);
            // LOG_LYC_INFO("KcpSignalWorker::InputDataFromFront "
            //              << ", m_output_to_back_bytes:" << GetOutputToBackBytes());
        } else {
            LOG_ERROR("KcpSignalWorker::InputDataFromFront kcp_worker can not write!");
        }
        offset += first_package_len;
    }

    return len;
}

int32_t KcpSignalWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    Worker* front_worker = GetFront();
    if (front_worker == nullptr) {
        LOG_ERROR("KcpSignalWorker::KcpOutput front_worker is null!");
        return -1;
    }
    int32_t ret = 0;
    ret         = front_worker->InputDataFromBack(buffer, len);
    return ret;
}

int64_t KcpSignalWorker::CloseNow(uv_loop_t* loop)
{
    ToCloseUv();
    return 0;
}

int32_t KcpSignalWorker::BackWillClose(Worker* worker, int8_t close_type)
{
    KcpWorker* kcp_worker = (KcpWorker*)worker;
    int32_t    err        = 0;
    LOG_LYC_INFO("lyc_debug ERROR KcpSignalWorker::BackWillClose "
                 << ", close_type:" << SessionInfo::GetSessionCloseTypeStr((SessionInfo::SessionCloseType)close_type)
                 << ", kcp_worker:" << kcp_worker << ", conv:" << kcp_worker->GetConv());
    if (close_type == SessionInfo::ACTIVE_CLOSE) {
        err = SendClose(kcp_worker, kcp_worker->GetSessionInfo());
    } else if (close_type == SessionInfo::PASSIVE_CLOSE) {
        // bool need_send_close = kcp_worker->SetAndGetNeedSendClose();
        // if (need_send_close) {
        //     err = SendCloseAck(kcp_worker);
        // }
    } else if (close_type == SessionInfo::NOW_CLOSE) {
        SessionInfo::SessionCloseType session_close_type = kcp_worker->GetSessionInfo()->GetSessionCloseType();
        bool                          need_send_close    = kcp_worker->SetAndGetNeedSendClose();
        if (session_close_type == SessionInfo::SessionCloseType::PASSIVE_CLOSE && need_send_close) {
            err = SendCloseAck(kcp_worker);
            if (err) {
                LOG_ERROR("KcpSignalWorker::BackWillClose SendCloseAck fail "
                          << ", close_type:" << close_type << ", session_close_type:" << session_close_type
                          << ", kcp_worker:" << kcp_worker);
            }
        }
        err = RemoveWaitCloseKcpWorker(kcp_worker);
        if (err) {
            LOG_ERROR("KcpSignalWorker::BackWillClose RemoveWaitCloseKcpWorker fail "
                      << ", close_type:" << close_type << ", session_close_type:" << session_close_type
                      << ", kcp_worker:" << kcp_worker);
        }
    } else if (close_type == SessionInfo::CLOSED) {
    } else {
    }
    return err;
}

int32_t KcpSignalWorker::OutputDataToBack(const uint8_t* buf, int32_t len)
{
    return HandleSignalCmd(buf, len);
}

void KcpSignalWorker::UvHandleInitFinishFromBack(Worker* back_worker, Worker* init_finish_worker)
{
    KcpWorker*   kcp_worker   = (KcpWorker*)back_worker;
    SessionInfo* session_info = kcp_worker->GetSessionInfo();
    KcpSignalCmd kcp_signal_cmd;
    kcp_signal_cmd.conv = kcp_worker->GetConv();
    SendCreateAck(kcp_signal_cmd);
    kcp_worker->FirstMsgSend();
}

KcpWorker* KcpSignalWorker::AddWaitConvKcpWorker(KcpWorker* kcp_worker)
{
    if (kcp_worker == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(m_wait_conv_kcp_workers_mutex);
    m_wait_conv_kcp_workers.push(kcp_worker);
    return kcp_worker;
}

int32_t KcpSignalWorker::HandleSignalCmd(const uint8_t* buffer, const int32_t& len)
{
    {

        std::string recv_msg = WorkerManager::ToHexString((const char*)buffer, len);
        LOG_LYC_INFO("KcpSignalWorker::HandleSignalCmd recv_msg:" << recv_msg << ", len:" << len);
    }
    int32_t ret = 0;
    int32_t err = 0;
    if (!KcpSignalProtocol::Decode(buffer, len, m_kcp_signal_cmd)) {
        ret = -1;
        return ret;
    }
    std::string recv_msg = WorkerManager::ToHexString((const char*)buffer, len);
    LOG_INFO("KcpSignalWorker::HandleSignalCmd type:"
             << KcpSignalProtocol::GetTypeStr((KcpSignalType)m_kcp_signal_cmd.type)
             << ", conv:" << m_kcp_signal_cmd.conv << ", len:" << len << ", recv_msg:" << recv_msg);
    ret = len;
    if (m_kcp_signal_cmd.type == HEARTBEAT) {
        err = HandleSignalHeartbeat(m_kcp_signal_cmd);
    } else if (m_kcp_signal_cmd.type == CREATE) {
        err = HandleSignalCreate(m_kcp_signal_cmd);
    } else if (m_kcp_signal_cmd.type == CREATE_ACK) {
        err = HandleSignalCreateAck(m_kcp_signal_cmd);
    } else if (m_kcp_signal_cmd.type == CLOSE) {
        err = HandleSignalClose(m_kcp_signal_cmd);
    } else if (m_kcp_signal_cmd.type == CLOSE_ACK) {
        err = HandleSignalCloseAck(m_kcp_signal_cmd);
    }
    if (err) {
        ret = err;
        return ret;
    }

    return ret;
}

int32_t KcpSignalWorker::SendHeartbeat()
{
    int32_t ret              = 0;
    int64_t now_time         = GetCurrentMs();
    m_last_kcp_send_msg_time = now_time;

    KcpSignalCmd heartbeat_cmd;
    heartbeat_cmd.type = HEARTBEAT;
    heartbeat_cmd.conv = 1;

    std::string heartbeat_msg = KcpSignalProtocol::Encode(heartbeat_cmd);
    ret                       = SendKcp((const uint8_t*)heartbeat_msg.c_str(), heartbeat_msg.size(), true);
    LOG_DEBUG("KcpSignalSession::SendHeartbeat "
              << ", now_time:" << now_time << ", this:" << this);
    return ret;
}

int32_t KcpSignalWorker::SendCreate(KcpWorker* kcp_worker, SessionInfo* session_info)
{
    int32_t ret = 0;

    const Poco::Net::SocketAddress& remote_proxy_addr = session_info->GetProxyNode()->GetRemoteProxyAddr();
    KcpSignalCmd                    create_cmd;
    create_cmd.type              = CREATE;
    create_cmd.conv              = 0;
    create_cmd.net_protocol_type = session_info->GetProxyNode()->GetProxyType();
    create_cmd.ip_version        = remote_proxy_addr.af();
    create_cmd.ip_len            = remote_proxy_addr.host().toString().size();
    create_cmd.ip                = remote_proxy_addr.host().toString();
    create_cmd.port              = remote_proxy_addr.port();

    std::string create_msg = KcpSignalProtocol::Encode(create_cmd);
    ret                    = SendKcp((const uint8_t*)create_msg.c_str(), create_msg.size(), true);
    LOG_INFO("KcpSignalSession::SendCreate kcp_worker:" << kcp_worker
                                                        << ", remote_proxy_addr:" << remote_proxy_addr.toString());
    return ret;
}

int32_t KcpSignalWorker::SendCreateAck(KcpSignalCmd& cmd)
{
    int32_t      ret = 0;
    KcpSignalCmd create_ack_cmd;
    create_ack_cmd.type              = CREATE_ACK;
    create_ack_cmd.conv              = cmd.conv;
    create_ack_cmd.net_protocol_type = cmd.net_protocol_type;
    create_ack_cmd.ip_version        = cmd.ip_version;
    create_ack_cmd.ip_len            = cmd.ip_len;
    create_ack_cmd.ip                = cmd.ip;
    create_ack_cmd.port              = cmd.port;

    std::string create_ack_msg = KcpSignalProtocol::Encode(create_ack_cmd);
    ret                        = SendKcp((const uint8_t*)create_ack_msg.c_str(), create_ack_msg.size(), true);
    LOG_INFO("KcpSignalSession::SendCreateAck CREATE_ACK conv:" << cmd.conv);
    return ret;
}

int32_t KcpSignalWorker::SendClose(KcpWorker* kcp_worker, SessionInfo* session_info)
{
    int32_t      err  = 0;
    uint32_t     conv = kcp_worker->GetConv();
    KcpSignalCmd close_cmd;
    close_cmd.type          = CLOSE;
    close_cmd.conv          = conv;
    close_cmd.session_bytes = session_info->GetSessionBytes();
    std::string close_msg   = KcpSignalProtocol::Encode(close_cmd);
    err                     = SendKcp((const uint8_t*)close_msg.c_str(), close_msg.size(), true);
    LOG_INFO("KcpSignalSession::SendClose conv:" << conv << ", kcp_worker:" << kcp_worker
                                                 << ", session_info:" << session_info);
    return err;
}

int32_t KcpSignalWorker::SendCloseAck(KcpWorker* kcp_worker)
{
    int32_t  err  = 0;
    uint32_t conv = kcp_worker->GetConv();
    err           = RemoveKcpWorker(conv, true);
    if (err) {
        LOG_ERROR("KcpSignalSession::HandleSignalClose RemoveKcpWorker fail err:" << err);
        return err;
    }
    KcpWorker* wait_close_worker = GetWaitCloseKcpWorker(conv);
    if (wait_close_worker != kcp_worker) {
        LOG_ERROR("KcpSignalSession::SendCloseAck kcp_worker:" << kcp_worker << " not IsWaitCloseKcpWorker");
        poco_assert(false);
        err = -1;
        return err;
    }
    // bool remove_ret = RemoveWaitCloseKcpWorker(kcp_worker);
    // if (remove_ret) {
    //     LOG_ERROR("KcpSignalSession::SendCloseAck kcp_worker:" << kcp_worker << " RemoveWaitCloseKcpWorker failed");
    //     err = 0;
    //     return err;
    // }
    KcpSignalCmd close_cmd;
    close_cmd.type        = CLOSE_ACK;
    close_cmd.conv        = conv;
    std::string close_msg = KcpSignalProtocol::Encode(close_cmd);
    err                   = SendKcp((const uint8_t*)close_msg.c_str(), close_msg.size(), true);
    LOG_INFO("KcpSignalSession::SendCloseAck conv:" << conv << ", kcp_worker:" << kcp_worker);
    SessionInfo* session_info = kcp_worker->GetSessionInfo();
    if (session_info == nullptr) {
        LOG_ERROR("KcpSignalWorker::SendCloseAck session_info is nullptr, conv:" << conv
                                                                                 << ", kcp_worker:" << kcp_worker);
        poco_assert(false);
        return err;
    }
    return err;
}

void KcpSignalWorker::OnTime(uv_timer_t* handle, int64_t now_time)
{
    // LOG_LYC_INFO("KcpSignalSession::OnTime now_time:" << now_time);
    Worker::OnTime(handle, now_time);
    if (m_kcp && now_time - m_next_recv_time >= m_kcp->interval) {
        AddReadTask();
    }
    if (m_kcp && now_time - m_next_update_time >= m_kcp->interval) {
        AddWriteTask();
    }
    if (m_proxy_node == nullptr) {
        LOG_ERROR("KcpSignalWorker::OnTime m_proxy_node is nullptr");
        return;
    }
    if (m_proxy_node->GetProxyNodeLifeCycle() > ProxyNode::ProxyNodeLifeCycle::LIFE_RUNNING) {
        return;
    }
    int64_t diff_recv_time = now_time - m_last_kcp_recv_msg_time;
    if (diff_recv_time > 1000 * 35) {
        LOG_WARN("KcpSignalWorker::OnTime long time not recv kcp msg close proxy_node"
                 << ", now_time:" << now_time << ", m_last_kcp_recv_msg_time:" << m_last_kcp_recv_msg_time
                 << ", diff_recv_time:" << diff_recv_time << ", this:" << this);
        m_proxy_node->StopProxy();
        return;
    }
    int64_t diff_send_time = now_time - m_last_kcp_send_msg_time;
    if (diff_recv_time > 1000 * 30 && diff_send_time > 1000 * 10) {
        LOG_LYC_INFO("lyc_debug ERROR KcpSignalWorker::OnTime SendHeartbeat "
                     << ", diff_recv_time:" << diff_recv_time << ", diff_send_time:" << diff_send_time
                     << ", this:" << this);
        SendHeartbeat();
    }

    if (now_time - m_last_close_time > 5000) {
        {
            std::lock_guard<std::mutex> lock(m_closed_time_kcp_workers_mutex);
            if (!m_closed_time_kcp_workers.empty()) {
                for (auto it = m_closed_time_kcp_workers.begin(); it != m_closed_time_kcp_workers.end();) {
                    int64_t  closed_time = it->first;
                    uint32_t closed_conv = it->second;
                    poco_assert(m_closed_kcp_worker_time.count(closed_conv));
                    if (now_time - closed_time > 5000) {
                        m_closed_kcp_worker_time.erase(closed_conv);
                        m_closed_time_kcp_workers.erase(it++);
                    } else {
                        break;
                    }
                }
            }
        }

        int32_t    err                   = 0;
        int64_t    close_time            = 0;
        KcpWorker* wait_close_kcp_worker = GetFirstWaitCloseKcpWorker(close_time);
        if (wait_close_kcp_worker != nullptr && now_time > close_time + 20000) {
            SessionInfo::SessionCloseType session_close_type =
                wait_close_kcp_worker->GetSessionInfo()->GetSessionCloseType();
            LifeCycle life_cycle      = wait_close_kcp_worker->GetLifeCycle();
            bool      need_send_close = wait_close_kcp_worker->SetAndGetNeedSendClose();
            if (session_close_type == SessionInfo::SessionCloseType::PASSIVE_CLOSE && need_send_close) {
                err = SendCloseAck(wait_close_kcp_worker);
                if (err) {
                    LOG_ERROR("KcpSignalWorker::OnTime SendCloseAck fail "
                              << ", session_close_type:" << session_close_type << ", life_cycle:" << life_cycle
                              << ", wait_close_kcp_worker:" << wait_close_kcp_worker);
                }
            }
            err = RemoveWaitCloseKcpWorker(wait_close_kcp_worker);
            if (!err) {
                if (life_cycle == WAIT_ACTIVE_CLOSE) {
                    LOG_DEBUG("KcpSignalWorker::OnTime kcp_worker wait close_ack timeout close now "
                              << ", life_cycle:" << life_cycle << ", wait_close_kcp_worker:" << wait_close_kcp_worker);
                    wait_close_kcp_worker->GetSessionInfo()->ReportSessionNeedClose(wait_close_kcp_worker, 0, false);
                } else if (life_cycle == WAIT_PASSIVE_CLOSE) {
                    LOG_DEBUG("KcpSignalWorker::OnTime kcp_worker long time not close finish close now "
                              << ", life_cycle:" << life_cycle << ", wait_close_kcp_worker:" << wait_close_kcp_worker);
                    wait_close_kcp_worker->GetSessionInfo()->ReportSessionNeedClose(wait_close_kcp_worker, 0, true);
                } else {
                    LOG_ERROR("KcpSignalWorker::OnTime life_cycle is invalid "
                              << ", life_cycle:" << life_cycle << ", wait_close_kcp_worker:" << wait_close_kcp_worker);
                }
            } else {
                LOG_ERROR("KcpSignalWorker::OnTime RemoveWaitCloseKcpWorker failed "
                          << ", wait_close_kcp_worker:" << wait_close_kcp_worker);
            }
            // TODO: timeout need close now
        }
        m_last_close_time = now_time;
    }
}

void KcpSignalWorker::ToCloseUv()
{
    m_commit_close_uv = true;
    StopTimerUv(&GetWorkerManager()->GetUvLoop());
    RemoveUvAsyncTask();
    RemoveWorkerUvAsyncTask();
    m_life_cycle = CLOSED;
    ReleaseReadMsgPool();
    m_proxy_node->ReportFormalWorkerClosed(this);
}

int32_t KcpSignalWorker::AddKcpWorker(uint32_t conv, KcpWorker* kcp_worker)
{
    int32_t                     err = 0;
    std::lock_guard<std::mutex> lock(m_covn_kcp_workers_mutex);
    auto                        it = m_covn_kcp_workers.find(conv);
    if (it != m_covn_kcp_workers.end()) {
        LOG_ERROR("KcpSignalWorker::AddKcpWorker fail already exist conv:" << conv);
        err = -1;
        return err;
    }
    m_covn_kcp_workers.emplace(conv, kcp_worker);
    return err;
}

KcpWorker* KcpSignalWorker::GetKcpWorker(uint32_t conv)
{
    std::lock_guard<std::mutex> lock(m_covn_kcp_workers_mutex);
    auto                        it = m_covn_kcp_workers.find(conv);
    if (it != m_covn_kcp_workers.end()) {
        return it->second;
    }
    return nullptr;
}

int32_t KcpSignalWorker::RemoveKcpWorker(uint32_t conv, bool need_add_wait)
{
    int32_t                     err = 0;
    std::lock_guard<std::mutex> lock(m_covn_kcp_workers_mutex);
    std::lock_guard<std::mutex> lock_wait_close(m_wait_close_time_kcp_workers_mutex);
    auto                        it_conv_kcp = m_covn_kcp_workers.find(conv);
    if (it_conv_kcp == m_covn_kcp_workers.end()) {
        LOG_ERROR("KcpSignalWorker::RemoveKcpWorker fail not exist conv:" << conv);
        err = -1;
        return err;
    }
    KcpWorker* kcp_worker = it_conv_kcp->second;
    m_covn_kcp_workers.erase(conv);
    LOG_LYC_INFO("lyc_debug ERROR  KcpSignalWorker::RemoveKcpWorker m_covn_kcp_workers erase "
                 << ", kcp_worker:" << kcp_worker << ", conv:" << conv);

    if (need_add_wait) {
        int64_t now               = GetCurrentMs();
        auto    it_wait_close_kcp = m_wait_close_kcp_worker_time.find(conv);
        if (it_wait_close_kcp != m_wait_close_kcp_worker_time.end()) {
            LOG_ERROR("KcpSignalWorker::RemoveKcpWorker fail exist conv:" << conv << ", kcp_worker:" << kcp_worker);
            return -1;
        }

        auto it2 = m_wait_close_time_kcp_workers.cbegin();
        if (it2 != m_wait_close_time_kcp_workers.cend() && now <= it2->first) {
            now = it2->first + 1;
        }
        while (!m_wait_close_time_kcp_workers.emplace(now, kcp_worker).second) {
            ++now;
        }
        bool res = m_wait_close_kcp_worker_time.emplace(conv, now).second;
        if (!res) {
            LOG_ERROR("KcpSignalWorker::RemoveKcpWorker m_wait_close_kcp_worker_time.emplace fail "
                      << "conv:" << conv << "ts:" << now << ", kcp_worker:" << kcp_worker);
            m_wait_close_time_kcp_workers.erase(now);
            poco_assert(false);
        }
        LOG_LYC_INFO("lyc_debug ERROR KcpSignalWorker::RemoveKcpWorker m_wait_close_kcp_worker_time emplace "
                     << ", conv:" << conv << ", ts:" << now);
    }
    kcp_worker = nullptr;
    return err;
}

int32_t KcpSignalWorker::HandleSignalHeartbeat(KcpSignalCmd& cmd)
{
    int64_t now_time         = GetCurrentMs();
    m_last_kcp_recv_msg_time = now_time;
    LOG_LYC_INFO("lyc_debug ERROR KcpSignalWorker::HandleSignalHeartbeat"
                 << ", now_time:" << now_time << ", m_last_kcp_recv_msg_time:" << m_last_kcp_recv_msg_time);
    return 0;
}

int32_t KcpSignalWorker::HandleSignalCreate(KcpSignalCmd& cmd)
{
    int32_t      err          = 0;
    KcpWorker*   kcp_worker   = new KcpWorker();
    SessionInfo* session_info = nullptr;
    int32_t      encrypt_type = -1;
    if (m_kcp_signal_cmd.enable_encrypt) {
        encrypt_type = 0;
    }
    // 此处必须先设置conv和kcp_worker的头节点，不然CreateTcp2Kcp2UdpProxyForProducer内初始化完tcp_worker后,
    // 较大概率tcp_worker初始化完成发送UvHandleInitFinishFromBack通知的时候,
    // kcp_worker还没有头节点导致初始化完成无法传递下去
    kcp_worker->InitKcp(GetNextConvIndex());
    kcp_worker->SetFront(this);
    session_info = m_proxy_node->CreateTcp2Kcp2UdpProxyForProducer(kcp_worker);

    kcp_worker->Init(m_proxy_node->GetNextWorkerManager(), session_info);
    kcp_worker->StartTime();
    AddKcpWorker(kcp_worker->GetConv(), kcp_worker);
    kcp_worker->SetCanWrite(this, true);
    Worker* back_worker = kcp_worker->GetBack();
    if (session_info == nullptr || back_worker == nullptr) {
        RemoveKcpWorker(kcp_worker->GetConv());
        delete kcp_worker;
        kcp_worker = nullptr;
        err        = -1;
        LOG_ERROR("KcpSignalWorker::HandleSignalCmd CREATE CreateTcp2Kcp2UdpProxyForProducer failed, ip:"
                  << m_kcp_signal_cmd.ip << ", port:" << m_kcp_signal_cmd.port << ", err:" << err
                  << ", back_worker:" << back_worker);
        return err;
    }
    kcp_worker->AddReadTask();
    LOG_INFO("KcpSignalWorker::HandleSignalCmd CREATE success conv:"
             << kcp_worker->GetConv() << ", will visit my addr:" << m_kcp_signal_cmd.ip << ":" << m_kcp_signal_cmd.port
             << ", kcp_worker:" << kcp_worker << ", back_worker:" << back_worker << ", proxy_node:" << m_proxy_node);
    return err;
}

int32_t KcpSignalWorker::HandleSignalCreateAck(KcpSignalCmd& cmd)
{
    int32_t    err        = 0;
    KcpWorker* kcp_worker = nullptr;
    uint32_t   conv       = cmd.conv;
    {
        std::lock_guard<std::mutex> lock(m_wait_conv_kcp_workers_mutex);
        if (!m_wait_conv_kcp_workers.empty()) {
            kcp_worker = m_wait_conv_kcp_workers.front();
            m_wait_conv_kcp_workers.pop();
        }
    }
    if (kcp_worker == nullptr) {
        LOG_ERROR("KcpSignalWorker::HandleSignalCmd CREATE_ACK fail, kcp_worker is null, conv:" << conv);
        return err;
    }
    err = AddKcpWorker(conv, kcp_worker);
    if (err) {
        return err;
    }
    kcp_worker->InitKcp(conv);
    kcp_worker->SetFront(this);
    kcp_worker->SetCanWrite(this, true);
    kcp_worker->AddReadTask();
    kcp_worker->FirstMsgSend();
    Worker* back_worker = kcp_worker->GetBack();
    poco_assert(back_worker);
    if (back_worker == nullptr) {
        LOG_ERROR("KcpSignalWorker::HandleSignalCmd CREATE_ACK fail, back_worker is null, conv:" << conv);
        return err;
    }
    kcp_worker->SetCanWrite(kcp_worker->GetBack(), true);

    LOG_INFO("KcpSignalWorker::HandleSignalCmd CREATE_ACK success conv:" << conv << ", kcp_worker:" << kcp_worker
                                                                         << ", back_worker:" << back_worker);
    return err;
}

int32_t KcpSignalWorker::HandleSignalClose(KcpSignalCmd& cmd)
{
    int32_t    err        = 0;
    uint32_t   conv       = m_kcp_signal_cmd.conv;
    KcpWorker* kcp_worker = GetKcpWorker(conv);
    if (kcp_worker == nullptr) {
        LOG_ERROR("KcpSignalWorker::HandleSignalCmd CLOSE fail, kcp_worker is null, maybe is closed conv:" << conv);
        return err;
    }
    Worker* back_worker = kcp_worker->GetBack();
    // err = RemoveKcpWorker(conv, true);
    // if (err) {
    //     LOG_ERROR("KcpSignalSession::HandleSignalClose RemoveKcpWorker fail err:" << err);
    //     return err;
    // }
    SessionInfo* session_info = kcp_worker->GetSessionInfo();
    if (session_info == nullptr) {
        LOG_ERROR("KcpSignalWorker::HandleSignalCmd CLOSE fail, session_info is null, conv:" << conv);
        return err;
    } else {
        LOG_INFO("KcpSignalWorker::HandleSignalClose CLOSE conv:"
                 << kcp_worker->GetConv() << ",session_bytes:" << m_kcp_signal_cmd.session_bytes
                 << ", kcp_worker:" << kcp_worker << ", back_worker:" << back_worker
                 << ", session_uid:" << kcp_worker->GetSessionInfo()->GetSessionUid());
        session_info->ReportSessionNeedClose(kcp_worker, m_kcp_signal_cmd.session_bytes, false);
    }
    return err;
}

int32_t KcpSignalWorker::HandleSignalCloseAck(KcpSignalCmd& cmd)
{
    int32_t    err        = 0;
    uint32_t   conv       = m_kcp_signal_cmd.conv;
    KcpWorker* kcp_worker = GetKcpWorker(conv);
    if (kcp_worker == nullptr) {
        LOG_ERROR("KcpSignalWorker::HandleSignalCloseAck CLOSE_ACK fail, GetKcpWorker is null, conv:" << conv);
        return err;
    }
    err = RemoveKcpWorker(conv, true);
    if (err) {
        KcpWorker* wait_close_worker = GetWaitCloseKcpWorker(conv);
        if (wait_close_worker == kcp_worker) {
            err = 0;
            LOG_WARN("KcpSignalSession::HandleSignalCloseAck IsWaitCloseKcpWorker kcp_worker:" << kcp_worker);
            return err;
        }
        LOG_ERROR("KcpSignalSession::HandleSignalCloseAck err:" << err);
        return err;
    }
    Worker*      back_worker  = kcp_worker->GetBack();
    SessionInfo* session_info = kcp_worker->GetSessionInfo();
    if (session_info == nullptr) {
        LOG_ERROR("KcpSignalWorker::HandleSignalCloseAck CLOSE_ACK fail, session_info is null, conv:" << conv);
        return err;
    } else {
        session_info->ReportSessionNeedClose(kcp_worker, m_kcp_signal_cmd.session_bytes, false);
    }
    LOG_INFO("KcpSignalWorker::HandleSignalCloseAck CLOSE_ACK conv:"
             << kcp_worker->GetConv() << ",session_bytes:" << session_info->GetSessionBytes()
             << ", kcp_worker:" << kcp_worker << ", back_worker:" << back_worker
             << ", session_uid:" << kcp_worker->GetSessionInfo()->GetSessionUid());
    return err;
}

int32_t KcpSignalWorker::RemoveWaitCloseKcpWorker(KcpWorker* kcp_worker)
{
    if (kcp_worker == nullptr) {
        LOG_ERROR("KcpSignalWorker::RemoveWaitCloseKcpWorker fail, kcp_worker is null");
        return -1;
    }

    uint32_t conv = kcp_worker->GetConv();

    {
        std::lock_guard<std::mutex> lock(m_wait_close_time_kcp_workers_mutex);
        auto                        it = m_wait_close_kcp_worker_time.find(conv);
        if (it == m_wait_close_kcp_worker_time.end()) {
            LOG_ERROR("KcpSignalWorker::RemoveWaitCloseKcpWorker fail: conv not exist:" << conv);
            return -1;
        }

        int64_t ts  = it->second;
        auto    it2 = m_wait_close_time_kcp_workers.find(ts);
        if (it2 != m_wait_close_time_kcp_workers.end()) {
            m_wait_close_time_kcp_workers.erase(it2);
        } else {
            LOG_ERROR("KcpSignalWorker::RemoveWaitCloseKcpWorker warning: ts not exist:" << ts);
        }

        m_wait_close_kcp_worker_time.erase(it);
        LOG_LYC_INFO("lyc_debug ERROR KcpSignalWorker::RemoveWaitCloseKcpWorker m_wait_close_kcp_worker_time erase "
                     << ", conv:" << conv << ", ts:" << ts);
    }
    {
        int64_t                     now_time = GetCurrentMs();
        std::lock_guard<std::mutex> lock(m_closed_time_kcp_workers_mutex);
        while (!m_closed_time_kcp_workers.emplace(now_time, conv).second) {
            ++now_time;
        }
        bool res = m_closed_kcp_worker_time.emplace(conv, now_time).second;
        if (!res) {
            m_closed_time_kcp_workers.erase(now_time);
            LOG_ERROR(
                "KcpSignalWorker::RemoveWaitCloseKcpWorker m_closed_kcp_worker_time.emplace fail m_closed_time_kcp_workers.erase "
                << ", conv:" << conv << ", now_time:" << now_time);
            poco_assert(false);
        }
    }

    return 0;
}

KcpWorker* KcpSignalWorker::GetWaitCloseKcpWorker(uint32_t conv)
{
    std::lock_guard<std::mutex> lock(m_wait_close_time_kcp_workers_mutex);

    auto it = m_wait_close_kcp_worker_time.find(conv);
    if (it == m_wait_close_kcp_worker_time.end()) {
        return nullptr;
    }

    int64_t ts = it->second;

    auto it2 = m_wait_close_time_kcp_workers.find(ts);
    if (it2 != m_wait_close_time_kcp_workers.end()) {
        return it2->second;
    }

    LOG_ERROR("GetWaitCloseKcpWorker warning: ts exists in conv map but missing in time map");
    poco_assert(false);
    return nullptr;
}

KcpWorker* KcpSignalWorker::GetFirstWaitCloseKcpWorker(int64_t& close_time)
{
    std::lock_guard<std::mutex> lock(m_wait_close_time_kcp_workers_mutex);
    auto                        it = m_wait_close_time_kcp_workers.begin();
    if (it == m_wait_close_time_kcp_workers.end()) {
        return nullptr;
    }
    close_time = it->first;
    return it->second;
}
