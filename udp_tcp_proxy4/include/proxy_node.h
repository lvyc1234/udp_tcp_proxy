#ifndef __PROXY_NODE_H__
#define __PROXY_NODE_H__

#include <atomic>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <mutex>
#include <queue>
#include <sstream>
#include <string>
#include <unordered_map>

#include <Poco/Net/ServerSocket.h>

#include "uv.h"

class ProxyManager;
class WorkerManager;
class SessionInfo;
class Worker;
struct ProxyInfo;

class ProxyNode
{
public:
    enum ProxyNodeLifeCycle
    {
        LIFE_CREATED,
        LIFE_RUNNING,
        LIFE_STOP,
        LIFE_WAIT_CLOSE,
        LIFE_CLOSED,
    };
    enum ProxyType
    {
        TCP_KCP_UDP,
        TCP_TCP,
        UDP_KCP_UDP,
        UDP_UDP,

        PROXYTYPE_COUNT
    };
    static const char* m_proxy_type_str[PROXYTYPE_COUNT];

public:
    ProxyNode(ProxyManager* proxy_manager);
    ~ProxyNode();

    int32_t Init(ProxyInfo* proxy_info);

    bool        AddSessionByAddrStr(const std::string& connected_addr_str, SessionInfo* session_info);
    int32_t     RemoveSessionByAddrStr(const std::string& connected_addr_str);
    std::string GetSessionIdByAddrStr(const std::string& connected_addr_str);
    int32_t     StopProxy();

    ProxyManager* GetProxyManager() { return m_proxy_manager; }

    Worker* GetHoleWorker() { return m_hole_worker; }
    bool    SetHoleWorker(Worker* hole_worker);

    Worker* GetListenWorker() { return m_listen_worker; }
    bool    SetListenWorker(Worker* listen_worker);

    int32_t GetSessionSize()
    {
        if (m_proxy_type == UDP_UDP) {
            return GetProxyNodeLifeCycle() == LIFE_RUNNING ? 1 : 0;
        }
        std::lock_guard<std::mutex> lock(m_sessions_mutex);
        return m_sessions.size();
    }
    const Poco::Net::SocketAddress& GetProxyNodeAddr() { return m_proxy_node_addr; }
    const Poco::Net::SocketAddress& GetRemoteProxyAddr() { return m_remote_proxy_addr; }

    int32_t GetReliableType() const { return m_reliable_type; }
    bool    SetReliableType(int32_t reliable_type);
    Worker* GetReliableSignalWorker() const { return m_reliable_signal_worker; }
    bool    SetReliableSignalWorker(Worker* reliable_signal_worker);
    int32_t GetEncryptType() const { return m_encrypt_type; }
    void    SetEncryptType(int32_t encrypt_type) { m_encrypt_type = encrypt_type; }

    bool GetIsProducer() const { return m_is_producer; }

    const ProxyType& GetProxyType() const { return m_proxy_type; }
    std::string      GetProxyUid() const { return m_proxy_uid; }
    int32_t          AddWaitCloseSession(SessionInfo* session_info);

    void OnDeleteSessionInfoAsyncEvent(uv_loop_t* loop, void* _session_info) const;

    WorkerManager* GetNextWorkerManager();
    SessionInfo*   CreateTcp2Kcp2UdpProxyForProducer(Worker* first_front_worker);
    SessionInfo*   CreateTcp2Kcp2UdpProxyForConsumer(Worker* first_back_worker);

    void ReportFormalWorkerClosed(Worker* worker);

    bool               GetListenIpv4() const { return m_listen_ipv4; }
    bool               GetListenIpv6() const { return m_listen_ipv6; }
    ProxyNodeLifeCycle GetProxyNodeLifeCycle();

    std::string ToString();

private:
    struct UdpChannel;
    std::unique_ptr<UdpChannel> m_udp_channel;
    int32_t InitDirectUdp(ProxyInfo& info);
    void    CloseDirectUdp();

