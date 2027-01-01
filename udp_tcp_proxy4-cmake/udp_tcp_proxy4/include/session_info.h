#ifndef __SESSION_INFO_H__
#define __SESSION_INFO_H__

#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <Poco/Net/DatagramSocket.h>
#include <Poco/Net/ServerSocket.h>

class ProxyNode;
class WorkerManager;
class Worker;

class SessionInfo
{
public:
    enum SessionLifeCycle
    {
        LIFE_CREATED,
        LIFE_RUNNING,
        LIFE_WAIT_CLOSE,
        LIFE_CLOSED,
    };
    enum SessionCloseType
    {
        NO_CLOSE      = 0,
        ACTIVE_CLOSE  = 1,
        PASSIVE_CLOSE = 2,
        NOW_CLOSE     = 3,
        CLOSED        = 4,

        SESSION_CLOSE_TYPE_COUNT
    };
    static const char* m_session_close_type_str[SESSION_CLOSE_TYPE_COUNT];

public:
    // SessionInfo(ProxyNode* _proxy_node, const std::string& _session_uid);
    SessionInfo(ProxyNode* _proxy_node, const std::string& _session_uid, Worker* _first_back_worker,
                Worker* _first_front_worker);

    void               AddWorker(Worker* worker, WorkerManager* worker_manager);
    const std::string& GetSessionUid() const { return m_session_uid; }

    int64_t          GetSessionBytes() const { return m_session_bytes; }
    SessionLifeCycle GetSessionLifeCycle() const { return m_session_life_cycle; }
    SessionCloseType GetSessionCloseType() const { return m_close_type; }

    ProxyNode* GetProxyNode() const { return m_proxy_node; }
    void       SetProxyNode(ProxyNode* proxy_node);

    bool GetIsProducer() const;

    const Poco::Net::SocketAddress& GetFrontWorkerDiffAddr() const { return m_front_worker_diff_addr; }
    void SetFrontWorkerDiffAddr(const Poco::Net::SocketAddress& addr) { m_front_worker_diff_addr = addr; }

    void    ReportWorkerClosed(Worker* worker);
    int32_t ReportSessionNeedClose(Worker* worker, int64_t bytes, bool is_active);
    void    ReleaseWorker();

    Worker* GetFirstBackWorker() const { return m_first_back_worker; }
    Worker* GetFirstFrontWorker() const { return m_first_front_worker; }
    void    SetEncryptWorker(Worker* worker);
    Worker* GetEncryptWorker() const { return m_encrypt_worker; }

    static std::string GetSessionCloseTypeStr(SessionCloseType type)
    {
        if (type < NO_CLOSE || type >= SESSION_CLOSE_TYPE_COUNT) {
            return "UNKOWN-" + std::to_string(type);
        }
        return m_session_close_type_str[type];
    }

private:
    void CloseNotifyWorker(bool is_active);
    void NotifyWorkerActiveClose();
    void NotifyWorkerPassiveClose();
    void NotifyWorkerNowClose();

public:
    Worker* m_first_back_worker    = nullptr;
    Worker* m_first_front_worker   = nullptr;
    Worker* m_reliable_back_worker = nullptr;
    Worker* m_encrypt_worker       = nullptr;

private:
    ProxyNode*  m_proxy_node = nullptr;
    std::string m_session_uid;
    int64_t     m_session_create_time = 0;

    std::unordered_map<Worker*, WorkerManager*> m_workers;
    std::mutex                                  m_workers_mutex;
    std::unordered_map<Worker*, WorkerManager*> m_closed_workers;
    std::mutex                                  m_closed_workers_mutex;
    std::unordered_set<Worker*>                 m_wait_release_workers;
    std::mutex                                  m_wait_release_workers_mutex;

    Poco::Net::SocketAddress m_front_worker_diff_addr;
    int64_t                  m_session_bytes       = 0;
    SessionLifeCycle         m_session_life_cycle  = LIFE_CREATED;
    int32_t                  m_session_close_count = 0;
    SessionCloseType         m_close_type          = NO_CLOSE;
    int64_t                  m_begin_close_time    = 0;
    std::mutex               m_session_life_cycle_mutex;
    bool                     m_notify_close_now = false;

    /// <summary>
    /// session_bytes不论是生产者还是消费者，总是等于主动关闭的那一方的内部可靠传输worker发送了的字节数
    /// 发起关闭后，尾节点立刻不需要收数据，将当前已接收的缓存投递给它的头节点后就不需要发数据了，就可以断开首尾worker的link状态了
    /// 被动关闭方收到关闭通知后，可以立刻让最后一个内部可靠传输后方的所有尾节点无需再向首部传递数据了，但是首部可以向尾部传输
    /// 确保尾部传输已经接收到了关闭通知中携带的字节数以后，就可以停止所有worker的工作后，释放所有worker、发送关闭ACK响应了
    /// (若被动关闭方收到关闭通知时已经发起过了关闭，可以立刻停止所有worker的工作后，释放所有worker。无需发送关闭ACK响应)
    /// 主动发起关闭方，在收到关闭ACK响应后，可以停止所有worker的工作后，释放所有worker
    /// </summary>
};

#endif // __SESSION_INFO_H__
