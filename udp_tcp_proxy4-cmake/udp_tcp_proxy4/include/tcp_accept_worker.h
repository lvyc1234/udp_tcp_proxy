#ifndef __TCP_ACCEPT_WORKER_H__
#define __TCP_ACCEPT_WORKER_H__

#include "worker.h"

class ProxyNode;
class ProxyManager;
class SessionInfo;

class TcpAcceptWorker: public Worker
{
public:
    TcpAcceptWorker(uv_tcp_t* uv_tcp_accept_handle, const Poco::Net::SocketAddress& lisent_addr);
    ~TcpAcceptWorker();

    int32_t Init(WorkerManager* manager, SessionInfo* session_info = nullptr) override;

    int32_t OnRead(MsgInfo* msg_info) override;
    int32_t OnWrite(MsgInfo* msg_info) override;

    int32_t OnUvHandleClose(uv_handle_t* handle) override;

    virtual int32_t OnPollEvent(MsgInfo* msg_info) override
    {
        uv_poll_t* handle = (uv_poll_t*)msg_info->user_data;
        poco_assert(handle != nullptr);
        if (handle == &m_poll) {
            msg_info->user_data = m_uv_handle;
        } else if (handle == &m_poll_ipv6) {
            msg_info->user_data = m_uv_handle_ipv6;
        } else {
            poco_assert(false);
        }
        return OnRead(msg_info);
    };

    virtual void OnUpdateReadEvent(uv_loop_t* loop, bool add_read) override;

    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len)
    {
        poco_assert(false);
        return -1;
    };
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len)
    {
        poco_assert(false);
        return -1;
    };

    virtual void    CloseForActive(uv_loop_t* loop) override { CloseNow(loop); };
    virtual void    CloseForPassive(uv_loop_t* loop) override { CloseNow(loop); };
    virtual int64_t CloseNow(uv_loop_t* loop) override;

private:
    virtual void ToCloseUv() override;

private:
    Poco::Net::SocketAddress m_lisent_addr;
    uv_os_fd_t               m_listen_fd;
    uv_poll_t                m_poll;
    bool                     m_is_listening   = false;
    bool                     m_can_accept     = false;
    uv_handle_t*             m_uv_handle_ipv6 = nullptr;
    uv_os_fd_t               m_listen_fd_ipv6;
    uv_poll_t                m_poll_ipv6;
};

#endif // __TCP_ACCEPT_WORKER_H__