    void    InitProxyType();
    int32_t InitAsProducer(ProxyInfo* proxy_info);
    int32_t InitAsConsumer(ProxyInfo* proxy_info);

protected:
    bool      m_is_producer = false;
    ProxyType m_proxy_type  = PROXYTYPE_COUNT;
    // ProxyManagerUvAsyncEventInfo                  m_async_event_infos[ProxyManager::EventType::EVENT_TYPE_COUNT];
    ProxyManager*                                 m_proxy_manager         = nullptr;
    ProxyNodeLifeCycle                            m_proxy_node_life_cycle = LIFE_CREATED;
    std::mutex                                    m_life_cycle_mutex;
    std::queue<Worker*>                           m_wait_delete_formal_workers;
    std::string                                   m_proxy_uid;
    Poco::Net::SocketAddress                      m_proxy_node_addr; // producer:need connect addr, consumer:listen addr
    Poco::Net::SocketAddress                      m_remote_proxy_addr;
    Poco::Net::SocketImpl::Type                   m_hole_socket_type = Poco::Net::SocketImpl::SOCKET_TYPE_DATAGRAM;
    Poco::Net::SocketAddress                      m_local_hole_addr;
    Poco::Net::SocketAddress                      m_remote_hole_addr;
    Worker*                                       m_hole_worker   = nullptr;
    Worker*                                       m_listen_worker = nullptr;
    std::unordered_map<std::string, SessionInfo*> m_sessions;
    std::mutex                                    m_sessions_mutex;
    std::queue<SessionInfo*>                      m_wait_close_sessions;
    std::mutex                                    m_wait_close_sessions_mutex;
    int32_t                                       m_reliable_type          = -1;
    Worker*                                       m_reliable_signal_worker = nullptr;
    int64_t                                       m_proxy_create_time      = 0;
    std::unordered_map<std::string, std::string>  m_connected_addr_str_session_id;
    std::mutex                                    m_connected_addr_str_session_id_mutex;
    int32_t                                       m_encrypt_type = -1;
    std::string                                   m_cryptor_seed_my;
    std::string                                   m_cryptor_seed_peer;
    bool                                          m_listen_ipv4 = false;
    bool                                          m_listen_ipv6 = false;
};

// Application payloads successfully sent by the direct UDP channel. TX goes
// to the tunnel and RX goes to the local application, regardless of role.
struct UdpTrafficStats
{
    std::atomic<uint64_t> tx_bytes{0};
    std::atomic<uint64_t> rx_bytes{0};
    std::atomic<uint64_t> tx_packets{0};
    std::atomic<uint64_t> rx_packets{0};
};

struct ProxyInfo
{
    ProxyNode::ProxyType proxy_type;
    Poco::Net::Socket*   hole_socket = nullptr;
    std::string          local_hole_addr_str;
    std::string          remote_hole_addr_str;
    std::string          proxy_local_ip;
    uint16_t             proxy_local_port = 0;
    std::string          remote_proxy_ip;
    uint16_t             remote_proxy_port = 0;
    int32_t              encrypt_type      = -1;
    int32_t              reliable_type     = 0; // TODO:laster change
    std::string          cryptor_seed_my;
    std::string          cryptor_seed_peer;
    // Local runtime state only. These fields are never part of the pairing string.
    std::shared_ptr<UdpTrafficStats> udp_stats;
    int32_t              udp_client_idle_ms = 60000;
    std::string          udp_handshake;
    bool                 is_producer;
    bool                 listen_ipv4 = true;
    bool                 listen_ipv6 = true;
    ProxyInfo(ProxyNode::ProxyType _proxy_type, bool _is_producer, Poco::Net::Socket* _hole_socket) :
      proxy_type(_proxy_type), is_producer(_is_producer), hole_socket(_hole_socket)
    {}

    std::string ToString() const;
    std::string IsPair(const ProxyInfo& remote_proxy_info) const;

    static std::string Encode(const ProxyInfo& _proxy_info);
    static ProxyInfo   Decode(const std::string& _proxy_info_str);
};

#endif // __PROXY_NODE_H__