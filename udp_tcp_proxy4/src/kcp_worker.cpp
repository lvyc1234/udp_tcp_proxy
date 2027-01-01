#include "kcp_worker.h"
#include "crypto_worker.h"
#include "kcp_signal_protocol.h"
#include "logger.h"
#include "proxy_node.h"
#include "session_info.h"
#include "worker_manager.h"

KcpWorker::KcpWorker() : Worker(nullptr) {}

KcpWorker::~KcpWorker()
{
    poco_assert(m_send_close);
    if (m_kcp) {
        std::lock_guard<std::mutex> lock(m_kcp_mutex);
        ikcp_release(m_kcp);
        LOG_LYC_INFO("KcpWorker::~KcpWorker " << GetName() << " ikcp_release:" << m_kcp << ", this:" << this);
        m_kcp = nullptr;
    }
}

int32_t KcpWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    LOG_INFO("KcpWorker::Init " << GetName() << " begin, this:" << this);
    SetName("KcpWorker");
    Worker::Init(worker_manager, session_info);
    m_thread_index = worker_manager->GetThreadIndex();

    InitReadMsgPool(50);
    InitReadTask(1);
    InitWriteTask(1);
    m_kcp_can_recv = true;
    LOG_INFO("KcpWorker::Init " << GetName() << " end, m_thread_index:" << m_thread_index << ", this:" << this);
    return 0;
}

int32_t KcpWorker::InitKcp(uint32_t conv)
{
    LOG_INFO("KcpWorker::InitKcp " << GetName() << " begin"
                                   << ", this:" << this);
    int32_t err = 0;
    if (m_conv != 0 || m_kcp || conv == 0) {
        LOG_ERROR("KcpWorker::InitKcp " << GetName() << " KCP initialized fail m_conv:" << m_conv << ", conv:" << conv
                                        << ", m_kcp:" << m_kcp);
        err = -1;
        return err;
    }
    m_conv = conv;

    std::lock_guard<std::mutex> lock(m_kcp_mutex);
    ikcpcb*                     kcp = ikcp_create(conv, this);
    if (!kcp) {
        LOG_ERROR("KcpWorker::CreateKcpInfo " << GetName() << " fail ikcp_create fail!");
        err = -1;
        return err;
    }
    kcp->output = KcpWorker::KcpOutput;
    kcp->conv   = conv;

    // KCP极限性能优化参数
    // nodelay=1, interval=5ms(更快), resend=2, nc=1
    // ikcp_nodelay(kcp, 0, 40, 0, 0); // 普通模式
    // ikcp_nodelay(kcp, 1, 10, 2, 1); // 极速模式
    ikcp_nodelay(kcp, 1, 40, 2, 1); // 自定义(自测MB/s)

    // 设置窗口大小（发送窗口和接收窗口）
    ikcp_wndsize(kcp, (1024 * 5), (1024 * 5));

    // 设置最小RTO（超时重传时间）
    // kcp->rx_minrto = 10;
    // kcp->rx_minrto = 20;
    kcp->rx_minrto = 30;

    // 设置最大传输单元MTU - 增大到1400以减少分片
    ikcp_setmtu(kcp, 1200);

    // 设置流模式，减少包头开销
    // kcp->stream = 1;
    m_kcp = kcp;
    LOG_INFO("KcpWorker::InitKcp " << GetName() << " end "
                                   << ", m_kcp:" << m_kcp << ", m_conv:" << m_kcp->conv << ", this:" << this);
    return err;
}

void KcpWorker::OnTaskRead()
{
    int32_t  ret      = 0;
    uint32_t now_time = 0;
    now_time          = GetCurrentMs();
    ret               = RecvKcp(now_time);
}

void KcpWorker::OnTaskWrite()
{
    int32_t  ret      = 0;
    uint32_t now_time = 0;
    now_time          = GetCurrentMs();
    ret               = KcpUpdate(now_time);
}

void KcpWorker::AddReadTask()
{
    if (m_life_cycle >= NOW_CLOSE) {
        return;
    }
    m_worker_manager->AddUvAsyncTask(&m_worker_async_event_info[0]);
}

void KcpWorker::AddWriteTask()
{
    if (m_life_cycle >= NOW_CLOSE) {
        return;
    }
    m_worker_manager->AddUvAsyncTask(&m_worker_async_event_info[1]);
}

