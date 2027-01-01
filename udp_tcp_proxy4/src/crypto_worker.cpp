#include "crypto_worker.h"
#include "crypto_util.h"
#include "session_info.h"

CryptoWorker::CryptoWorker() : Worker(nullptr) {}

CryptoWorker::~CryptoWorker() {}

int32_t CryptoWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    LOG_INFO("CryptoWorker::Init " << GetName() << " begin, this:" << this);
    SetName("CryptoWorker");
    Worker::Init(worker_manager, session_info);
    CryptoUtil::CryptoKeypair(m_public_key, m_secret_key);
    m_thread_index         = worker_manager->GetThreadIndex();
    m_encrypt_once_max_len = KB * 200;
    m_encrypt_buffer       = new uint8_t[m_encrypt_once_max_len + CryptoUtil::AEAD_OVERHEAD];
    m_decrypt_once_max_len = KB * 200;
    m_decrypt_buffer       = new uint8_t[m_decrypt_once_max_len + CryptoUtil::AEAD_OVERHEAD];
    LOG_INFO("CryptoWorker::Init " << GetName() << " end, m_thread_index:" << m_thread_index << ", this:" << this);
    return 0;
}

void CryptoWorker::SetPeerPublicKey(const std::string& peer_public_key)
{
    if (!m_peer_public_key.empty()) {
        LOG_ERROR("CryptoWorker::SetPeerPublicKey fail m_peer_public_key is not empty "
                  << ", m_peer_public_key:" << WorkerManager::ToHexString(m_peer_public_key) << ", this:" << this);
        return;
    }
    if (peer_public_key.empty()) {
        LOG_WARN("CryptoWorker::SetPeerPublicKey fail peer_public_key is empty, this:" << this);
        // LOG_ERROR("CryptoWorker::SetPeerPublicKey fail peer_public_key is empty, this:" << this);
        return;
    }
    if (!m_cryptor_seed_my.empty() && !m_cryptor_seed_peer.empty()) {
        std::string peer_secret_key;
        CryptoUtil::KeypairFromString(m_public_key, m_secret_key, m_cryptor_seed_my);
        CryptoUtil::KeypairFromString(m_peer_public_key, peer_secret_key, m_cryptor_seed_peer);
        CryptoUtil::DeriveSessionKey(m_decrypt_key, m_encrypt_key, m_public_key, m_secret_key, m_peer_public_key,
                                     !m_session_info->GetIsProducer());
    } else {
        m_peer_public_key = peer_public_key;
        CryptoUtil::DeriveSessionKey(m_decrypt_key, m_encrypt_key, m_public_key, m_secret_key, peer_public_key,
                                     !m_session_info->GetIsProducer());
    }
    LOG_LYC_INFO("CryptoWorker::SetPeerPublicKey success "
                 << ", m_public_key:" << WorkerManager::ToHexString(m_public_key)
                 << ", m_secret_key:" << WorkerManager::ToHexString(m_secret_key)
                 << ", m_peer_public_key:" << WorkerManager::ToHexString(m_peer_public_key)
                 << ", m_decrypt_key:" << WorkerManager::ToHexString(m_decrypt_key)
                 << ", m_encrypt_key:" << WorkerManager::ToHexString(m_encrypt_key));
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
        back->SetCanWrite(this, can_write);
    } else if (worker == back) {
        front->SetCanWrite(this, can_write);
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
    if (m_decrypt_key.empty()) {
        return OutputDataToBack(buffer, len);
    }
    if (len < CryptoUtil::AEAD_OVERHEAD) {
        LOG_DEBUG("CryptoWorker::InputDataFromFront fail len < CryptoUtil::AEAD_OVERHEAD"
                  << ", len:" << len << ", CryptoUtil::AEAD_OVERHEAD:" << CryptoUtil::AEAD_OVERHEAD
                  << ", this:" << this);
        return -1;
    }
    uint8_t* temp_decrypt_buffer = nullptr;
    int32_t  dec_len             = 0;
    if (len > m_decrypt_once_max_len) {
        dec_len             = len - CryptoUtil::AEAD_OVERHEAD;
        temp_decrypt_buffer = new uint8_t[dec_len];
    } else {
        temp_decrypt_buffer = m_decrypt_buffer;
        dec_len             = m_decrypt_once_max_len;
    }

    CryptoUtil::Decrypt(m_decrypt_key, buffer, len, temp_decrypt_buffer, dec_len);
    //{
    //    std::string buffer_hex_str;
    //    std::string dec_hex_str;
    //    buffer_hex_str = WorkerManager::ToHexString((const char*)buffer, len);
    //    dec_hex_str    = WorkerManager::ToHexString((const char*)temp_decrypt_buffer, dec_len);
    //    LOG_LYC_INFO("CryptoWorker::InputDataFromBack "
    //                 << ", len:" << len << ", buffer_hex_str:" << buffer_hex_str << ", this:" << this);
    //    LOG_LYC_INFO("CryptoWorker::InputDataFromBack "
    //                 << ", dec_len:" << dec_len << ", dec_hex_str:" << dec_hex_str << ", this:" << this);
    //}
    int32_t out_len = OutputDataToBack(temp_decrypt_buffer, dec_len);
    if (out_len > 0) {
        AddOutputToBackCount(out_len);
    }
    if (len > m_decrypt_once_max_len) {
        delete[] temp_decrypt_buffer;
    }
    return len;
}

int32_t CryptoWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    if (m_encrypt_key.empty()) {
        return OutputDataToFront(buffer, len);
    }
    uint8_t* temp_encrypt_buffer = nullptr;
    int32_t  enc_len             = 0;
    if (len > m_encrypt_once_max_len) {
        enc_len             = len + CryptoUtil::AEAD_OVERHEAD;
        temp_encrypt_buffer = new uint8_t[enc_len];
    } else {
        temp_encrypt_buffer = m_encrypt_buffer;
        enc_len             = m_encrypt_once_max_len;
    }
    CryptoUtil::Encrypt(m_encrypt_key, buffer, len, temp_encrypt_buffer, enc_len);
    //{
    //    std::string enc_hex_str;
    //    std::string buffer_hex_str;
    //    enc_hex_str    = WorkerManager::ToHexString((const char*)temp_encrypt_buffer, enc_len);
    //    buffer_hex_str = WorkerManager::ToHexString((const char*)buffer, len);
    //    LOG_LYC_INFO("CryptoWorker::InputDataFromBack "
    //                 << ", buffer_hex_str:" << buffer_hex_str << ", this:" << this);
    //    LOG_LYC_INFO("CryptoWorker::InputDataFromBack "
    //                 << ", enc_hex_str:" << enc_hex_str << ", this:" << this);
    //}
    int32_t out_len = OutputDataToFront(temp_encrypt_buffer, enc_len);
    if (out_len > 0) {
        AddOutputToFrontCount(out_len);
    }
    if (len > m_encrypt_once_max_len) {
        delete[] temp_encrypt_buffer;
    }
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
