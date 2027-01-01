#ifndef __TCP_WORKER_H__
#define __TCP_WORKER_H__

#include <unordered_set>

#include <Poco/Net/ServerSocket.h>

#include "session_info.h"
#include "worker.h"

class TcpWorker: public Worker
{
public:
    TcpWorker(uv_tcp_t* uv_handle);
    TcpWorker(uv_tcp_t* uv_handle, const Poco::Net::SocketAddress& peer_addr);
    ~TcpWorker();

    int32_t Init(WorkerManager* manager, SessionInfo* session_info) override;

    int32_t OnRead(MsgInfo* msg_info) override;
    int32_t OnWrite(MsgInfo* msg_info) override;
    void    OnTaskWrite() override;
    int32_t OnUvHandleClose(uv_handle_t* handle) override;

    virtual void OnUpdateReadEvent(uv_loop_t* loop, bool add_read) override;

    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) override;
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) override;

    virtual void    CloseForActive(uv_loop_t* loop) override;
    virtual void    CloseForPassive(uv_loop_t* loop) override;
    virtual int64_t CloseNow(uv_loop_t* loop) override;

    virtual void FrontCanWriteCallback(bool can_write) override;
    virtual void BackCanWriteCallback(bool can_write);

    virtual void OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd) override;
    virtual void OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr) override;

    int32_t ReleaseuvHandle();

    static void ConnectEventCb(uv_connect_t* req, int status)
    {
        TcpWorker* tcp_worker = (TcpWorker*)req->data;
        tcp_worker->OnConnect(req, status);
    };

private:
    virtual void OnTime(uv_timer_t* handle, int64_t now_time) override;
    int32_t      ConsumeWaitOutputFront();
    void         OnConnect(uv_connect_t* req, int status);
    virtual void ToCloseUv() override;

private:
    bool                         m_is_first_msg = true;
    std::unordered_set<MsgInfo*> m_wait_wite_cb_msg_infos;
    std::mutex                   m_wait_wite_cb_msg_infos_mutex;
};

#endif // __TCP_WORKER_H__
