#ifndef __CRYPTO_WORKER_H__
#define __CRYPTO_WORKER_H__

#include <vector>

#include "session_info.h"
#include "worker.h"

class CryptoWorker: public Worker
{
public:
    CryptoWorker();
    ~CryptoWorker() override = default;

    int32_t Init(WorkerManager* worker_manager, SessionInfo* session_info) override;

    const std::string& GetMyPublicKey() const { return m_public_key; }

    // With both agreed seeds configured, no peer public key is needed.
    bool SetPeerPublicKey(const std::string& peer_public_key = {});

    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) override;
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) override;
    void    CloseForActive(uv_loop_t* loop) override;
    void    CloseForPassive(uv_loop_t* loop) override;
    int64_t CloseNow(uv_loop_t* loop) override;
    int32_t OnRead(MsgInfo* msg_info) override;
    int32_t OnWrite(MsgInfo* msg_info) override;

    virtual int32_t GetMaxInputDataFromFront();
    virtual int32_t GetMaxInputDataFromBack();

    virtual bool CanWrite(Worker* worker) override;
    int32_t      SetCanWrite(Worker* worker, bool can_write) override;
    virtual void FrontCanWriteCallback(bool can_write) override;
    virtual void BackCanWriteCallback(bool can_write);

    std::string GetCryptorSeedMy() const { return m_cryptor_seed_my; }
    void        SetCryptorSeedMy(const std::string& cryptor_seed_my) { m_cryptor_seed_my = cryptor_seed_my; }
    std::string GetCryptorSeedPeer() const { return m_cryptor_seed_peer; }
    void        SetCryptorSeedPeer(const std::string& cryptor_seed_peer) { m_cryptor_seed_peer = cryptor_seed_peer; }

public:
    constexpr static int32_t KEY_LEN = 32;

private:
    std::vector<uint8_t> m_encrypt_buffer;
    std::vector<uint8_t> m_decrypt_buffer;

    std::string m_public_key;
    std::string m_secret_key;
    std::string m_peer_public_key;
    std::string m_decrypt_key;
    std::string m_encrypt_key;
    std::string m_cryptor_seed_my;
    std::string m_cryptor_seed_peer;
};

#endif // __CRYPTO_WORKER_H__