void KcpWorker::OnTime(uv_timer_t* handle, int64_t now_time)
{
    if (m_temp_flag == 1) {
        m_temp_flag = 2;
        LOG_LYC_INFO("lyc_debug ERROR KcpWorker::OnTime "
                     << ", now_time:" << now_time << ", m_temp_flag:" << m_temp_flag << ", conv:" << m_conv
                     << ", this:" << this);
    }
    if (m_life_cycle > LINKED) {
        int64_t session_bytes = m_session_info->GetSessionBytes();
        int64_t current_bytes = 0;
        if (m_life_cycle == WAIT_ACTIVE_CLOSE) {
            current_bytes = m_kcp_send_bytes;
        } else if (m_life_cycle == WAIT_PASSIVE_CLOSE) {
            current_bytes = m_kcp_recv_bytes;
        }
        bool need_close = (current_bytes >= session_bytes);
        if (need_close && !m_notify_back) {
            m_notify_back        = true;
            Worker* front_worker = GetFront();
            if (front_worker) {
                SessionInfo::SessionCloseType close_type = m_session_info->GetSessionCloseType();
                poco_assert(close_type == SessionInfo::ACTIVE_CLOSE || close_type == SessionInfo::PASSIVE_CLOSE);
                front_worker->BackWillClose(this, close_type);
            }
            return;
        } else {
            if (now_time > m_tremp_print_life_cycle_close_time + 5000) {
                LOG_LYC_INFO("lyc_debug ERROR KcpWorker::OnTime "
                             << ", now_time:" << now_time << ", m_life_cycle:" << m_life_cycle
                             << ", current_bytes:" << current_bytes << ", session_bytes:" << session_bytes
                             << ", need_close:" << need_close << ", conv:" << m_conv << ", this:" << this);
                m_tremp_print_life_cycle_close_time = now_time;
            }
        }
    }
    // LOG_LYC_INFO("KcpWorker::OnTime now_time:" << now_time);
    int64_t last_print_time = m_last_print_time;
    Worker::OnTime(handle, now_time);
    // if (m_kcp && now - m_next_recv_time >= m_kcp->interval) {
    if (m_kcp && now_time > m_next_recv_time && m_kcp_can_recv) {
        AddReadTask();
        m_next_recv_time = now_time;
    }
    // LOG_LYC_INFO("KcpWorker::OnTime "
    //              << ", now_time 1:" << now_time << ", m_next_update_time:" << m_next_update_time
    //              << ", dif:" << now_time - m_next_update_time);
    //  if (m_kcp && now_time - m_next_update_time >= m_kcp->interval) {
    if (m_kcp && now_time > m_next_update_time && m_kcp_can_send) {
        // LOG_LYC_INFO("KcpWorker::OnTime "
        //              << ", now_time 2:" << now_time << ", m_next_update_time:" << m_next_update_time
        //              << ", dif:" << now_time - m_next_update_time);
        AddWriteTask();
        m_next_update_time = now_time;
        if (m_temp_flag == 2) {
            m_temp_flag = 3;
            LOG_LYC_INFO("lyc_debug ERROR KcpWorker::OnTime "
                         << ", now_time:" << now_time << ", m_temp_flag:" << m_temp_flag << ", conv:" << m_conv
                         << ", this:" << this);
        }
    }

    do {
        if (now_time - last_print_time < 1000) {
            break;
        }
        int64_t curr_kcp_recv_package = m_kcp_recv_package;
        int64_t curr_kcp_recv_bytes   = m_kcp_recv_bytes;
        int64_t curr_kcp_send_package = m_kcp_send_package;
        int64_t curr_kcp_send_bytes   = m_kcp_send_bytes;

        int64_t curr_total = m_kcp_recv_package + m_kcp_recv_bytes + m_kcp_send_package + m_kcp_send_bytes;
        int64_t last_total =
            m_kcp_last_recv_package + m_kcp_last_recv_bytes + m_kcp_last_output_package + m_kcp_last_output_bytes;

        if (curr_total == last_total) {
            break;
        }
        LOG_LYC_INFO("KcpWorker::OnTime "
                     << ", m_kcp_recv_package:" << curr_kcp_recv_package << ", m_kcp_recv_bytes:" << curr_kcp_recv_bytes
                     << ", m_kcp_send_package:" << curr_kcp_send_package
                     << ", m_kcp_send_bytes:" << curr_kcp_send_bytes);

        m_kcp_last_recv_package   = curr_kcp_recv_package;
        m_kcp_last_recv_bytes     = curr_kcp_recv_bytes;
        m_kcp_last_output_package = curr_kcp_send_package;
        m_kcp_last_output_bytes   = curr_kcp_send_bytes;
    } while (0);

    // if (m_wait_close_type) {
    //     if (m_wait_close_type == SessionInfo::PASSIVE_CLOSE) {
    //         int64_t current_bytes = GetOutputToBackBytes();
    //         if (current_bytes >= m_wait_close_session_byte) {
    //             Worker* back_worker = GetBack();
    //             SetCanWrite(back_worker, false);
    //             m_kcp_can_recv  = false;
    //             m_timer_running = false;
    //             // m_timer.stop(); // 死锁
    //             Worker* front_worker = GetFront();
    //             front_worker->BackWillClose(this, SessionInfo::PASSIVE_CLOSE);
    //             LOG_DEBUG("KcpWorker::OnTime ReportWorkerClosed passive close m_wait_close_type:"
    //                       << m_wait_close_type << ", m_wait_close_session_byte:" << m_wait_close_session_byte
    //                       << ", fd:" << GetSocket()->impl()->sockfd() << ", this:" << this);
    //             m_session_info->ReportWorkerClosed(this, now + m_timer.GetPeriodicInterval());
    //             return;
    //         }

    //    } else if (m_wait_close_type == SessionInfo::ACTIVE_CLOSE) {
    //        int64_t current_bytes = GetOutputToFrontBytes();
    //        if (current_bytes >= m_wait_close_session_byte) {
    //            Worker* back_worker = GetBack();
    //            SetCanWrite(back_worker, false);
    //            m_kcp_can_send  = false;
    //            m_timer_running = false;
    //            // m_timer.stop(); // 死锁
    //            Worker* front_worker = GetFront();
    //            front_worker->BackWillClose(this, SessionInfo::ACTIVE_CLOSE);
    //            LOG_DEBUG("KcpWorker::OnTime ReportWorkerClosed active close m_wait_close_type:"
    //                      << m_wait_close_type << ", m_wait_close_session_byte:" << m_wait_close_session_byte
    //                      << ", fd:" << GetSocket()->impl()->sockfd() << ", this:" << this);
    //            m_session_info->ReportWorkerClosed(this, now + m_timer.GetPeriodicInterval());
    //            return;
    //        }
    //    } else {
    //        LOG_ERROR("KcpWorker::OnTime fail m_wait_close_type invail m_wait_close_type:" << m_wait_close_type);
    //        poco_assert(false);
    //    }
    //}
}

