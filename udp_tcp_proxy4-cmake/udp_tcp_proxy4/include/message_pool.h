#ifndef __MESSAGE_POOL_H__
#define __MESSAGE_POOL_H__

#include <mutex>
#include <queue>
#include <unordered_set>
#include <stdint.h>

class MessagePool;

struct MsgInfo
{
    char*                  buffer        = nullptr;
    int32_t                buffer_size   = 0;
    int32_t                max_size      = 0;
    MessagePool*           message_pool  = nullptr;
    void*                  user_data     = nullptr;
    void*                  owner         = nullptr;
    int32_t                status        = 0;
    int32_t                events        = 0;
    const struct sockaddr* addr          = nullptr;
    void*                  uv_bufs       = nullptr;
    uint32_t               uv_bufs_count = 0;
    MsgInfo(void* _owner, int32_t _buff_size);
    MsgInfo(void* _owner, char* _buffer, int32_t _buff_size, int32_t _max_size);
    ~MsgInfo();
    void    ClearAll();
    void    ClearBuffer();
    int32_t CanWriteByte() const;
};

class MessagePool
{
public:
    MessagePool(void* owner, int32_t queue_size);
    MessagePool(void* owner, int32_t queue_size, int32_t buffer_size);
    ~MessagePool();

    std::queue<MsgInfo*>& GetMsgQueue() { return m_msg; }
    std::mutex&           GetMsgMutex() { return m_msg_mutex; }
    int32_t               GetQueueSize() const { return m_queue_size; };
    int32_t               GetDefaultBufferSize() const { return m_default_buffer_size; };
    MsgInfo*              GetMsg();
    MsgInfo*              GetEmptyMsg();
    MsgInfo*              GetEmptyMsg(char* buffer, int32_t buffer_size, bool need_erase);
    char*                 CreateBuffer(int32_t buffer_size);
    bool                  ReleaseBuffer(char* buffer, int32_t buffer_size);
    void                  ReleaseEmptyMsg(MsgInfo* msg_info);

    static void ReleaseMsg(MsgInfo* msg_info);

private:
    void*                     m_owner = nullptr;
    std::queue<MsgInfo*>      m_msg;
    std::mutex                m_msg_mutex;
    std::unordered_set<char*> m_empty_msg_buffer_set;
    std::queue<MsgInfo*>      m_empty_msg;
    std::mutex                m_empty_msg_mutex;
    int32_t                   m_queue_size = 0;
    const int32_t             m_default_buffer_size;
};

#endif // !__MESSAGE_POOL_H__
