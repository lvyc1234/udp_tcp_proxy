#ifndef __PROXY_MANAGER_H__
#define __PROXY_MANAGER_H__

#include <cstdint>
#include <map>
#include <mutex>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "Poco/Net/DatagramSocket.h"
#include "Poco/Net/ServerSocket.h"
#include "Poco/Net/StreamSocket.h"

#include "async_set_handle.h"
#include "proxy_node.h"
#include "timer_uv.h"

#define KB (1024)
#define MB (1024 * KB)
#define GB (1024 * MB)

class SessionInfo;
class WorkerManager;
class Worker;
struct ProxyManagerUvAsyncEventInfo;

class ProxyManager: public AsyncSetHandle<ProxyManagerUvAsyncEventInfo>, public TimerUv
{
public:
    enum EventType
    {
        NONE                = 0,
        DELETE_SESSION_INFO = 1,

        EVENT_TYPE_COUNT
    };

    enum ReliableType
    {
        NOT_RELIABLE = 0,
        KCP          = 1
    };
    enum EncryptType
    {
        NOT_ENCRYPT = 0,
        AES128      = 1
    };

public:
    ProxyManager();
    ~ProxyManager();

    int32_t Init(int32_t thread_index = -1);
    int32_t Init(std::vector<int32_t> thread_index_vec);
    int32_t AddAsyncWorkerManager(int32_t thread_index = -1);

    ProxyNode* AddProxyNode(ProxyInfo* proxy_info);
    void       DeleteSessionInfo(ProxyNode* proxy_node, SessionInfo* session_info);
    void       RemoveProxyNode(ProxyNode* proxy_node);

    // template <typename HoleInfoType> HoleInfoType* GetHoleInfo(Poco::Net::Socket* hole_socket,
    //                                                            std::string        local_hole_addr_str,
    //                                                            std::string        remote_hole_addr_str);
    // int32_t                                        RemoveHoleInfo(Poco::Net::Socket* hole_socket);
    // int32_t    AddTcpProxyForProducer(const std::string& local_target_ip, uint16_t local_target_port);
    // int32_t    AddTcpProxyForConsumer(const std::string& proxy_listen_ip, uint16_t proxy_listen_port,
    //                                   int32_t reliable_type);
    // int32_t    LisentTcp2Kcp2UdpProxyForProducer(UdpHoleInfo* hole_info, const std::string& local_target_ip,
    //                                              uint16_t local_target_port);
    // ProxyNode* GetTcpProxyForProducer(const std::string& local_target_addr_str);
    // ProxyNode* GetTcpProxyForConsumer(const std::string& proxy_listen_addr_str);
    // int32_t    RemoveTcpProxyForProducer(const std::string& local_target_addr_str);
    // int32_t    RemoveTcpProxyForConsumer(const std::string& proxy_listen_addr_str);
    // int32_t    AddWorkerManager(int32_t count);

    //// int32_t CreateTcp2Kcp2UdpProxyForConsumer(Poco::Net::DatagramSocket* hole_socket, const std::string&
    //// local_hole_addr_str,
    ////                                      const std::string& remote_hole_addr_str, const std::string&
    /// proxy_local_ip, /                                      uint16_t proxy_local_port);
    // int32_t      CreateTcp2Kcp2UdpProxyForConsumer(ConsumerProxyInfo* consumer_proxy_info);

    // Poco::Net::StreamSocket* CreateTcpSocket(Poco::Net::SocketAddress& addr);
    // Poco::Net::StreamSocket* CreateTcpSocket(std::string connect_ip, uint16_t connect_port);

    // void SetThreadRange(uint32_t begin_index, uint32_t end_index);

    WorkerManager* GetNextWorkerManager();
    // int32_t        GetDefaultSendBufferSize() { return m_default_send_buffer_size; };
    // int32_t        GetDefaultRecvBufferSize() { return m_default_recv_buffer_size; };

    std::string GenerateSessionUid();

private:
    void         Start();
    void         OnAsync(uv_async_t* handle);
    void         Loop();
    ProxyNode*   AddProxyForProducer(ProxyInfo* producer_proxy_info);
    ProxyNode*   AddProxyForConsumer(ProxyInfo* consumer_proxy_info);
    virtual void OnTime(uv_timer_t* handle, int64_t now_time) override;

private:
    bool        m_uv_loop_running = false;
    uv_loop_t   m_uv_loop;
    std::thread m_thread;
    std::unordered_map<std::string, ProxyNode*>
               m_producer_proxys[ProxyNode::PROXYTYPE_COUNT]; // key: proxy_local_addr_str
    std::mutex m_producer_proxys_mutex[ProxyNode::PROXYTYPE_COUNT];
    std::unordered_map<std::string, ProxyNode*>
               m_consumer_proxys[ProxyNode::PROXYTYPE_COUNT]; // key: proxy_listen_addr_str
    std::mutex m_consumer_proxys_mutex[ProxyNode::PROXYTYPE_COUNT];
    std::map<int32_t, std::set<WorkerManager>> m_thread_worker_managers;
    std::queue<WorkerManager*>                 m_worker_managers;
    std::mutex                                 m_worker_managers_mutex;
    int32_t                                    m_next_manager_index    = -1;
    int32_t                                    m_thread_begin_index    = -1;
    int32_t                                    m_thread_end_index      = -1;
    uint32_t                                   m_max_thread_count      = 0;
    uint32_t                                   m_next_io_manager_index = 0;
    std::mutex                                 m_next_io_manager_index_mutex;
    int32_t                                    m_default_send_buffer_size = KB * 256;
    int32_t                                    m_default_recv_buffer_size = KB * 256;
    uint64_t                                   m_next_session_id_index    = 1;
    std::mutex                                 m_next_session_id_index_mutex;
    std::map<int64_t, ProxyNode*>              m_wait_delete_proxy_nodes;
    std::mutex                                 m_wait_delete_proxy_nodes_mutex;
};

struct ProxyManagerUvAsyncEventInfo
{
    ProxyManager::EventType type       = ProxyManager::NONE;
    ProxyNode*              proxy_node = nullptr;
    void*                   data       = nullptr;
};

#endif // !__PROXY_MANAGER_H__