void KcpWorker::ToCloseUv()
{
    m_commit_close_uv = true;
    StopTimerUv(&GetWorkerManager()->GetUvLoop());
    RemoveUvAsyncTask();
    RemoveWorkerUvAsyncTask();
    m_life_cycle              = CLOSED;
    Worker* kcp_signal_worker = GetFront();
    if (GetFront() && !GetIsFormalWorker() && kcp_signal_worker == nullptr) {
        LOG_ERROR("KcpWorker::OnUvAsyncClose " << GetName() << " kcp_signal_worker is nullptr");
        poco_assert(false);
    }
    if (GetFront()) {
        kcp_signal_worker->BackWillClose(this, SessionInfo::CLOSED);
    } else {
        SetAndGetNeedSendClose();
    }
    ReleaseReadMsgPool();
    m_session_info->ReportWorkerClosed(this);
}

int32_t KcpWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    if (m_lyc_tmep_max_input_from_front < len) {
        m_lyc_tmep_max_input_from_front = len;
        LOG_LYC_INFO("KcpWorker::InputDataFromFront "
                     << ", m_lyc_tmep_max_input_from_front:" << m_lyc_tmep_max_input_from_front << ", this:" << this);
    }
    //{
    //    LOG_LYC_INFO("lyc_debug ERROR KcpWorker::InputDataFromFront "
    //                 << ", len:" << len << ", buffer_hex:" << WorkerManager::ToHexString(buffer, len)
    //                 << ", buffer:" << buffer << ", this:" << this);
    //}
    int32_t ret = 0;
    if (!m_kcp_can_recv) {
        Worker* front_worker = GetFront();
        SetCanWrite(front_worker, false);
        LOG_ERROR("KcpWorker::InputDataFromFront " << GetName() << " KCP can not recv Front:" << GetFront()
                                                   << ", SetCanWrite:" << false << ", conv:" << m_conv
                                                   << ", this:" << this);
        return ret;
    }
    ret = KcpInput(buffer, len);
    return ret;
}

int32_t KcpWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    if (m_lyc_tmep_max_input_from_back < len) {
        m_lyc_tmep_max_input_from_back = len;
        LOG_LYC_INFO("KcpWorker::InputDataFromBack "
                     << ", m_lyc_tmep_max_input_from_back:" << m_lyc_tmep_max_input_from_back << ", this:" << this);
    }
    int32_t ret = 0;
    if (!m_kcp_can_send) {
        Worker* back_worker = GetBack();
        SetCanWrite(back_worker, false);
        LOG_ERROR("KcpWorker::InputDataFromBack " << GetName() << " KCP can not send Back:" << GetBack()
                                                  << ", SetCanWrite:" << false << ", conv:" << m_conv
                                                  << ", this:" << this);
        return ret;
    }
    ret = SendKcp(buffer, len);
    return ret;
}

void KcpWorker::CloseForActive(uv_loop_t* loop)
{
    // 主动关闭，需发送完数据后才能关闭
    // 可以往头部写
    // 可以从尾部接收数据，不能从头部接收数据
    poco_assert(m_session_info);
    poco_assert(m_life_cycle >= CREATED && m_life_cycle <= LINKED);
    int64_t     session_bytes = m_session_info->GetSessionBytes();
    int64_t     current_bytes = m_kcp_send_bytes;
    std::string session_uid   = m_session_info->GetSessionUid();
    Worker*     front_worker  = GetFront();
    Worker*     back_worker   = GetBack();
    m_life_cycle              = WAIT_ACTIVE_CLOSE;
    LOG_LYC_INFO("lyc_debug ERROR KcpWorker::CloseForActive "
                 << ", m_commit_close_uv:" << m_commit_close_uv << ", m_life_cycle:" << m_life_cycle
                 << ", m_uv_handle:" << m_uv_handle << ", loop:" << loop << ", back_worker:" << back_worker
                 << ", current_bytes:" << current_bytes << ", session_bytes:" << session_bytes
                 << ", session_uid:" << session_uid << ", this:" << this);
    if (current_bytes >= session_bytes && !m_notify_back) {
        m_notify_back = true;
        if (front_worker) {
            front_worker->BackWillClose(this, SessionInfo::ACTIVE_CLOSE);
        } else {
            LOG_WARN("KcpWorker::CloseForActive front_worker is nullptr");
        }
        return;
    }
}

