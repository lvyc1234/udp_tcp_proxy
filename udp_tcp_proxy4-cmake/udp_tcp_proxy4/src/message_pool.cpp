
#include "Poco/Bugcheck.h"

#include "logger.h"
#include "message_pool.h"
#include "worker.h"

MsgInfo::MsgInfo(void* _owner, int32_t _buff_size) :
  owner(_owner), buffer(new char[_buff_size]), buffer_size(0), max_size(_buff_size)
{
    Worker* worker = (Worker*)owner;
    // LOG_LYC_INFO("new MsgInfo "
    //              << ", owner:" << owner << ", worker_name:" << worker->GetName() << ",1 this:" << this);
}

MsgInfo::MsgInfo(void* _owner, char* _buffer, int32_t _buff_size, int32_t _max_size) :
  owner(_owner), buffer(_buffer), buffer_size(_buff_size), max_size(_max_size)
{
    Worker* worker = (Worker*)owner;
    // LOG_LYC_INFO("new MsgInfo "
    //              << ", owner:" << owner << ", worker_name:" << worker->GetName() << ",2 this:" << this);
}

MsgInfo::~MsgInfo()
{
    Worker* worker = (Worker*)owner;
    // LOG_LYC_INFO("delete MsgInfo "
    //              << ", owner:" << owner << ", worker_name:" << worker->GetName() << ", this:" << this);
}

void MsgInfo::ClearAll()
{
    buffer       = nullptr;
    buffer_size  = 0;
    max_size     = 0;
    message_pool = nullptr;
    user_data    = nullptr;
    // owner        = nullptr;
    status = 0;
}

void MsgInfo::ClearBuffer()
{
    buffer      = nullptr;
    buffer_size = 0;
    max_size    = 0;
    status      = 0;
}

int32_t MsgInfo::CanWriteByte() const
{
    int32_t can_write = max_size - buffer_size;
    return can_write > 0 ? can_write : 0;
}

MessagePool::MessagePool(void* owner, int32_t queue_size) :
  m_owner(owner), m_queue_size(queue_size), m_default_buffer_size(2048)
{}

MessagePool::MessagePool(void* owner, int32_t queue_size, int32_t buffer_size) :
  m_owner(owner), m_queue_size(queue_size), m_default_buffer_size(buffer_size)
{}

MessagePool::~MessagePool()
{
    MsgInfo*                    msg_info = nullptr;
    std::lock_guard<std::mutex> lock(m_msg_mutex);
    while (m_msg.empty() == false) {
        msg_info = m_msg.front();
        m_msg.pop();
        delete[] msg_info->buffer;
        delete msg_info;
    }
    msg_info = nullptr;

    std::lock_guard<std::mutex> lock_empty_msg(m_empty_msg_mutex);
    for (auto it = m_empty_msg_buffer_set.begin(); it != m_empty_msg_buffer_set.end(); ++it) {
        delete[] *it;
    }

    while (!m_empty_msg.empty()) {
        msg_info = m_empty_msg.front();
        m_empty_msg.pop();
        poco_assert(msg_info->buffer == nullptr);
        delete msg_info;
    }
}

MsgInfo* MessagePool::GetMsg()
{
    MsgInfo*                    msg_info = nullptr;
    std::lock_guard<std::mutex> lock(m_msg_mutex);
    if (m_msg.empty()) {
        msg_info               = new MsgInfo(m_owner, m_default_buffer_size);
        msg_info->message_pool = this;
    } else {
        msg_info = m_msg.front();
        m_msg.pop();
        msg_info->max_size = m_default_buffer_size;
        msg_info->owner    = m_owner;
    }

    return msg_info;
}

MsgInfo* MessagePool::GetEmptyMsg()
{
    MsgInfo* msg_info = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_empty_msg_mutex);
        if (!m_empty_msg.empty()) {

            msg_info = m_empty_msg.front();
            m_empty_msg.pop();
        }
    }
    if (msg_info == nullptr) {
        msg_info = new MsgInfo(m_owner, nullptr, 0, 0);
    }
    return msg_info;
}

MsgInfo* MessagePool::GetEmptyMsg(char* buffer, int32_t buffer_size, bool need_erase)
{
    MsgInfo* msg_info = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_empty_msg_mutex);
        if (!m_empty_msg.empty()) {

            msg_info = m_empty_msg.front();
            m_empty_msg.pop();
        }
        if (need_erase) {
            m_empty_msg_buffer_set.erase(buffer);
        }
    }
    if (msg_info == nullptr) {
        msg_info = new MsgInfo(m_owner, nullptr, 0, 0);
    }
    msg_info->buffer      = buffer;
    msg_info->buffer_size = buffer_size;
    return msg_info;
}

char* MessagePool::CreateBuffer(int32_t buffer_size)
{
    char* buf = nullptr;
    if (buffer_size > m_default_buffer_size) {
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(m_empty_msg_mutex);
        if (m_empty_msg.size() < m_queue_size) {
            MsgInfo* msg_info = GetMsg();
            buf               = msg_info->buffer;
            msg_info->ClearAll();
            if (m_empty_msg.size() < m_queue_size) {
                m_empty_msg.push(msg_info);
            } else {
                delete msg_info;
                msg_info = nullptr;
            }
        } else {
            buf = new char[m_default_buffer_size];
        }
        m_empty_msg_buffer_set.insert(buf);
    }
    return buf;
}

bool MessagePool::ReleaseBuffer(char* buffer, int32_t buffer_size)
{
    MsgInfo* msg_info = nullptr;
    if (buffer_size > m_default_buffer_size) {
        poco_assert(false);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_empty_msg_mutex);
        if (m_empty_msg.empty()) {
            delete[] buffer;
        } else {
            msg_info = m_empty_msg.front();
            m_empty_msg.pop();
        }
        if (msg_info) {
            msg_info->buffer       = buffer;
            msg_info->buffer_size  = buffer_size;
            msg_info->max_size     = m_default_buffer_size;
            msg_info->message_pool = this;
            msg_info->status       = 0;
            ReleaseMsg(msg_info);
        }
        m_empty_msg_buffer_set.erase(buffer);
    }
    return true;
}

void MessagePool::ReleaseEmptyMsg(MsgInfo* msg_info)
{
    poco_assert(msg_info->buffer == nullptr);
    std::lock_guard<std::mutex> lock(m_empty_msg_mutex);
    if (m_empty_msg.size() < m_queue_size) {
        m_empty_msg.push(msg_info);
    } else {
        delete msg_info;
    }
}

void MessagePool::ReleaseMsg(MsgInfo* msg_info)
{
    std::queue<MsgInfo*>& m_msg        = msg_info->message_pool->GetMsgQueue();
    std::mutex&           m_msg_mutex  = msg_info->message_pool->GetMsgMutex();
    int32_t               m_queue_size = msg_info->message_pool->GetQueueSize();

    std::lock_guard<std::mutex> lock(m_msg_mutex);
    if (m_msg.size() < m_queue_size) {
        msg_info->buffer_size = 0;
        msg_info->user_data   = nullptr;
        // msg_info->owner       = nullptr;
        msg_info->status = 0;
        m_msg.push(msg_info);
    } else {
        delete[] msg_info->buffer;
        delete msg_info;
    }
}
