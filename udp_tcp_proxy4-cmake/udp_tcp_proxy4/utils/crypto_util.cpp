#define SODIUM_STATIC
#include <cassert>
#include <cstring>
#include <iomanip>
#include <mutex>
#include <sstream>

#include <sodium.h>

#include "crypto_util.h"

std::once_flag g_sodium_once;

void CryptoUtil::InitSodiumOnce()
{
    std::call_once(g_sodium_once, []() {
        if (sodium_init() < 0) {
            abort();
        }
    });
}

void CryptoUtil::CryptoKeypair(std::string& pk, std::string& sk)
{
    InitSodiumOnce();

    pk.resize(crypto_kx_PUBLICKEYBYTES);
    sk.resize(crypto_kx_SECRETKEYBYTES);

    crypto_kx_keypair((unsigned char*)pk.data(), (unsigned char*)sk.data());
}

void CryptoUtil::DeriveSessionKey(std::string& rx, std::string& tx, const std::string& my_pk, const std::string& my_sk,
                                  const std::string& peer_pk, bool is_client)
{
    InitSodiumOnce();

    rx.resize(crypto_kx_SESSIONKEYBYTES);
    tx.resize(crypto_kx_SESSIONKEYBYTES);

    int ret;
    if (is_client) {
        ret = crypto_kx_client_session_keys((unsigned char*)rx.data(), (unsigned char*)tx.data(),
                                            (const unsigned char*)my_pk.data(), (const unsigned char*)my_sk.data(),
                                            (const unsigned char*)peer_pk.data());
    } else {
        ret = crypto_kx_server_session_keys((unsigned char*)rx.data(), (unsigned char*)tx.data(),
                                            (const unsigned char*)my_pk.data(), (const unsigned char*)my_sk.data(),
                                            (const unsigned char*)peer_pk.data());
    }
}

// generate a key pair from a custom string
void CryptoUtil::KeypairFromString(std::string& pk, std::string& sk, const std::string& text)
{
    InitSodiumOnce();

    // text hash to deterministic seed (32 bytes)
    unsigned char seed[crypto_kx_SEEDBYTES];
    crypto_generichash(seed, sizeof(seed), (const unsigned char*)text.data(), text.size(), nullptr, 0);

    // deterministic seed to keypair
    pk.resize(crypto_kx_PUBLICKEYBYTES);
    sk.resize(crypto_kx_SECRETKEYBYTES);

    crypto_kx_seed_keypair((unsigned char*)pk.data(), (unsigned char*)sk.data(), seed);
}

std::string CryptoUtil::GenerateDeterministicHash(const std::string& text)
{
    InitSodiumOnce();
    unsigned char seed[crypto_kx_SEEDBYTES];
    crypto_generichash(seed, sizeof(seed), (const unsigned char*)text.data(), text.size(), nullptr, 0);
    return std::string(reinterpret_cast<char*>(seed), sizeof(seed));
}

std::string CryptoUtil::Bytes2HexString(const char* buffer, const int32_t& len)
{
    if (len <= 0 || buffer == nullptr) {
        return "";
    }

    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::nouppercase;

    for (int32_t i = 0; i < len; ++i) {
        oss << std::setw(2) << static_cast<unsigned int>(static_cast<unsigned char>(buffer[i]));
        if (i != len - 1) {
            oss << " ";
        }
    }

    return oss.str();
}

std::string CryptoUtil::HexString2Bytes(const std::string& hex)
{
    if (hex.empty()) {
        return "";
    }

    std::string bytes;
    bytes.reserve(hex.size() / 2);
    int size = 0;

    for (size_t i = 0; i < hex.size(); i += 2) {
        unsigned char byte = 0;
        char          high = hex[i];
        char          low  = hex[i + 1];

        if (high >= '0' && high <= '9') {
            byte = (byte << 4) | (high - '0');
        } else if (high >= 'a' && high <= 'f') {
            byte = (byte << 4) | (high - 'a' + 10);
        } else if (high >= 'A' && high <= 'F') {
            byte = (byte << 4) | (high - 'A' + 10);
        } else if (high == ' ') {
            --i;
            continue;
        } else {
            return "";
        }

        if (low >= '0' && low <= '9') {
            byte = (byte << 4) | (low - '0');
        } else if (low >= 'a' && low <= 'f') {
            byte = (byte << 4) | (low - 'a' + 10);
        } else if (low >= 'A' && low <= 'F') {
            byte = (byte << 4) | (low - 'A' + 10);
        } else {
            return "";
        }

        bytes.push_back(byte);
        ++size;
    }
    bytes.resize(size);
    return bytes;
}

std::string CryptoUtil::Encrypt(const std::string& key, const std::string& plain)
{
    return Encrypt(key, (const unsigned char*)&plain[0], plain.size());
}

std::string CryptoUtil::Decrypt(const std::string& key, const std::string& cipher)
{
    return Decrypt(key, (const unsigned char*)&cipher[0], cipher.size());
}

std::string CryptoUtil::Encrypt(const std::string& key, const unsigned char* plain, int32_t len)
{
    InitSodiumOnce();

    unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    randombytes_buf(nonce, sizeof nonce);

    std::string cipher;
    cipher.resize(crypto_aead_xchacha20poly1305_ietf_ABYTES + len + sizeof nonce);

    unsigned long long cipher_len;

    // nonce || ciphertext
    memcpy(&cipher[0], nonce, sizeof nonce);

    crypto_aead_xchacha20poly1305_ietf_encrypt((unsigned char*)cipher.data() + sizeof nonce, &cipher_len, plain, len,
                                               nullptr, 0, nullptr, nonce, (const unsigned char*)key.data());

    cipher.resize(sizeof nonce + cipher_len);
    return cipher;
}