void KcpWorker::CloseForPassive(uv_loop_t* loop)
{
    // 被动关闭，需接收完数据后才能关闭
    // 可以往头部、尾部写
    // 可以从头部接收数据，不能从尾部接收数据
    LOG_LYC_INFO("KcpWorker::CloseForPassive "
                 << ", loop:" << loop << ", conv:" << m_conv << ", this:" << this);
    poco_assert(m_session_info);
    poco_assert(m_life_cycle >= CREATED && m_life_cycle <= LINKED);
    int64_t     session_bytes = m_session_info->GetSessionBytes();
    int64_t     current_bytes = m_kcp_recv_bytes;
    std::string session_uid   = m_session_info->GetSessionUid();
    Worker*     front_worker  = GetFront();
    Worker*     back_worker   = GetBack();
    LOG_LYC_INFO("lyc_debug ERROR KcpWorker::CloseForPassive "
                 << ", m_commit_close_uv:" << m_commit_close_uv << ", m_life_cycle:" << m_life_cycle
                 << ", m_uv_handle:" << m_uv_handle << ", loop:" << loop << ", back_worker:" << back_worker
                 << ", current_bytes:" << current_bytes << ", session_bytes:" << session_bytes
                 << ", session_uid:" << session_uid << ", this:" << this);
    m_life_cycle = WAIT_PASSIVE_CLOSE;
    if (current_bytes >= session_bytes && !m_notify_back) {
        m_notify_back = true;
        if (front_worker) {
            front_worker->BackWillClose(this, SessionInfo::PASSIVE_CLOSE);
            SetCanWrite(back_worker, false);
            // if (!GetReportClose()) {
            //     SetReportClose();
            //     m_session_info->ReportSessionNeedClose(this, 0, true);
            // }
        } else {
            LOG_WARN("KcpWorker::CloseForPassive front_worker is nullptr");
        }
        return;
    }
}

int64_t KcpWorker::CloseNow(uv_loop_t* loop)
{
    LOG_LYC_INFO("KcpWorker::CloseNow "
                 << ", loop:" << loop << ", conv:" << m_conv << ", this:" << this);
    poco_assert(m_session_info);
    poco_assert(m_life_cycle >= CREATED && m_life_cycle < NOW_CLOSE);

    Worker* front_worker = GetFront();
    Worker* back_worker  = GetBack();
    SetCanWrite(front_worker, false);
    SetCanWrite(back_worker, false);

    m_life_cycle = NOW_CLOSE;

    if (!m_commit_close_uv) {
        if (front_worker) {
            front_worker->BackWillClose(this, SessionInfo::NOW_CLOSE);
        }
        ToCloseUv();
    } else {
        LOG_ERROR("KcpWorker::CloseNow m_commit_close_uv is true "
                  << ", m_life_cycle:" << m_life_cycle << ", this:" << this);
        poco_assert(false);
    }
    return 0;
}

void KcpWorker::FirstMsgSend()
{
    int32_t ret = 0;
    LOG_INFO("KcpWorker::FirstMsgSend " << GetName() << " send m_first_msg:" << m_first_msg << ", conv:" << m_conv
                                        << ", this:" << this);
    std::string first_msg = m_first_msg;
    if (m_session_info) {
        CryptoWorker* encrypt_worker = (CryptoWorker*)m_session_info->GetEncryptWorker();
        int32_t       encrypt_type   = m_session_info->GetProxyNode()->GetEncryptType();
        if (encrypt_worker == nullptr && encrypt_type >= 0) {
            LOG_ERROR("KcpWorker::FirstMsgSend fail " << GetName() << " encrypt_worker is nullptr "
                                                      << ", encrypt_type:" << encrypt_type << ", conv:" << m_conv
                                                      << ", this:" << this);
            poco_assert(false);
            return;
        }
        if (encrypt_worker) {
            first_msg += encrypt_worker->GetMyPublicKey();
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_kcp_mutex);
        ret = ikcp_send(m_kcp, first_msg.c_str(), first_msg.size());
        //{
        //    LOG_LYC_INFO("lyc_debug KcpWorker::FirstMsgSend " << GetName() << " ikcp_send len:" << m_first_msg.size()
        //                                                      << ", msg:" << m_first_msg << ", this:" << this);
        //}
        ikcp_update(m_kcp, GetCurrentMs());
    }
    if (ret < 0) {
        LOG_ERROR("KcpWorker::FirstMsgSend " << GetName() << " ikcp_send failed with code:" << ret
                                             << "conv:" << m_conv);
    } else {
        if (ret != first_msg.size()) {
            LOG_ERROR("KcpWorker::FirstMsgSend " << GetName() << " ret != first_msg.size() ret:" << ret
                                                 << ", len:" << first_msg.size() << ", conv:" << m_conv);
        }
        m_kcp_can_send = true;
    }
}

