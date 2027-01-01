#ifndef __KCP_WORKER_H__
#define __KCP_WORKER_H__

#include "Poco/Net/SocketStream.h"
#include "Poco/Net/StreamSocket.h"

#include "worker.h"
extern "C" {
#include "ikcp.h"
}

constexpr uint8_t KCP_HEAD_LEN = 24;

class KcpWorker: public Worker
{
public:
    KcpWorker();
    ~KcpWorker();

    int32_t Init(WorkerManager* worker_manager, SessionInfo* session_info) override;
    int32_t InitKcp(uint32_t conv);
    int32_t OnRead(MsgInfo* msg_info) override { return -1; };
    int32_t OnWrite(MsgInfo* msg_info) override { return -1; };
    void    OnTaskRead() override;
    void    OnTaskWrite() override;

    virtual void AddReadTask() override;
    virtual void AddWriteTask() override;

    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) override;
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) override;

    virtual void    CloseForActive(uv_loop_t* loop) override;
    virtual void    CloseForPassive(uv_loop_t* loop) override;
    virtual int64_t CloseNow(uv_loop_t* loop) override;

    virtual int32_t GetMaxInputDataFromBack()
    {
        if (m_kcp == nullptr) {
            return 0;
        }
        return (128 - 1) * m_kcp->mss + 1;
    }

    virtual void    FirstMsgSend();
    virtual int32_t FirstMsgRecv(const uint8_t* buffer, const int32_t& len);
    int32_t         SendKcp(const uint8_t* buffer, const int32_t& len, bool need_flush = false);
    virtual int32_t RecvKcp(int64_t now_time);
    int32_t         KcpUpdate(int64_t now_time);

    int32_t      KcpInput(const uint8_t* buffer, int32_t len);
    bool         SetAndGetNeedSendClose();
    virtual void StartTime() override;

    static int32_t     KcpOutput(const char* buf, int len, ikcpcb* kcp, void* user);
    static uint32_t    DecodeKcpConv(const uint8_t* buffer, const int& len);
    static int32_t     DecodeKcpFirstPackageLen(const uint8_t* buffer, const int& len);
    static std::string DecodeKcpMsg(const uint8_t* buffer, const int& len);

    uint32_t GetConv() const { return m_conv; }

protected:
    virtual void OnTime(uv_timer_t* handle, int64_t now_time) override;
    virtual void ToCloseUv() override;

protected:
    ikcpcb*     m_kcp = nullptr;
    std::mutex  m_kcp_mutex;
    std::string m_first_msg               = "first_kcp_msg";
    uint32_t    m_conv                    = 0;
    uint32_t    m_next_update_time        = 0;
    uint32_t    m_next_recv_time          = 0;
    uint32_t    m_last_close_time         = 0;
    bool        m_kcp_can_send            = false;
    bool        m_kcp_can_recv            = true;
    bool        m_is_handshaked           = false; // 是否握手成功
    int64_t     m_kcp_recv_package        = 0;     // kcp已完成可靠传输接收到的包数
    int64_t     m_kcp_recv_bytes          = 0;     // kcp已完成可靠传输接收到的字节数
    int64_t     m_kcp_send_package        = 0;     // kcp已入队的需发送包数
    int64_t     m_kcp_send_bytes          = 0;     // kcp已入队的需发送字节数
    int64_t     m_kcp_last_recv_package   = 0;
    int64_t     m_kcp_last_recv_bytes     = 0;
    int64_t     m_kcp_last_output_package = 0;
    int64_t     m_kcp_last_output_bytes   = 0;
    bool        m_notify_front            = false;
    bool        m_notify_back             = false;
    bool        m_send_close              = false;
    std::mutex  m_send_close_mutex;
    int64_t     m_last_kcp_recv_msg_time = 0;
    int64_t     m_last_kcp_send_msg_time = 0;

    int64_t    m_tremp_print_life_cycle_close_time = 0;
    int64_t    m_tremp_print_recv_time             = 0;
    int64_t    m_temp_get_release_count            = 0;
    std::mutex m_temp_get_release_count_mutex;
    int32_t    m_temp_flag = 0;
};

#endif // __KCP_WORKER_H__
