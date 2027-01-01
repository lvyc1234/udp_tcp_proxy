#include "crypto_worker.h"
#include "crypto_util.h"
#include "session_info.h"

#include <limits>

CryptoWorker::CryptoWorker() : Worker(nullptr) {}

int32_t CryptoWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    LOG_INFO("CryptoWorker::Init " << GetName() << " begin, this:" << this);
    SetName("CryptoWorker");
    if (!worker_manager || !session_info || Worker::Init(worker_manager, session_info) != 0) {
        LOG_ERROR("CryptoWorker::Init failed");
        return -1;
    }
    CryptoUtil::CryptoKeypair(m_public_key, m_secret_key);
    m_thread_index = worker_manager->GetThreadIndex();
    LOG_INFO("CryptoWorker::Init " << GetName() << " end, m_thread_index:" << m_thread_index << ", this:" << this);
    return 0;
}

bool CryptoWorker::SetPeerPublicKey(const std::string& peer_public_key)
{
    if (m_session_info == nullptr || !m_peer_public_key.empty()) {
        LOG_ERROR("CryptoWorker::SetPeerPublicKey invalid initialization state");
        return false;
    }
    std::string peer_key;
    if (!m_cryptor_seed_my.empty() && !m_cryptor_seed_peer.empty()) {
        std::string peer_secret_key;
        CryptoUtil::KeypairFromString(m_public_key, m_secret_key, m_cryptor_seed_my);
        CryptoUtil::KeypairFromString(peer_key, peer_secret_key, m_cryptor_seed_peer);
    } else {
        if (peer_public_key.size() != KEY_LEN) {
            LOG_ERROR("CryptoWorker::SetPeerPublicKey missing seeds or invalid public key length");
            return false;
        }
        peer_key = peer_public_key;
    }
    if (!CryptoUtil::DeriveSessionKey(m_decrypt_key, m_encrypt_key, m_public_key, m_secret_key, peer_key,
                                      !m_session_info->GetIsProducer())) {
        LOG_ERROR("CryptoWorker::SetPeerPublicKey failed to initialize session keys");
        return false;
    }
    m_peer_public_key.swap(peer_key);
    return true;
}

bool CryptoWorker::CanWrite(Worker* worker)
{
    if (m_peer_public_key.empty()) {
        return false;
    }
    Worker* front = GetFront();
    Worker* back  = GetBack();
    if (front == nullptr || back == nullptr) {
        LOG_ERROR("CryptoWorker::CanWrite fail have nullptr link"
                  << ", front:" << front << ", back:" << back << ", worker:" << worker << ", this:" << this);
        return false;
    }
    if (worker == front) {
        return back->CanWrite(this);
    } else if (worker == back) {
        return front->CanWrite(this);
    } else {
        LOG_ERROR("CryptoWorker::CanWrite fail "
                  << ", front:" << front << ", back:" << back << ", worker:" << worker << ", this:" << this);
        return false;
    }
}

int32_t CryptoWorker::SetCanWrite(Worker* worker, bool can_write)
{
    int32_t err = 0;
    if (m_peer_public_key.empty()) {
        return err;
    }
    Worker* front = GetFront();
    Worker* back  = GetBack();
    if (front == nullptr || back == nullptr) {
        LOG_ERROR("CryptoWorker::SetCanWrite fail have nullptr link "
                  << ", front:" << front << ", back:" << back << ", worker:" << worker << ", this:" << this);
        err = -1;
        return err;
    }
    if (worker == front) {
        err = back->SetCanWrite(this, can_write);
    } else if (worker == back) {
        err = front->SetCanWrite(this, can_write);
    } else {
        LOG_ERROR("CryptoWorker::SetCanWrite fail "
                  << ", front:" << front << ", back:" << back << ", worker:" << worker << ", this:" << this);
        err = -1;
    }
    return err;
}