int32_t KcpWorker::FirstMsgRecv(const uint8_t* buffer, const int32_t& len)
{
    int32_t       ret = 0;
    std::string   recv_first_msg((char*)buffer, len);
    int32_t       need_size      = m_first_msg.size();
    CryptoWorker* encrypt_worker = nullptr;
    if (m_session_info) {

        encrypt_worker       = (CryptoWorker*)m_session_info->GetEncryptWorker();
        int32_t encrypt_type = m_session_info->GetProxyNode()->GetEncryptType();
        if (encrypt_worker == nullptr && encrypt_type >= 0) {
            LOG_ERROR("KcpWorker::FirstMsgRecv fail " << GetName() << " encrypt_worker is nullptr "
                                                      << ", encrypt_type:" << encrypt_type << ", conv:" << m_conv
                                                      << ", this:" << this);
            poco_assert(false);
            return ret;
        }
        if (encrypt_worker) {
            need_size = m_first_msg.size() + CryptoWorker::KEY_LEN;
        }
    }
    if (recv_first_msg.size() < need_size || recv_first_msg.substr(0, m_first_msg.size()) != m_first_msg) {
        LOG_ERROR("KcpWorker::FirstMsgRecv " << GetName() << "  recv_first_msg not match, recv_first_msg:"
                                             << recv_first_msg << ", m_first_msg:" << m_first_msg
                                             << ", recv_first_msg_hex:" << WorkerManager::ToHexString(recv_first_msg)
                                             << ", m_conv:" << m_conv << ", len:" << len);
        ret = -1;
        return ret;
    }
    std::string peer_public_key;
    if (encrypt_worker) {
        peer_public_key = recv_first_msg.substr(m_first_msg.size(), CryptoWorker::KEY_LEN);
        encrypt_worker->SetPeerPublicKey(peer_public_key);
    }

    m_is_handshaked = true;
    LOG_INFO("KcpWorker::FirstMsgRecv " << GetName() << "  recv first_kcp_msg conv:" << m_kcp->conv << ", len:" << len
                                        << ", peer_public_key_hex:" << WorkerManager::ToHexString(peer_public_key));
    LOG_DEBUG("KcpWorker::FirstMsgRecv " << GetName() << "  recv first_kcp_msg conv:" << m_kcp->conv << ", len:" << len
                                         << ", msg:" << std::string((const char*)buffer, len)
                                         << ", peer_public_key_hex:" << WorkerManager::ToHexString(peer_public_key));
    Worker* back_worker = GetBack();
    SetCanWrite(back_worker, true);

    // if ((len - m_first_msg.size()) > 0) {
    //     // LOG_ERROR("KcpWorker::FirstMsgRecv " << GetName() << "  fail have other package conv:"
    //     //           << m_kcp->conv << ", len:" << (len - m_first_msg.size()) << ", msg:"
    //     //           << std::string((const char*)(buffer + m_first_msg.size()), (len - m_first_msg.size())));
    //     ++m_recv_from_back_package;
    //     m_output_to_back_bytes += len - m_first_msg.size();
    //     ret = OutputDataToBack(buffer + m_first_msg.size(), len - m_first_msg.size());
    // }
    // return ret + m_first_msg.size();
    return need_size;
}

int32_t KcpWorker::SendKcp(const uint8_t* buffer, const int32_t& len, bool need_flush)
{
    if (!m_kcp) {
        LOG_ERROR("KcpWorker::SendKcp " << GetName() << " KCP not initialized conv:" << m_conv << ", this:" << this);
        return -1;
    }
    if (len == 0) {
        return 0;
    }

    int32_t wait_send_count = 0;
    int32_t ret             = 0;
    {
        std::lock_guard<std::mutex> lock(m_kcp_mutex);
        ret = ikcp_send(m_kcp, (const char*)buffer, len);
        // if (len > 30) {
        //     std::string msg = std::string((const char*)buffer, len);
        //     // LOG_LYC_INFO("lyc_debug KcpWorker::SendKcp " << GetName() << " ikcp_send len:" << len << ", msg:" <<
        //     msg
        //     //                                              << ", this:" << this);
        //     LOG_LYC_INFO("lyc_debug KcpWorker::SendKcp " << GetName() << " ikcp_send len:" << len << ", this:" <<
        //     this);
        // }
        if (need_flush) {
            ikcp_flush(m_kcp);
        }
        wait_send_count = ikcp_waitsnd(m_kcp);
    }

    if (wait_send_count >= m_kcp->snd_wnd) {
        Worker* back_worker = GetBack();
        SetCanWrite(back_worker, false);
        // if (CanWrite(back_worker) || 1) {
        //     // LOG_LYC_TRACE("KcpWorker::SendKcp SetCanWrite Back:" << back_worker << ", false conv:" << m_conv);
        //     SetCanWrite(back_worker, false);
        // }
        //  m_socket_pair.NotifyCanWrite();
    }
    if (wait_send_count >= KB) {
        AddWriteTask();
    }

    // LOG_LYC_TRACE("KcpWorker::Send ikcp_send code:" << ret << ", len:" << len << ", conv:" << m_conv);
    if (ret < 0) {
        LOG_ERROR("KcpWorker::Send ikcp_send failed with code:" << ret << ", len:" << len << ", conv:" << m_conv);
    } else {
        // LOG_TRACE("KcpWorker::Send ikcp_send succeeded conv:" << m_conv << " msg:" << std::string((char*)buffer,
        // len));
        if (ret != len) {
            LOG_ERROR("KcpWorker::SendKcp ret != len ret:" << ret << ", len:" << len << ", conv:" << m_conv);
            poco_assert(false);
        }
        AddRecvFromBackCount(ret);
        ++m_kcp_send_package;
        m_kcp_send_bytes += ret;
    }

    return ret;
}