std::string CryptoUtil::Decrypt(const std::string& key, const unsigned char* cipher, int32_t len)
{
    InitSodiumOnce();

    const unsigned char* c = cipher + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;

    size_t c_len = len - crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;

    std::string plain;
    plain.resize(c_len);

    unsigned long long plain_len;

    int ret = crypto_aead_xchacha20poly1305_ietf_decrypt((unsigned char*)plain.data(), &plain_len, nullptr, c, c_len,
                                                         nullptr, 0, cipher, (const unsigned char*)key.data());

    if (ret != 0) {
        return "";
    }

    plain.resize(plain_len);
    return plain;
}

bool CryptoUtil::Encrypt(const std::string& key, const unsigned char* plain, int32_t len, unsigned char* out,
                         int32_t& out_len)
{
    InitSodiumOnce();
    if (out_len < len + crypto_aead_xchacha20poly1305_ietf_ABYTES + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES) {
        return false;
    }

    if (!out || len < 0) {
        return false;
    }
    InitSodiumOnce();

    unsigned char nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];
    randombytes_buf(nonce, sizeof nonce);

    unsigned long long cipher_len = 0;

    // nonce + plaintext + auth tag
    out_len = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES + crypto_aead_xchacha20poly1305_ietf_ABYTES + len;

    // nonce || ciphertext
    memcpy(out, nonce, sizeof nonce);

    int ret =
        crypto_aead_xchacha20poly1305_ietf_encrypt(out + sizeof nonce, &cipher_len, plain, len, nullptr, 0, nullptr,
                                                   nonce, reinterpret_cast<const unsigned char*>(key.data()));

    if (ret != 0) {
        out_len = 0;
        return false;
    }

    out_len = sizeof nonce + static_cast<int32_t>(cipher_len);
    return true;
}

bool CryptoUtil::Decrypt(const std::string& key, const unsigned char* cipher, int32_t len, unsigned char* out,
                         int32_t& out_len)
{
    InitSodiumOnce();
    if (out_len < len - crypto_aead_xchacha20poly1305_ietf_ABYTES - crypto_aead_xchacha20poly1305_ietf_NPUBBYTES) {
        return false;
    }

    if (!cipher || !out || len <= crypto_aead_xchacha20poly1305_ietf_NPUBBYTES) {
        return false;
    }
    InitSodiumOnce();

    const unsigned char* nonce = cipher;
    const unsigned char* c     = cipher + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;

    size_t             c_len     = len - crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
    unsigned long long plain_len = 0;

    int ret = crypto_aead_xchacha20poly1305_ietf_decrypt(out, &plain_len, nullptr, c, c_len, nullptr, 0, nonce,
                                                         reinterpret_cast<const unsigned char*>(key.data()));

    if (ret != 0) {
        out_len = 0;
        return false;
    }

    out_len = static_cast<int32_t>(plain_len);
    return true;
}

#include <iomanip>
#include <iostream>
#include <sstream>
static std::string ToHexString(const char* buffer, const int32_t& len)
{
    if (len <= 0 || buffer == nullptr) {
        return "";
    }

    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::nouppercase;

    for (int32_t i = 0; i < len; ++i) {
        oss << std::setw(2) << static_cast<unsigned int>(static_cast<unsigned char>(buffer[i]));
        if (i != len - 1) {
            oss << " ";
        }
    }

    return oss.str();
}
static int TestCrypto()
{
    std::string alice_pk, alice_sk;
    std::string bob_pk, bob_sk;

    CryptoUtil::CryptoKeypair(alice_pk, alice_sk);
    CryptoUtil::CryptoKeypair(bob_pk, bob_sk);

    std::string alice_rx, alice_tx;
    std::string bob_rx, bob_tx;

    CryptoUtil::DeriveSessionKey(alice_rx, alice_tx, alice_pk, alice_sk, bob_pk,
                                 true); // alice = client

    CryptoUtil::DeriveSessionKey(bob_rx, bob_tx, bob_pk, bob_sk, alice_pk,
                                 false); // bob = server

    std::cout << "alice_rx:" << ToHexString(alice_rx.c_str(), alice_rx.size()) << std::endl;
    std::cout << "alice_tx:" << ToHexString(alice_tx.c_str(), alice_tx.size()) << std::endl;
    std::cout << "bob_rx  :" << ToHexString(bob_rx.c_str(), bob_rx.size()) << std::endl;
    std::cout << "bob_tx  :" << ToHexString(bob_tx.c_str(), bob_tx.size()) << std::endl;

    // alice_tx == bob_rx
    std::string plain1         = "Hello I am Alice";
    std::string plain2         = "Hello I am Bob";
    std::string cipher_plain1  = CryptoUtil::Encrypt(alice_tx, plain1);
    std::string recover_plain1 = CryptoUtil::Decrypt(bob_rx, cipher_plain1);

    std::string cipher_plain2  = CryptoUtil::Encrypt(bob_tx, plain2);
    std::string recover_plain2 = CryptoUtil::Decrypt(alice_rx, cipher_plain2);

    std::cout << "plain1        :" << plain1 << std::endl;
    std::cout << "cipher_plain1 :" << ToHexString(cipher_plain1.c_str(), cipher_plain1.size()) << std::endl;
    std::cout << "recover_plain1:" << recover_plain1 << std::endl;

    std::cout << "plain2        :" << plain2 << std::endl;
    std::cout << "cipher_plain2 :" << ToHexString(cipher_plain2.c_str(), cipher_plain2.size()) << std::endl;
    std::cout << "recover_plain2:" << recover_plain2 << std::endl;

    return 0;
}