void CryptoWorker::FrontCanWriteCallback(bool can_write)
{
    Worker* back = GetBack();
    if (back == nullptr) {
        LOG_ERROR("CryptoWorker::FrontCanWriteCallback fail back is nullptr"
                  << ", this:" << this);
        return;
    }
    back->FrontCanWriteCallback(can_write);
}

void CryptoWorker::BackCanWriteCallback(bool can_write)
{
    Worker* front = GetFront();
    if (front == nullptr) {
        LOG_ERROR("CryptoWorker::FrontCanWriteCallfront fail front is nullptr"
                  << ", this:" << this);
        return;
    }
    front->BackCanWriteCallback(can_write);
}

int32_t CryptoWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    if (!buffer || len < CryptoUtil::AEAD_OVERHEAD || m_decrypt_key.size() != KEY_LEN) {
        return -1;
    }
    const int32_t expected = len - CryptoUtil::AEAD_OVERHEAD;
    const size_t capacity = expected == 0 ? 1 : expected;
    if (m_decrypt_buffer.size() < capacity) {
        m_decrypt_buffer.resize(capacity);
    }
    int32_t dec_len = expected;
    if (!CryptoUtil::Decrypt(m_decrypt_key, buffer, len, m_decrypt_buffer.data(), dec_len) || dec_len != expected) {
        LOG_DEBUG("CryptoWorker::InputDataFromFront decryption failed");
        return -1;
    }

    const int32_t written = OutputDataToBack(m_decrypt_buffer.data(), dec_len);
    if (written != dec_len) {
        return written <= 0 ? written : -1;
    }
    AddOutputToBackCount(written);
    // KCP consumes the entire input frame, including the encryption overhead.
    return len;
}

int32_t CryptoWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    if (!buffer || len < 0 || len > (std::numeric_limits<int32_t>::max)() - CryptoUtil::AEAD_OVERHEAD
        || m_encrypt_key.size() != KEY_LEN) {
        return -1;
    }
    const int32_t expected = len + CryptoUtil::AEAD_OVERHEAD;
    const size_t capacity = expected;
    if (m_encrypt_buffer.size() < capacity) {
        m_encrypt_buffer.resize(capacity);
    }
    int32_t enc_len = expected;
    if (!CryptoUtil::Encrypt(m_encrypt_key, buffer, len, m_encrypt_buffer.data(), enc_len) || enc_len != expected) {
        LOG_ERROR("CryptoWorker::InputDataFromBack encryption failed");
        return -1;
    }

    const int32_t written = OutputDataToFront(m_encrypt_buffer.data(), enc_len);
    if (written != enc_len) {
        return written <= 0 ? written : -1;
    }
    AddOutputToFrontCount(written);
    return len;
}

void CryptoWorker::CloseForActive(uv_loop_t* loop) {}

void CryptoWorker::CloseForPassive(uv_loop_t* loop) {}

int64_t CryptoWorker::CloseNow(uv_loop_t* loop)
{
    m_session_info->ReportWorkerClosed(this);
    return 0;
}

int32_t CryptoWorker::OnRead(MsgInfo* msg_info)
{
    return 0;
}

int32_t CryptoWorker::OnWrite(MsgInfo* msg_info)
{
    return 0;
}

int32_t CryptoWorker::GetMaxInputDataFromFront()
{
    if (GetBack() == nullptr) {
        LOG_ERROR("CryptoWorker::GetMaxInputDataFromFront fail have nullptr link, this:" << this);
        poco_assert(false);
        return 0;
    }
    return GetBack()->GetMaxInputDataFromFront();
}

int32_t CryptoWorker::GetMaxInputDataFromBack()
{
    if (GetFront() == nullptr) {
        LOG_ERROR("CryptoWorker::GetMaxInputDataFromBack fail have nullptr link, this:" << this);
        poco_assert(false);
        return 0;
    }
    return GetFront()->GetMaxInputDataFromBack();
}