int32_t KcpWorker::RecvKcp(int64_t now_time)
{
    int32_t ret            = 0;
    int32_t all_recv_num   = 0;
    int32_t all_output_num = 0;
    if (!m_kcp) {
        LOG_ERROR("KcpWorker::RecvKcp " << GetName() << " m_kcp null conv:" << m_conv << ", this:" << this);
        ret = -1;
        return ret;
    }
    Worker* back_worker = GetBack();
    if (back_worker == nullptr) {
        LOG_ERROR("KcpWorker::RecvKcp " << GetName() << " back_worker null conv:" << m_conv << ", this:" << this);
        ret = -1;
        return ret;
    }
    if (!GetIsFormalWorker()) {
        int a = 0;
    }
    if (m_is_handshaked && !back_worker->CanWrite(this)) {
        int32_t peeksize = 0;
        {
            std::lock_guard<std::mutex> lock(m_kcp_mutex);
            peeksize = ikcp_peeksize(m_kcp);
        }
        // LOG_LYC_INFO("lyc_debug KcpWorker::RecvKcp CanWrite is false back_worker:" << back_worker << " peeksize:"
        //                                                                            << peeksize << " conv:" <<
        //                                                                            m_conv);
        return ret;
    } else {
        // LOG_LYC_INFO("lyc_debug KcpWorker::RecvKcp CanWrite is true back_worker:" << back_worker << " conv:" <<
        // m_conv);
    }
    MsgInfo* msg_info = nullptr;
    // while (true) {
    while (m_wait_send_byte < m_wait_send_byte_max) {
        msg_info = m_read_msg_pool->GetMsg();
        ++m_temp_get_release_count;
        {
            std::lock_guard<std::mutex> lock_kcp(m_kcp_mutex);
            ret              = ikcp_recv(m_kcp, msg_info->buffer, msg_info->max_size);
            m_next_recv_time = now_time + m_kcp->interval;
        }
        //{
        //    std::string msg;
        //    LOG_LYC_INFO("lyc_debug KcpWorker::RecvKcp ikcp_recv ret:" << ret);
        //    if (ret > 0) {
        //        msg = std::string((const char*)msg_info->buffer, ret);
        //        LOG_LYC_INFO("lyc_debug KcpWorker::RecvKcp ikcp_recv len:" << ret << " msg:" << msg);
        //    }
        //}
        if (ret > 0) {
            msg_info->buffer_size = ret;
            // m_last_kcp_recv_msg_time = now_time;
        }
        if (ret >= -2 && ret <= 0) {
            ret = 0;
            break;
        }
        if (ret < -2) {
            LOG_ERROR("KcpWorker::KcpRecv " << GetName() << " ikcp_recv failed with code:" << ret << ", conv:" << m_conv
                                            << ", this:" << this);
            break;
        }
        if (!m_is_handshaked) {
            int32_t use_count = 0;
            use_count         = FirstMsgRecv((const uint8_t*)msg_info->buffer, msg_info->buffer_size);
            if (use_count > 0) {
                if (use_count == msg_info->buffer_size) {
                    break;
                }
                memcpy(msg_info->buffer, msg_info->buffer + use_count, msg_info->buffer_size - use_count);
                msg_info->buffer_size -= use_count;
            } else {
                break;
            }
        }
        if (ret > 0) {
            ++m_kcp_recv_package;
            m_kcp_recv_bytes += ret;
            all_recv_num += ret;
        }
        if (m_kcp_recv_bytes == 86) {
            auto a = 0;
        }
        {
            std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
            m_wait_send_msg.push_back(msg_info);
            m_wait_send_byte += msg_info->buffer_size;
            --m_temp_get_release_count;
            msg_info = nullptr;
        }
    }
    if (msg_info) {
        m_read_msg_pool->ReleaseMsg(msg_info);
        msg_info = nullptr;
        --m_temp_get_release_count;
    }

    {
        int32_t                     output_num = 0;
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        while (!m_wait_send_msg.empty()) {
            if (!back_worker->CanWrite(this)) {
                LOG_LYC_DEBUG("KcpWorker::RecvKcp CanWrite is false back_worker:" << back_worker << " conv:" << m_conv);
                break;
            }
            msg_info   = m_wait_send_msg.front();
            output_num = OutputDataToBack((const uint8_t*)msg_info->buffer, msg_info->buffer_size);
            if (output_num > 0) {
                if (!GetIsFormalWorker()) {
                    AddOutputToBackCount(output_num);
                }
                m_wait_send_byte -= output_num;
                if (output_num == msg_info->buffer_size) {
                    m_wait_send_msg.pop_front();
                    ++m_temp_get_release_count;
                    m_read_msg_pool->ReleaseMsg(msg_info);
                    --m_temp_get_release_count;
                } else {
                    memcpy(msg_info->buffer, msg_info->buffer + output_num, msg_info->buffer_size - output_num);
                    msg_info->buffer_size -= output_num;
                }
                msg_info = nullptr;
                all_output_num += output_num;
            } else if (output_num == 0) {
                LOG_ERROR("KcpWorker::RecvKcp OutputDataToBack fail output_num:" << output_num);
                break;
            } else {
                LOG_ERROR("KcpWorker::RecvKcp OutputDataToBack fail output_num:" << output_num);
                ret = -4;
                break;
            }
        }
    }
    poco_assert(m_temp_get_release_count == 0);
    if (m_name != "KcpSignalWorker" && now_time > m_tremp_print_recv_time + 5000) {
        LOG_LYC_INFO("KcpWorker::RecvKcp lyc_tmep "
                     << ", thread_id:" << std::this_thread::get_id() << ", conv:" << m_kcp->conv << ", this:" << this);
        m_tremp_print_recv_time = now_time;
    }
    return ret;
}

