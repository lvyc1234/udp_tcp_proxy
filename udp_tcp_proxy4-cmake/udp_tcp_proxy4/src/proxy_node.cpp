#include <Poco/Dynamic/Var.h>
#include <Poco/JSON/Object.h>
#include <Poco/JSON/Parser.h>
#include <Poco/JSON/Stringifier.h>

#include "crypto_worker.h"
#include "kcp_signal_worker.h"
#include "logger.h"
#include "proxy_manager.h"
#include "proxy_node.h"
#include "socket_util.h"
#include "tcp_accept_worker.h"
#include "tcp_worker.h"
#include "udp_worker.h"

const char* ProxyNode::m_proxy_type_str[] = {"TCP_KCP_UDP", "TCP_TCP", "UDP_KCP_UDP", "UDP_UDP"};

ProxyNode::ProxyNode(ProxyManager* proxy_manager) : m_proxy_manager(proxy_manager)
{

    m_proxy_create_time = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

ProxyNode::~ProxyNode()
{
    // if (m_reliable_worker) {
    //     delete m_reliable_worker;
    //     m_reliable_worker = nullptr;
    // }
}

int32_t ProxyNode::Init(ProxyInfo* proxy_info)
{
    int32_t err = 0;

    m_is_producer       = proxy_info->is_producer;
    m_proxy_type        = proxy_info->proxy_type;
    m_local_hole_addr   = Poco::Net::SocketAddress(proxy_info->local_hole_addr_str);
    m_remote_hole_addr  = Poco::Net::SocketAddress(proxy_info->remote_hole_addr_str);
    m_reliable_type     = proxy_info->reliable_type;
    m_remote_proxy_addr = Poco::Net::SocketAddress(proxy_info->remote_proxy_ip, proxy_info->remote_proxy_port);
    m_listen_ipv4       = proxy_info->listen_ipv4;
    m_listen_ipv6       = proxy_info->listen_ipv6;
    m_cryptor_seed_my   = proxy_info->cryptor_seed_my;
    m_cryptor_seed_peer = proxy_info->cryptor_seed_peer;

    InitProxyType();
    uint64_t new_handle_fd = 0;
    if (m_hole_socket_type == Poco::Net::SocketImpl::SOCKET_TYPE_STREAM) {
        // TODO: later add tcp worker
        poco_assert(false);
    } else if (m_hole_socket_type == Poco::Net::SocketImpl::SOCKET_TYPE_DATAGRAM) {
        Poco::Net::DatagramSocket* udp_hole_socket = (Poco::Net::DatagramSocket*)proxy_info->hole_socket;
        proxy_info->hole_socket                    = nullptr;
        err = PocoSocketTransfer::ExtractAndRelease(*udp_hole_socket, new_handle_fd);
        if (err) {
            LOG_ERROR("ProxyNode::Init PocoSocketTransfer::ExtractAndRelease failed err:" << err);
            return err;
        }
        udp_hole_socket = nullptr;

        // libuv 接管
        uv_udp_t* uv_udp_handle = new uv_udp_t{};
        m_hole_worker           = new UdpWorker(uv_udp_handle, m_remote_hole_addr);
        uv_udp_handle           = nullptr;
    } else {
        poco_assert(false);
    }
    m_hole_worker->SetIsFormalWorker(this);
    m_hole_worker->Init(m_proxy_manager->GetNextWorkerManager(), nullptr);
    m_hole_worker->InitUvHandleByFd(new_handle_fd);
    if (proxy_info->encrypt_type >= 0) {
        m_encrypt_type = proxy_info->encrypt_type;
    }
    if (proxy_info->reliable_type == 0) {
        KcpSignalWorker* kcp_signal_worker = new KcpSignalWorker(this);
        kcp_signal_worker->SetIsFormalWorker(this);
        kcp_signal_worker->Init(m_proxy_manager->GetNextWorkerManager(), nullptr);
        Worker::Link(m_hole_worker, kcp_signal_worker);
        m_hole_worker->CanWrite(kcp_signal_worker);
        kcp_signal_worker->CanWrite(m_hole_worker);

        kcp_signal_worker->FirstMsgSend();
        kcp_signal_worker->AddWriteTask();
        m_reliable_signal_worker = kcp_signal_worker;
    }
    if (m_is_producer) {
        err = InitAsProducer(proxy_info);
    } else {
        err = InitAsConsumer(proxy_info);
    }
    m_hole_worker->UpdateReadEvent(true);
    return err;
}

bool ProxyNode::AddSessionByAddrStr(const std::string& connected_addr_str, SessionInfo* session_info)
{
    if (session_info == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock_session_info(m_sessions_mutex);
    std::lock_guard<std::mutex> lock_addr(m_connected_addr_str_session_id_mutex);
    std::string                 session_uid     = session_info->GetSessionUid();
    auto                        it_session_info = m_sessions.find(session_uid);
    auto                        it_addr         = m_connected_addr_str_session_id.find(connected_addr_str);
    if (it_session_info != m_sessions.end() || it_addr != m_connected_addr_str_session_id.end()) {
        return false;
    }
    m_sessions.emplace(session_uid, session_info);
    m_connected_addr_str_session_id.emplace(connected_addr_str, session_uid);

    return true;
}

int32_t ProxyNode::RemoveSessionByAddrStr(const std::string& connected_addr_str)
{
    int32_t                     err = 0;
    std::lock_guard<std::mutex> lock_session_info(m_sessions_mutex);
    std::lock_guard<std::mutex> lock_addr(m_connected_addr_str_session_id_mutex);
    std::string                 session_id;
    auto                        it_session_id = m_connected_addr_str_session_id.find(connected_addr_str);
    if (it_session_id != m_connected_addr_str_session_id.end()) {
        session_id = it_session_id->second;
    }
    if (session_id.empty()) {
        err = -1;
    }
    auto it_session_info = m_sessions.find(session_id);
    auto it_addr         = m_connected_addr_str_session_id.find(connected_addr_str);
    if (it_session_info == m_sessions.end() || it_addr == m_connected_addr_str_session_id.end()) {
        err = -2;
    }
    if (it_session_info != m_sessions.end()) {
        m_sessions.erase(it_session_info);
    }
    if (it_addr != m_connected_addr_str_session_id.end()) {
        m_connected_addr_str_session_id.erase(it_addr);
    }
    return err;
}

std::string ProxyNode::GetSessionIdByAddrStr(const std::string& connected_addr_str)
{
    std::lock_guard<std::mutex> lock(m_connected_addr_str_session_id_mutex);
    auto                        it = m_connected_addr_str_session_id.find(connected_addr_str);
    if (it != m_connected_addr_str_session_id.end()) {
        return it->second;
    }
    return "";
}

int32_t ProxyNode::StopProxy()
{
    int32_t err = 0;
    {
        std::lock_guard<std::mutex> lock(m_life_cycle_mutex);
        if (m_proxy_node_life_cycle < LIFE_STOP) {
            m_proxy_node_life_cycle = LIFE_STOP;
        } else {
            LOG_ERROR("ProxyNode::StopProxy proxy_node_life_cycle:" << m_proxy_node_life_cycle);
            err = -1;
            return err;
        }
    }
    std::lock_guard<std::mutex> lock_session_info(m_sessions_mutex);
    Worker*                     session_worker = nullptr;
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        SessionInfo* session_info = it->second;
        if (session_info->GetIsProducer()) {
            session_worker = session_info->GetFirstFrontWorker();
        } else {
            session_worker = session_info->GetFirstBackWorker();
        }
        if (session_worker == nullptr) {
            LOG_ERROR("ProxyNode::StopProxy session_worker is nullptr"
                      << ", session_info:" << session_info << ", is_producer:" << session_info->GetIsProducer());
            err = -1;
            poco_assert(false);
            break;
        }
        session_info->ReportSessionNeedClose(session_worker, 0, true);
        session_info->ReportSessionNeedClose(session_worker, 0, false);
    }
    if (err) {
        return err;
    }

    return err;
}

void ProxyNode::InitProxyType()
{
    std::string identity;
    if (m_is_producer) {
        identity = "Producer";
    } else {
        identity = "Consumer";
    }
    std::string proxy_type_str;
    if (m_proxy_type >= 0 && m_proxy_type < PROXYTYPE_COUNT) {
        proxy_type_str = m_proxy_type_str[m_proxy_type];
    } else {
        proxy_type_str = "Unknown";
        poco_assert(false);
    }
    auto aaa = proxy_type_str.substr(proxy_type_str.size() - 3, 3);
    if (proxy_type_str.substr(proxy_type_str.size() - 3, 3) == "TCP") {
        m_hole_socket_type = Poco::Net::SocketImpl::SOCKET_TYPE_STREAM;
    } else if (proxy_type_str.substr(proxy_type_str.size() - 3, 3) == "UDP") {
        m_hole_socket_type = Poco::Net::SocketImpl::SOCKET_TYPE_DATAGRAM;
    } else {
        LOG_WARN("ProxyNode::InitProxyType Unknown proxy type" << m_proxy_type);
        m_hole_socket_type = Poco::Net::SocketImpl::SOCKET_TYPE_RAW;
    }
    m_proxy_uid = proxy_type_str + "-" + identity;
}

int32_t ProxyNode::InitAsProducer(ProxyInfo* proxy_info)
{
    int32_t err = 0;
    if (proxy_info->proxy_local_ip.empty()) {
        err = -1;
        LOG_ERROR("ProxyNode::InitAsProducer failed, proxy_local_ip is empty");
        return err;
    }
    m_proxy_node_addr = Poco::Net::SocketAddress(proxy_info->proxy_local_ip, proxy_info->proxy_local_port);
    if (m_proxy_type == UDP_UDP) {
        SessionInfo* session_info = CreateUdp2UdpProxyForProducer(m_hole_worker);
        if (session_info == nullptr) {
            LOG_ERROR("ProxyNode::InitAsProducer fail "
                      << ", this:" << this);
            // TODO close this proxy
            return -1;
        } else {
            LOG_INFO("ProxyNode::InitAsProducer success"
                     << ", session_info:" << session_info << ", session_uid:" << session_info->GetSessionUid()
                     << ", this:" << this);
        }
    }
    return 0;
}

int32_t ProxyNode::InitAsConsumer(ProxyInfo* proxy_info)
{
    int32_t err = 0;
    if (proxy_info->proxy_local_ip.empty()) {
        m_proxy_node_addr = Poco::Net::SocketAddress(proxy_info->proxy_local_port);
    } else {
        m_proxy_node_addr = Poco::Net::SocketAddress(proxy_info->proxy_local_ip, proxy_info->proxy_local_port);
    }
    if (m_proxy_uid.substr(0, 3) == "TCP") {
        uv_tcp_t* tcp_accept_handle = new uv_tcp_t{};
        LOG_INFO("ProxyNode::InitAsConsumer new uv_tcp_t tcp_accept_handle:" << tcp_accept_handle);
        Poco::Net::SocketAddress listener_addr(proxy_info->proxy_local_ip, proxy_info->proxy_local_port);
        m_listen_worker   = new TcpAcceptWorker(tcp_accept_handle, listener_addr);
        tcp_accept_handle = nullptr;
        m_listen_worker->SetIsFormalWorker(this);
        m_listen_worker->Init(m_proxy_manager->GetNextWorkerManager(), nullptr);
        m_listen_worker->UpdateReadEvent(true);
    } else if (m_proxy_uid.substr(0, 3) == "UDP") {
        // TODO: later add udp worker
        uv_udp_t* udp_handle = new uv_udp_t{};
        LOG_INFO("ProxyNode::InitAsConsumer new uv_udp_t udp_handle:" << udp_handle);
        Poco::Net::SocketAddress temp_addr;
        Poco::Net::SocketAddress listener_addr(proxy_info->proxy_local_ip, proxy_info->proxy_local_port);
        UdpWorker*               udp_worker = new UdpWorker(udp_handle, temp_addr);
        m_listen_worker                     = udp_worker;
        udp_worker->SetListenAddress(listener_addr);
        udp_worker->SetIsFormalWorker(this);
        udp_worker->SetIsFront(false);
        udp_worker->Init(m_proxy_manager->GetNextWorkerManager(), nullptr);
        udp_worker->UpdateReadEvent(true);
        LOG_INFO("ProxyNode::InitAsConsumer new UdpWorker as back worker"
                 << ", udp_handle:" << udp_handle << ", udp_worker:" << udp_worker);
        udp_worker = nullptr;
        udp_handle = nullptr;
        // poco_assert(false);
    } else {
        poco_assert(false);
    }
    return 0;
}

bool ProxyNode::SetHoleWorker(Worker* hole_worker)
{
    if (m_hole_worker != nullptr) {
        return false;
    }
    m_hole_worker = hole_worker;
    return true;
}

bool ProxyNode::SetListenWorker(Worker* listen_worker)
{
    if (m_listen_worker != nullptr) {
        return false;
    }
    m_listen_worker = listen_worker;
    return true;
}

bool ProxyNode::SetReliableType(int32_t reliable_type)
{
    if (m_reliable_type != -1) {
        return false;
    }
    m_reliable_type = reliable_type;
    return true;
}

bool ProxyNode::SetReliableSignalWorker(Worker* reliable_signal_worker)
{
    if (m_reliable_signal_worker != nullptr) {
        return false;
    }
    m_reliable_signal_worker = reliable_signal_worker;
    return true;
}

int32_t ProxyNode::AddWaitCloseSession(SessionInfo* session_info)
{
    int32_t     err               = 0;
    bool        sessions_is_empty = false;
    std::string session_uid       = session_info->GetSessionUid();
    {
        std::lock_guard<std::mutex> lock_session(m_sessions_mutex);
        auto                        it = m_sessions.find(session_uid);
        if (it == m_sessions.end()) {
            LOG_ERROR("ProxyNode::AddWaitCloseSession fail not find"
                      << ", session_uid:" << session_uid << ", session_info:" << session_info);
            err = -1;
            return err;
        }
        m_sessions.erase(it);
        LOG_INFO("ProxyNode::AddWaitCloseSession m_sessions erase "
                 << ", session_uid:" << session_uid << ", session_info:" << session_info);
        if (m_sessions.empty()) {
            sessions_is_empty = true;
        }
    }
    RemoveSessionByAddrStr(session_info->GetFrontWorkerDiffAddr().toString());
    m_proxy_manager->DeleteSessionInfo(this, session_info);

    {
        std::lock_guard<std::mutex> lock(m_life_cycle_mutex);
        if (m_proxy_node_life_cycle >= LIFE_STOP && sessions_is_empty) {
            if (m_hole_worker != nullptr) {
                m_hole_worker->NotifyClose(3);
            }
            if (m_listen_worker != nullptr) {
                m_listen_worker->NotifyClose(3);
            }
            if (m_reliable_signal_worker != nullptr) {
                m_reliable_signal_worker->NotifyClose(3);
            }
        }
    }
    return 0;
}

void ProxyNode::OnDeleteSessionInfoAsyncEvent(uv_loop_t* loop, void* _session_info) const
{
    SessionInfo* session_info = (SessionInfo*)_session_info;
    if (session_info == nullptr) {
        LOG_ERROR("ProxyNode::OnDeleteSessionInfoAsyncEvent session_info is nullptr "
                  << ", this:" << this);
        poco_assert(false);
        return;
    }
    session_info->ReleaseWorker();
    LOG_DEBUG("ProxyNode::OnDeleteSessionInfoAsyncEvent delete "
              << ", session_uid:" << session_info->GetSessionUid() << ", session_info:" << session_info
              << ", session_close_type:" << SessionInfo::GetSessionCloseTypeStr(session_info->GetSessionCloseType()));
    delete session_info;
    session_info = nullptr;
}

WorkerManager* ProxyNode::GetNextWorkerManager()
{
    return m_proxy_manager->GetNextWorkerManager();
}

SessionInfo* ProxyNode::CreateTcp2Kcp2UdpProxyForProducer(Worker* first_front_worker)
{
    SessionInfo* session_info = nullptr;
    int32_t      err          = 0;
    LOG_INFO("ProxyManager::CreateTcp2Kcp2UdpProxyForProducer "
             << ", local_target_addr:" << GetProxyNodeAddr().toString() << ", first_front_worker:" << first_front_worker
             << ", m_encrypt_type:" << m_encrypt_type << ", this:" << this);
    if (first_front_worker == nullptr) {
        LOG_ERROR("ProxyManager::CreateTcp2Kcp2UdpProxyForProducer "
                  << ", first_front_worker:" << first_front_worker << ", is nullprt"
                  << ", this:" << this);
        err = -1;
        return session_info;
    }
    std::string session_uid   = m_proxy_manager->GenerateSessionUid();
    session_info              = new SessionInfo(this, session_uid, nullptr, first_front_worker);
    uv_tcp_t*  client         = new uv_tcp_t{};
    TcpWorker* tcp_worker     = nullptr;
    Worker*    encrypt_worker = nullptr;
    Worker*    back_worker    = nullptr;
    do {
        tcp_worker = new TcpWorker(client, GetProxyNodeAddr());
        err        = tcp_worker->Init(m_proxy_manager->GetNextWorkerManager(), session_info);
        if (err) {
            LOG_ERROR("TcpAcceptWorker::OnRead tcp_worker->Init failed");
            break;
        }
        back_worker = tcp_worker;
        session_info->AddWorker(tcp_worker, tcp_worker->GetWorkerManager());
        if (m_encrypt_type >= 0) {
            // TODO: add encrypt
            // session_info->m_encrypt_worker = new;
            if (m_encrypt_type == 0) {
                encrypt_worker = new CryptoWorker();
                encrypt_worker->Init(tcp_worker->GetWorkerManager(), session_info);
                CryptoWorker* crypto_worker = (CryptoWorker*)encrypt_worker;
                crypto_worker->SetCryptorSeedMy(m_cryptor_seed_my);
                crypto_worker->SetCryptorSeedPeer(m_cryptor_seed_peer);
            }
        }

        if (encrypt_worker) {
            session_info->SetEncryptWorker(encrypt_worker);
            session_info->AddWorker(encrypt_worker, encrypt_worker->GetWorkerManager());
            err = Worker::Link(encrypt_worker, tcp_worker);
            if (err) {
                LOG_ERROR("ProxyManager::CreateTcp2Kcp2UdpProxyForProducer Link fail");
                err = -1;
                break;
            }
            back_worker = encrypt_worker;
        }

        session_info->AddWorker(first_front_worker, first_front_worker->GetWorkerManager());
        err = Worker::Link(first_front_worker, back_worker);
        if (err) {
            LOG_ERROR("ProxyManager::CreateTcp2Kcp2UdpProxyForProducer Link fail");
            err = -1;
            break;
        }
        tcp_worker->InitUvHandleByAddr(GetProxyNodeAddr());
        LOG_DEBUG("ProxyManager::CreateTcp2Kcp2UdpProxyForProducer InitUvHandleByAddr "
                  << ", tcp_worker:" << tcp_worker << ", first_front_worker:" << first_front_worker
                  << ", proxy_node_addr:" << GetProxyNodeAddr().toString() << ", this:" << this);
    } while (0);
    if (err) {
        delete client;
        client = nullptr;
        if (tcp_worker) {
            delete tcp_worker;
            tcp_worker = nullptr;
        }
        if (encrypt_worker) {
            delete encrypt_worker;
            encrypt_worker = nullptr;
        }
    }
    return session_info;
}

SessionInfo* ProxyNode::CreateTcp2Kcp2UdpProxyForConsumer(Worker* first_back_worker)
{
    SessionInfo*                session_info = nullptr;
    std::lock_guard<std::mutex> lock(m_life_cycle_mutex);
    if (m_proxy_node_life_cycle >= LIFE_STOP) {
        LOG_ERROR("ProxyManager::CreateTcp2Kcp2UdpProxyForConsumer fail "
                  << ", m_proxy_node_life_cycle:" << m_proxy_node_life_cycle << ", this:" << this);
        return session_info;
    }
    int32_t err = 0;
    LOG_INFO("ProxyManager::CreateTcp2Kcp2UdpProxyForConsumer "
             << ", local_target_addr:" << GetProxyNodeAddr().toString() << ", first_back_worker:" << first_back_worker
             << ", m_encrypt_type:" << m_encrypt_type << ", this:" << this);
    if (first_back_worker == nullptr) {
        LOG_ERROR("ProxyManager::CreateTcp2Kcp2UdpProxyForConsumer "
                  << ", first_back_worker:" << first_back_worker << ", is nullprt"
                  << ", this:" << this);
        err = -1;
        return session_info;
    }
    std::string session_uid = m_proxy_manager->GenerateSessionUid();
    session_info            = new SessionInfo(this, session_uid, first_back_worker, nullptr);

    KcpSignalWorker*   kcp_signal_worker    = (KcpSignalWorker*)GetReliableSignalWorker();
    Worker*            reliable_back_worker = nullptr;
    Worker*            encrypt_worker       = nullptr;
    Worker*            front_worker         = nullptr;
    int32_t            encrypt_type         = GetEncryptType();
    int32_t            reliable_type        = GetReliableType();
    std::list<Worker*> worker_list;

    do {
        if (reliable_type >= 0) {
            if (reliable_type == 0) {
                KcpWorker* kcp_worker = new KcpWorker();
                kcp_worker->Init(GetNextWorkerManager(), session_info);
                reliable_back_worker                 = kcp_worker;
                session_info->m_reliable_back_worker = reliable_back_worker;
                front_worker                         = reliable_back_worker;
                worker_list.push_back(reliable_back_worker);
            }
        } else {
            front_worker = GetHoleWorker();
            worker_list.push_back(front_worker);
        }

        if (encrypt_type != -1) {
            // TODO: encrypt
            // .....
            if (encrypt_type == 0) {
                encrypt_worker              = new CryptoWorker();
                err                         = encrypt_worker->Init(GetNextWorkerManager(), session_info);
                CryptoWorker* crypto_worker = (CryptoWorker*)encrypt_worker;
                crypto_worker->SetCryptorSeedMy(m_cryptor_seed_my);
                crypto_worker->SetCryptorSeedPeer(m_cryptor_seed_peer);
            }
            if (err) {
                LOG_ERROR("ProxyNode::CreateTcp2Kcp2UdpProxyForConsumer Init encrypt_worker failed "
                          << ", encrypt_worker:" << encrypt_worker << ", this:" << this);
                break;
            }
        }
        if (encrypt_worker) {
            session_info->m_encrypt_worker = encrypt_worker;
            worker_list.push_back(encrypt_worker);
            err = Worker::Link(front_worker, encrypt_worker);
            if (err) {
                LOG_ERROR("ProxyNode::CreateTcp2Kcp2UdpProxyForConsumer Worker::Link failed "
                          << ", front_worker:" << front_worker << ", front_worker_name:" << front_worker->GetName()
                          << ", encrypt_worker:" << encrypt_worker
                          << ", encrypt_worker_name:" << encrypt_worker->GetName() << ", this:" << this);
                break;
            }
            // encrypt_worker->SetCanWrite(front_worker,true);
            front_worker = encrypt_worker;
        }

        first_back_worker->Init(GetNextWorkerManager(), session_info);
        worker_list.push_back(first_back_worker);
        err = Worker::Link(front_worker, first_back_worker);
        if (err) {
            LOG_ERROR("ProxyNode::CreateTcp2Kcp2UdpProxyForConsumer Worker::Link failed "
                      << ", front_worker:" << front_worker << ", first_back_worker:" << first_back_worker
                      << ", first_back_worker_name:" << first_back_worker->GetName() << ", this:" << this);
            break;
        }
        first_back_worker->SetCanWrite(front_worker, true);
    } while (0);
    if (err) {
        LOG_ERROR("ProxyNode::CreateTcp2Kcp2UdpProxyForConsumer fail delete "
                  << ", session_info:" << session_info << ", session_uid:" << session_info->GetSessionUid()
                  << ", this:" << this);
        if (reliable_back_worker) {
            delete reliable_back_worker;
            reliable_back_worker = nullptr;
        }
        if (encrypt_worker) {
            delete encrypt_worker;
            encrypt_worker = nullptr;
        }
        if (session_info) {
            delete session_info;
            session_info = nullptr;
        }
    } else {
        Worker* temp_worker = nullptr;
        for (auto it = worker_list.begin(); it != worker_list.end(); ++it) {
            temp_worker = *it;
            session_info->AddWorker(temp_worker, temp_worker->GetWorkerManager());
        }
        if (reliable_back_worker) {
            ((KcpWorker*)reliable_back_worker)->StartTime();
            kcp_signal_worker->AddWaitConvKcpWorker((KcpWorker*)reliable_back_worker);
            kcp_signal_worker->SendCreate((KcpWorker*)reliable_back_worker, session_info);
        }
    }

    return session_info;
}

SessionInfo* ProxyNode::CreateUdp2UdpProxyForProducer(Worker* first_front_worker)
{
    SessionInfo* session_info = nullptr;
    int32_t      err          = 0;
    LOG_INFO("ProxyManager::CreateUdp2UdpProxyForProducer "
             << ", local_target_addr:" << GetProxyNodeAddr().toString() << ", first_front_worker:" << first_front_worker
             << ", m_encrypt_type:" << m_encrypt_type << ", this:" << this);
    if (first_front_worker == nullptr) {
        LOG_ERROR("ProxyManager::CreateUdp2UdpProxyForProducer "
                  << ", first_front_worker:" << first_front_worker << ", is nullprt"
                  << ", this:" << this);
        err = -1;
        return session_info;
    }
    std::string session_uid   = m_proxy_manager->GenerateSessionUid();
    session_info              = new SessionInfo(this, session_uid, nullptr, first_front_worker);
    uv_udp_t*  client         = new uv_udp_t{};
    UdpWorker* udp_worker     = nullptr;
    Worker*    encrypt_worker = nullptr;
    Worker*    back_worker    = nullptr;
    do {
        udp_worker = new UdpWorker(client, GetProxyNodeAddr());
        udp_worker->SetIsFront(false);
        err = udp_worker->Init(m_proxy_manager->GetNextWorkerManager(), session_info);
        if (err) {
            LOG_ERROR("TcpAcceptWorker::OnRead tcp_worker->Init failed");
            break;
        }
        back_worker = udp_worker;
        if (m_encrypt_type >= 0) {
            // TODO: add encrypt
            // session_info->m_encrypt_worker = new;
            if (m_encrypt_type == 0) {
                encrypt_worker = new CryptoWorker();
                encrypt_worker->Init(udp_worker->GetWorkerManager(), session_info);
                CryptoWorker* crypto_worker = (CryptoWorker*)encrypt_worker;
                crypto_worker->SetCryptorSeedMy(m_cryptor_seed_my);
                crypto_worker->SetCryptorSeedPeer(m_cryptor_seed_peer);
                std::string temp_public_key = "temp_public_key";
                crypto_worker->SetPeerPublicKey(temp_public_key);
            }
        }

        if (encrypt_worker) {
            session_info->SetEncryptWorker(encrypt_worker);
            session_info->AddWorker(encrypt_worker, encrypt_worker->GetWorkerManager());
            err = Worker::Link(encrypt_worker, udp_worker);
            if (err) {
                LOG_ERROR("ProxyManager::CreateUdp2UdpProxyForProducer Link fail");
                err = -1;
                break;
            }
            back_worker = encrypt_worker;
        }

        err = Worker::Link(first_front_worker, back_worker);
        if (err) {
            LOG_ERROR("ProxyManager::CreateUdp2UdpProxyForProducer Link fail");
            err = -1;
            break;
        }

        udp_worker->InitUvHandleByAddr(GetProxyNodeAddr());
        LOG_DEBUG("ProxyManager::CreateUdp2UdpProxyForProducer InitUvHandleByAddr "
                  << ", udp_worker:" << udp_worker << ", first_front_worker:" << first_front_worker
                  << ", proxy_node_addr:" << GetProxyNodeAddr().toString() << ", this:" << this);
    } while (0);
    if (err) {
        delete client;
        client = nullptr;
        if (udp_worker) {
            delete udp_worker;
            udp_worker = nullptr;
        }
        if (encrypt_worker) {
            delete encrypt_worker;
            encrypt_worker = nullptr;
        }
    }
    return session_info;
}

SessionInfo* ProxyNode::CreateUdp2UdpProxyForConsumer(Worker* first_back_worker)
{
    SessionInfo*                session_info = nullptr;
    std::lock_guard<std::mutex> lock(m_life_cycle_mutex);
    if (m_proxy_node_life_cycle >= LIFE_STOP) {
        LOG_ERROR("ProxyManager::CreateUdp2UdpProxyForConsumer fail "
                  << ", m_proxy_node_life_cycle:" << m_proxy_node_life_cycle << ", this:" << this);
        return session_info;
    }
    int32_t err = 0;
    LOG_INFO("ProxyManager::CreateUdp2UdpProxyForConsumer "
             << ", local_target_addr:" << GetProxyNodeAddr().toString() << ", first_back_worker:" << first_back_worker
             << ", m_encrypt_type:" << m_encrypt_type << ", this:" << this);
    if (first_back_worker == nullptr) {
        LOG_ERROR("ProxyManager::CreateUdp2UdpProxyForConsumer "
                  << ", first_back_worker:" << first_back_worker << ", is nullprt"
                  << ", this:" << this);
        err = -1;
        return session_info;
    }
    std::string session_uid = m_proxy_manager->GenerateSessionUid();
    session_info            = new SessionInfo(this, session_uid, first_back_worker, nullptr);

    Worker*            reliable_back_worker = nullptr;
    Worker*            encrypt_worker       = nullptr;
    Worker*            front_worker         = nullptr;
    int32_t            encrypt_type         = GetEncryptType();
    int32_t            reliable_type        = GetReliableType();
    std::list<Worker*> worker_list;
    do {
        // TODO reliable_type worker
        if (reliable_type >= 0) {
            if (reliable_type == 0) {
                poco_assert(false);
            }
        } else {
            front_worker = GetHoleWorker();
        }

        if (encrypt_type != -1) {
            // TODO: encrypt
            // .....
            if (encrypt_type == 0) {
                encrypt_worker              = new CryptoWorker();
                err                         = encrypt_worker->Init(GetNextWorkerManager(), session_info);
                CryptoWorker* crypto_worker = (CryptoWorker*)encrypt_worker;
                crypto_worker->SetCryptorSeedMy(m_cryptor_seed_my);
                crypto_worker->SetCryptorSeedPeer(m_cryptor_seed_peer);
                std::string temp_public_key = "temp_public_key";
                crypto_worker->SetPeerPublicKey(temp_public_key);
            }
            if (err) {
                LOG_ERROR("ProxyNode::CreateUdp2UdpProxyForConsumer Init encrypt_worker failed "
                          << ", encrypt_worker:" << encrypt_worker << ", this:" << this);
                break;
            }
        }
        if (encrypt_worker) {
            session_info->m_encrypt_worker = encrypt_worker;
            worker_list.push_back(encrypt_worker);
            err = Worker::Link(front_worker, encrypt_worker);
            if (err) {
                LOG_ERROR("ProxyNode::CreateUdp2UdpProxyForConsumer Worker::Link failed "
                          << ", front_worker:" << front_worker << ", front_worker_name:" << front_worker->GetName()
                          << ", encrypt_worker:" << encrypt_worker
                          << ", encrypt_worker_name:" << encrypt_worker->GetName() << ", this:" << this);
                break;
            }
            // encrypt_worker->SetCanWrite(front_worker,true);
            front_worker = encrypt_worker;
        }

        err = Worker::Link(front_worker, first_back_worker);
        if (err) {
            LOG_ERROR("ProxyNode::CreateUdp2UdpProxyForConsumer Worker::Link failed "
                      << ", front_worker:" << front_worker << ", first_back_worker:" << first_back_worker
                      << ", first_back_worker_name:" << first_back_worker->GetName() << ", this:" << this);
            break;
        }
        first_back_worker->SetCanWrite(front_worker, true);
    } while (0);
    if (err) {
        LOG_ERROR("ProxyNode::CreateUdp2UdpProxyForConsumer fail delete "
                  << ", session_info:" << session_info << ", session_uid:" << session_info->GetSessionUid()
                  << ", this:" << this);
        if (reliable_back_worker) {
            delete reliable_back_worker;
            reliable_back_worker = nullptr;
        }
        if (encrypt_worker) {
            delete encrypt_worker;
            encrypt_worker = nullptr;
        }
        if (session_info) {
            delete session_info;
            session_info = nullptr;
        }
    } else {
        Worker* temp_worker = nullptr;
        for (auto it = worker_list.begin(); it != worker_list.end(); ++it) {
            temp_worker = *it;
            session_info->AddWorker(temp_worker, temp_worker->GetWorkerManager());
        }
        if (reliable_back_worker) {
            poco_assert(false);
        }
    }

    return session_info;
}

void ProxyNode::ReportFormalWorkerClosed(Worker* worker)
{
    std::lock_guard<std::mutex> lock(m_life_cycle_mutex);
    if (worker == m_hole_worker) {
        m_wait_delete_formal_workers.push(m_hole_worker);
        m_hole_worker = nullptr;
    } else if (worker == m_listen_worker) {
        m_wait_delete_formal_workers.push(m_listen_worker);
        m_listen_worker = nullptr;
    } else if (worker == m_reliable_signal_worker) {
        m_wait_delete_formal_workers.push(m_reliable_signal_worker);
        m_reliable_signal_worker = nullptr;
    } else {
        LOG_ERROR("ProxyNode::ReportFormalWorkerClosed worker is no proxy_node member"
                  << ", worker:" << worker << ", this:" << this);
        poco_assert(false);
    }

    LOG_LYC_INFO("ProxyNode::ReportFormalWorkerClosed " << worker->GetName() << ", worker:" << worker
                                                        << ", this:" << this);

    if (m_proxy_node_life_cycle < LIFE_WAIT_CLOSE && m_hole_worker == nullptr && m_listen_worker == nullptr
        && m_reliable_signal_worker == nullptr) {
        m_proxy_node_life_cycle = LIFE_WAIT_CLOSE;
        m_proxy_manager->RemoveProxyNode(this);
    }
}

ProxyNode::ProxyNodeLifeCycle ProxyNode::GetProxyNodeLifeCycle()
{
    std::lock_guard<std::mutex> lock(m_life_cycle_mutex);
    return m_proxy_node_life_cycle;
}

std::string ProxyNode::ToString()
{
    std::ostringstream oss;

    oss << "ProxyNode Info:";
    oss << "is_producer:" << (m_is_producer ? "true" : "false") << ", ";
    oss << "proxy_type :" << m_proxy_type << ", ";
    oss << "proxy_node_addr:" << m_proxy_node_addr.toString() << ", ";
    oss << "sessions_count:" << GetSessionSize() << ", ";
    oss << "reliable_type:" << m_reliable_type << ", ";
    oss << "reliable_worker:" << m_reliable_signal_worker << ", ";
    oss << "session_create_time:" << m_proxy_create_time;

    return oss.str();
}

std::string ProxyInfo::ToString() const
{
    std::ostringstream oss;

    oss << "proxy_type: " << static_cast<int>(proxy_type) << ", "
        << "hole_socket: " << hole_socket << ", "
        << "local_hole_addr_str: " << local_hole_addr_str << ", "
        << "remote_hole_addr_str: " << remote_hole_addr_str << ", "
        << "proxy_local_ip: " << proxy_local_ip << ", "
        << "proxy_local_port: " << proxy_local_port << ", "
        << "remote_proxy_ip: " << remote_proxy_ip << ", "
        << "remote_proxy_port: " << remote_proxy_port << ", "
        << "encrypt_type: " << encrypt_type << ", "
        << "reliable_type: " << reliable_type << ", "
        << "cryptor_seed_my: " << cryptor_seed_my << ", "
        << "cryptor_seed_peer: " << cryptor_seed_peer << ", "
        << "is_producer: " << (is_producer ? "true" : "false") << ", "
        << "listen_ipv4: " << (listen_ipv4 ? "true" : "false") << ", "
        << "listen_ipv6: " << (listen_ipv6 ? "true" : "false");

    return oss.str();
}

std::string ProxyInfo::IsPair(const ProxyInfo& remote_proxy_info) const
{
    std::string info;
    if (remote_proxy_info.proxy_type != proxy_type) {
        info += "proxy_type not match; ";
    }
    if (remote_proxy_info.is_producer == is_producer) {
        info += "is_producer not match; ";
    }
    if (remote_proxy_info.encrypt_type != encrypt_type) {
        info += "encrypt_type not match; ";
    }
    if (remote_proxy_info.reliable_type != reliable_type) {
        info += "reliable_type not match; ";
    }
    if (remote_proxy_info.cryptor_seed_my != cryptor_seed_peer) {
        info += "cryptor_seed_my not match; ";
    }
    if (remote_proxy_info.cryptor_seed_peer != cryptor_seed_my) {
        info += "cryptor_seed_peer not match; ";
    }
    if (remote_proxy_info.listen_ipv4 != listen_ipv4) {
        info += "listen_ipv4 not match; ";
    }
    if (remote_proxy_info.listen_ipv6 != listen_ipv6) {
        info += "listen_ipv6 not match; ";
    }

    return info;
}

std::string ProxyInfo::Encode(const ProxyInfo& _proxy_info)
{ // 创建 JSON 对象
    Poco::JSON::Object json_obj;

    // 将成员变量添加到 JSON 对象中
    json_obj.set("proxy_type", static_cast<int>(_proxy_info.proxy_type));
    json_obj.set("local_hole_addr_str", _proxy_info.local_hole_addr_str);
    json_obj.set("remote_hole_addr_str", _proxy_info.remote_hole_addr_str);
    json_obj.set("proxy_local_ip", _proxy_info.proxy_local_ip);
    json_obj.set("proxy_local_port", _proxy_info.proxy_local_port);
    json_obj.set("remote_proxy_ip", _proxy_info.remote_proxy_ip);
    json_obj.set("remote_proxy_port", _proxy_info.remote_proxy_port);
    json_obj.set("encrypt_type", _proxy_info.encrypt_type);
    json_obj.set("reliable_type", _proxy_info.reliable_type);
    json_obj.set("cryptor_seed_my", _proxy_info.cryptor_seed_my);
    json_obj.set("cryptor_seed_peer", _proxy_info.cryptor_seed_peer);
    json_obj.set("is_producer", _proxy_info.is_producer);
    json_obj.set("listen_ipv4", _proxy_info.listen_ipv4);
    json_obj.set("listen_ipv6", _proxy_info.listen_ipv6);

    // 将 JSON 对象转为字符串
    std::ostringstream oss;
    json_obj.stringify(oss);
    return oss.str();
}

ProxyInfo ProxyInfo::Decode(const std::string& _proxy_info_str)
{
    // 创建一个 JSON 解析器
    Poco::JSON::Parser parser;
    Poco::Dynamic::Var result;
    try {
        // 尝试解析 JSON 字符串
        result = parser.parse(_proxy_info_str);
    } catch (...) {
        return ProxyInfo(ProxyNode::ProxyType::PROXYTYPE_COUNT, 0, nullptr);
    }

    Poco::JSON::Object::Ptr json_obj = result.extract<Poco::JSON::Object::Ptr>();

    // 定义 ProxyInfo 中的各个字段，并为每个字段提供安全检查
    int                proxy_type  = 0;
    Poco::Net::Socket* hole_socket = nullptr;
    std::string        local_hole_addr_str, remote_hole_addr_str;
    std::string        proxy_local_ip, remote_proxy_ip;
    uint16_t           proxy_local_port = 0, remote_proxy_port = 0;
    int32_t            encrypt_type = -1, reliable_type = 0;
    std::string        cryptor_seed_my, cryptor_seed_peer;
    bool               is_producer = false, listen_ipv4 = true, listen_ipv6 = true;

    // 安全检查每个字段是否存在，并进行适当的类型转换
    if (json_obj->has("proxy_type")) {
        proxy_type = json_obj->getValue<int>("proxy_type");
    }

    if (json_obj->has("local_hole_addr_str")) {
        local_hole_addr_str = json_obj->getValue<std::string>("local_hole_addr_str");
    }

    if (json_obj->has("remote_hole_addr_str")) {
        remote_hole_addr_str = json_obj->getValue<std::string>("remote_hole_addr_str");
    }

    if (json_obj->has("proxy_local_ip")) {
        proxy_local_ip = json_obj->getValue<std::string>("proxy_local_ip");
    }

    if (json_obj->has("proxy_local_port")) {
        proxy_local_port = json_obj->getValue<int>("proxy_local_port");
    }

    if (json_obj->has("remote_proxy_ip")) {
        remote_proxy_ip = json_obj->getValue<std::string>("remote_proxy_ip");
    }

    if (json_obj->has("remote_proxy_port")) {
        remote_proxy_port = json_obj->getValue<int>("remote_proxy_port");
    }

    if (json_obj->has("encrypt_type")) {
        encrypt_type = json_obj->getValue<int>("encrypt_type");
    }

    if (json_obj->has("reliable_type")) {
        reliable_type = json_obj->getValue<int>("reliable_type");
    }

    if (json_obj->has("cryptor_seed_my")) {
        cryptor_seed_my = json_obj->getValue<std::string>("cryptor_seed_my");
    }

    if (json_obj->has("cryptor_seed_peer")) {
        cryptor_seed_peer = json_obj->getValue<std::string>("cryptor_seed_peer");
    }

    if (json_obj->has("is_producer")) {
        is_producer = json_obj->getValue<bool>("is_producer");
    }

    if (json_obj->has("listen_ipv4")) {
        listen_ipv4 = json_obj->getValue<bool>("listen_ipv4");
    }

    if (json_obj->has("listen_ipv6")) {
        listen_ipv6 = json_obj->getValue<bool>("listen_ipv6");
    }

    // 创建 ProxyInfo 对象并初始化
    ProxyInfo proxy_info(static_cast<ProxyNode::ProxyType>(proxy_type), is_producer, hole_socket);
    proxy_info.local_hole_addr_str  = local_hole_addr_str;
    proxy_info.remote_hole_addr_str = remote_hole_addr_str;
    proxy_info.proxy_local_ip       = proxy_local_ip;
    proxy_info.proxy_local_port     = proxy_local_port;
    proxy_info.remote_proxy_ip      = remote_proxy_ip;
    proxy_info.remote_proxy_port    = remote_proxy_port;
    proxy_info.encrypt_type         = encrypt_type;
    proxy_info.reliable_type        = reliable_type;
    proxy_info.cryptor_seed_my      = cryptor_seed_my;
    proxy_info.cryptor_seed_peer    = cryptor_seed_peer;
    proxy_info.listen_ipv4          = listen_ipv4;
    proxy_info.listen_ipv6          = listen_ipv6;

    return proxy_info;
}
