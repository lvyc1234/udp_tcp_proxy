#ifndef __KCP_SIGNAL_WORKER_H__
#define __KCP_SIGNAL_WORKER_H__

#include <cstdint>
#include <mutex>
#include <queue>
#include <unordered_map>

#include "kcp_signal_protocol.h"
#include "kcp_worker.h"
#include "session_info.h"

class ProxyManager;
struct ProxyNode;
struct KcpSignalCmd;

class KcpSignalWorker: public KcpWorker
{
public:
    KcpSignalWorker(ProxyNode* proxy_node);
    ~KcpSignalWorker();

    int32_t Init(WorkerManager* worker_manager, SessionInfo* session_info = nullptr) override;

    // Í¨¹ý Worker ¼Ì³Ð
    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) override;
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) override;

    virtual void    CloseForActive(uv_loop_t* loop) override { CloseNow(loop); };
    virtual void    CloseForPassive(uv_loop_t* loop) override { CloseNow(loop); };
    virtual int64_t CloseNow(uv_loop_t* loop) override;

    virtual int32_t BackWillClose(Worker* worker, int8_t close_type) override;

    virtual int32_t OutputDataToBack(const uint8_t* buf, int32_t len);

    virtual void UvHandleInitFinishFromBack(Worker* back_worker, Worker* init_finish_worker);

    KcpWorker* AddWaitConvKcpWorker(KcpWorker* kcp_worker);

    int32_t HandleSignalCmd(const uint8_t* buffer, const int32_t& len);

    int32_t SendHeartbeat();
    int32_t SendCreate(KcpWorker* kcp_worker, SessionInfo* session_info);
    int32_t SendCreateAck(KcpSignalCmd& cmd);
    int32_t SendClose(KcpWorker* kcp_worker, SessionInfo* session_info);
    int32_t SendCloseAck(KcpWorker* kcp_worker);

private:
    virtual void OnTime(uv_timer_t* handle, int64_t now_time) override;
    virtual void ToCloseUv() override;
    uint32_t     GetNextConvIndex() { return m_conv_index++; };
    int32_t      AddKcpWorker(uint32_t conv, KcpWorker* kcp_worker);
    KcpWorker*   GetKcpWorker(uint32_t conv);
    int32_t      RemoveKcpWorker(uint32_t conv, bool need_add_wait = false);
    int32_t      HandleSignalHeartbeat(KcpSignalCmd& cmd);
    int32_t      HandleSignalCreate(KcpSignalCmd& cmd);
    int32_t      HandleSignalCreateAck(KcpSignalCmd& cmd);
    int32_t      HandleSignalClose(KcpSignalCmd& cmd);
    int32_t      HandleSignalCloseAck(KcpSignalCmd& cmd);
    int32_t      RemoveWaitCloseKcpWorker(KcpWorker* kcp_worker);
    KcpWorker*   GetWaitCloseKcpWorker(uint32_t conv);
    KcpWorker*   GetFirstWaitCloseKcpWorker(int64_t& close_time);

private:
    KcpSignalCmd                             m_kcp_signal_cmd;
    uint8_t                                  m_max_heartbeat_timeout = 3;
    uint8_t                                  m_heartbeat_timeout     = 3;
    std::unordered_map<uint32_t, KcpWorker*> m_covn_kcp_workers;
    std::mutex                               m_covn_kcp_workers_mutex;
    std::map<int64_t, KcpWorker*>            m_wait_close_time_kcp_workers; // key:time; value:kcp_worker
    std::unordered_map<uint32_t, int64_t>    m_wait_close_kcp_worker_time;  // key:conv; value:time
    std::mutex                               m_wait_close_time_kcp_workers_mutex;
    std::map<int64_t, uint32_t>              m_closed_time_kcp_workers; // key:time; value:conv
    std::unordered_map<uint32_t, int64_t>    m_closed_kcp_worker_time;  // key:conv; value:time
    std::mutex                               m_closed_time_kcp_workers_mutex;
    std::queue<KcpWorker*>                   m_wait_conv_kcp_workers;
    std::mutex                               m_wait_conv_kcp_workers_mutex;
    uint32_t                                 m_conv_index = 0;
};

#endif // __KCP_SIGNAL_WORKER_H__