int32_t KcpWorker::KcpUpdate(int64_t now_time)
{
    int32_t ret             = 0;
    int32_t wait_send_count = 0;
    if (!m_kcp) {
        LOG_ERROR("KcpWorker::KcpUpdate m_kcp null conv:" << m_conv);
        return wait_send_count;
    }

    uint32_t next_time = 0;
    if (m_temp_flag == 3) {
        m_temp_flag = 4;
        LOG_LYC_INFO("lyc_debug ERROR KcpWorker::KcpUpdate "
                     << ", now_time:" << now_time << ", m_temp_flag:" << m_temp_flag << ", conv:" << m_conv
                     << ", this:" << this);
    }

    {
        std::lock_guard<std::mutex> lock(m_kcp_mutex);
        ret = ikcp_waitsnd(m_kcp);
        // if (GetName() == "KcpWorker") {
        //     LOG_LYC_INFO("KcpWorker::KcpUpdate "
        //                  << ", now_time:" << now_time << ", wait_send_countv:" << ret);
        // }
        next_time = ikcp_check(m_kcp, now_time);
        // if (next_time > now_time) {
        //     return wait_send_count;
        // }

        ikcp_update(m_kcp, now_time);
        // m_next_update_time = ikcp_check(m_kcp, now_time);
        wait_send_count = ikcp_waitsnd(m_kcp);
        if (ret > 0) {
            m_last_kcp_send_msg_time = now_time;
        }
        ret -= wait_send_count;
    }

    // if (m_kcp_can_send && !CanWrite(back_worker)) {
    if (m_kcp_can_send && wait_send_count < m_kcp->snd_wnd / 2) {
        Worker* back_worker = GetBack();
        SetCanWrite(back_worker, true);
        // LOG_LYC_INFO("KcpWorker::KcpUpdate SetCanWrite Back:" << back_worker << ", wait_send_count:" <<
        // wait_send_count
        //                                                       << ", true conv:" << m_conv);
    }
    return ret;
}

int32_t KcpWorker::KcpInput(const uint8_t* buffer, int32_t len)
{
    int32_t input_ret = 0;
    int32_t peeksize  = 0;
    //{
    //    if (len > KCP_HEAD_LEN) {
    //        std::string msg_hex = WorkerManager::ToHexString((const char*)buffer + KCP_HEAD_LEN, len - KCP_HEAD_LEN);
    //        LOG_LYC_INFO("lyc_debug KcpWorker::KcpInput " << GetName() << " len:" << len - KCP_HEAD_LEN
    //                                                      << ", msg_hex:" << msg_hex << ", this:" << this);
    //    }
    //}
    {
        std::lock_guard<std::mutex> lock(m_kcp_mutex);
        input_ret = ikcp_input(m_kcp, (const char*)buffer, len);
        peeksize  = ikcp_peeksize(m_kcp);
    }
    if (input_ret < 0) {
        uint32_t conv = DecodeKcpConv(buffer, len);
        LOG_ERROR("KcpWorker::KcpInput ikcp_input failed code:" << input_ret << ", m_conv:" << m_conv
                                                                << ", conv:" << conv);
        return input_ret;
    } else {
        if (!GetIsFormalWorker()) {
            AddRecvFromFrontCount(len);
        }
        // LOG_LYC_DEBUG("KcpWorker::KcpInput KCP ikcp_input len:" << len << ", conv:" << m_conv);
    }
    // if (m_recv_from_front_bytes - m_last_recv_from_front_bytes > KB * 50) {
    if (peeksize > 0) {
        int64_t now_time = GetCurrentMs();
        int32_t ret      = 0;
        // ret              = KcpUpdate(now_time);
        // ret              = RecvKcp(now_time);
        AddReadTask();
        AddWriteTask();
        //   m_next_recv_time = now_time + m_kcp->interval;
    }
    return len;
}

