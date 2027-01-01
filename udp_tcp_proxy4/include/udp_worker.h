#ifndef __UDP_WORKER_H__
#define __UDP_WORKER_H__

#include <Poco/Net/DatagramSocket.h>

#include "session_info.h"
#include "worker.h"

class UdpWorker: public Worker
{
public:
    UdpWorker(uv_udp_t* uv_handle, const Poco::Net::SocketAddress& peer_address);
    ~UdpWorker();

    int32_t Init(WorkerManager* worker_manager, SessionInfo* session_info) override;
    int32_t OnRead(MsgInfo* msg_info) override;
    int32_t OnWrite(MsgInfo* msg_info) override;
    void    OnTaskWrite() override;

    int32_t OnUvHandleClose(uv_handle_t* handle) override;

    virtual void    CloseForActive(uv_loop_t* loop) override { CloseNow(loop); };
    virtual void    CloseForPassive(uv_loop_t* loop) override { CloseNow(loop); };
    virtual int64_t CloseNow(uv_loop_t* loop) override;

    virtual void OnUpdateReadEvent(uv_loop_t* loop, bool add_read) override;
    virtual void OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd) override;
    virtual void OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr) override;

    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) override;
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) override;

    void SetIsFront(bool is_front) { m_is_front = is_front; }
    bool GetIsFront() const { return m_is_front; }

    void SetListenAddress(const Poco::Net::SocketAddress& address)
    {
        m_listen_address     = address;
        m_listen_address_str = address.toString();
    }

private:
    virtual int32_t OnReadAsFront(MsgInfo* msg_info);
    virtual int32_t OnReadAsBack(MsgInfo* msg_info);
    virtual int32_t OnWriteAsFront(MsgInfo* msg_info);
    virtual int32_t OnWriteAsBack(MsgInfo* msg_info);
    virtual void    OnTime(uv_timer_t* handle, int64_t now_time) override;
    virtual void    ToCloseUv() override;

protected:
    Poco::Net::SocketAddress m_listen_address;
    std::string              m_listen_address_str;
    Poco::Net::SocketAddress m_peer_address;
    std::string              m_peer_address_str;
    uint32_t                 m_next_send_time = 0;

private:
    int32_t m_socket_buffer_size = MB * 2;
    bool    m_is_front           = true;
    bool    m_is_binded          = false;
    bool    m_is_connected       = false;
};

#endif // __UDP_WORKER_H__