bool KcpWorker::SetAndGetNeedSendClose()
{
    std::lock_guard<std::mutex> lock(m_send_close_mutex);
    if (m_send_close) {
        return false;
    }
    m_send_close = true;
    return true;
}

void KcpWorker::StartTime()
{
    Worker::StartTime();
}

int32_t KcpWorker::KcpOutput(const char* buf, int len, ikcpcb* kcp, void* user)
{
    if (user == nullptr) {
        LOG_ERROR("KcpWorker::KcpOutput user is null!");
        return -1;
    }
    KcpWorker* kcp_worker   = reinterpret_cast<KcpWorker*>(user);
    Worker*    front_worker = kcp_worker->GetFront();
    if (front_worker == nullptr) {
        LOG_ERROR("KcpWorker::KcpOutput front_worker is null!");
        return -1;
    }

    int32_t ret = 0;
    //{
    //    std::string msg = std::string((const char*)buf, len);
    //    LOG_LYC_INFO("lyc_debug KcpWorker::KcpOutput " << kcp_worker->GetName() << " len:" << len << ", msg:" <<
    //    msg
    //                                                   << ", this:" << kcp_worker);
    //}

    //{
    //    LOG_LYC_INFO("lyc_debug KcpWorker::KcpOutput " << kcp_worker->GetName() << " len:" << len
    //                                                   << ", this:" << kcp_worker);
    //}
    ret = front_worker->InputDataFromBack((const uint8_t*)buf, len);
    // if (ret < 0) {
    //     LOG_ERROR("KcpWorker::KcpOutput SendUdp failed with code:" << ret << "conv:" << kcp_worker->m_conv);
    //     return ret;
    // }

    int32_t temp_interval = 10000000;

    int64_t old_byte = kcp_worker->GetOutputToFrontBytes();
    int64_t temp_num = (kcp_worker->GetOutputToFrontBytes() / temp_interval) * temp_interval;
    kcp_worker->AddOutputToFrontCount(ret);
    if ((kcp_worker->GetOutputToFrontBytes() - temp_num) >= temp_interval) {
        LOG_LYC_TRACE("KcpWorker::KcpOutput now m_output_to_front_bytes:"
                      << kcp_worker->GetOutputToFrontBytes() << ", conv:" << kcp->conv << ", temp_num:" << temp_num
                      << ", old_byte:" << old_byte);
        {
            LOG_LYC_TRACE("KCP stats conv="
                          << kcp_worker->m_kcp->conv << " snd_una=" << kcp_worker->m_kcp->snd_una
                          << " snd_nxt=" << kcp_worker->m_kcp->snd_nxt << " rcv_nxt=" << kcp_worker->m_kcp->rcv_nxt
                          << " wait_snd=" << ikcp_waitsnd(kcp_worker->m_kcp) << " rtt=" << kcp_worker->m_kcp->rx_srtt
                          << " rto=" << kcp_worker->m_kcp->rx_rto << " cwnd=" << kcp_worker->m_kcp->cwnd);
        }
    }

    return ret;
}

/* decode 32 bits unsigned int (lsb) */
static inline const char* ikcp_decode32u(const char* p, IUINT32* l)
{
#if IWORDS_BIG_ENDIAN || IWORDS_MUST_ALIGN
    *l = *(const unsigned char*)(p + 3);
    *l = *(const unsigned char*)(p + 2) + (*l << 8);
    *l = *(const unsigned char*)(p + 1) + (*l << 8);
    *l = *(const unsigned char*)(p + 0) + (*l << 8);
#else
    memcpy(l, p, 4);
#endif
    p += 4;
    return p;
}

uint32_t KcpWorker::DecodeKcpConv(const uint8_t* buffer, const int& len)
{
    uint32_t conv = 0;
    if (len >= 24) {
        ikcp_decode32u((const char*)buffer, &conv);
    }
    return conv;
}

int32_t KcpWorker::DecodeKcpFirstPackageLen(const uint8_t* buffer, const int& len)
{
    uint32_t msg_len = 0;

    // 至少要包含 24 字节（KCP 头部 + msg_len）
    if (len >= 24) {
        ikcp_decode32u((const char*)buffer + 20, &msg_len);
        return static_cast<int32_t>(msg_len);
    }

    return -1;
}

std::string KcpWorker::DecodeKcpMsg(const uint8_t* buffer, const int& len)
{
    uint32_t    msg_len = 0;
    std::string msg;
    if (len > 24) {
        ikcp_decode32u((const char*)buffer + 20, &msg_len);
        msg = std::string((const char*)buffer + 24, msg_len);
    }
    return msg;
}
