#define SODIUM_STATIC
#include <cassert>
#include <cstring>
#include <iomanip>
#include <mutex>
#include <limits>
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

bool CryptoUtil::DeriveSessionKey(std::string& rx, std::string& tx, const std::string& my_pk, const std::string& my_sk,
                                  const std::string& peer_pk, bool is_client)
{
    InitSodiumOnce();

    if (my_pk.size() != crypto_kx_PUBLICKEYBYTES || my_sk.size() != crypto_kx_SECRETKEYBYTES ||
        peer_pk.size() != crypto_kx_PUBLICKEYBYTES) {
        return false;
    }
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
    if (ret != 0) {
        rx.clear();
        tx.clear();
        return false;
    }
    return true;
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
    if (hex.size() < 2) {
        return {};
    }
    std::string bytes(hex.size() / 2, '\0');
    size_t size = 0;
    if (sodium_hex2bin(reinterpret_cast<unsigned char*>(bytes.data()), bytes.size(), hex.data(), hex.size(),
                       " \t\r\n", &size, nullptr) != 0) {
        return {};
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
    if (len < 0 || len > (std::numeric_limits<int32_t>::max)() - AEAD_OVERHEAD) {
        return {};
    }
    int32_t size = len + AEAD_OVERHEAD;
    std::string cipher(size, '\0');
    if (!Encrypt(key, plain, len, reinterpret_cast<unsigned char*>(cipher.data()), size)) {
        return {};
    }
    cipher.resize(size);
    return cipher;
}

std::string CryptoUtil::Decrypt(const std::string& key, const unsigned char* cipher, int32_t len)
{
    if (len < AEAD_OVERHEAD) {
        return {};
    }
    int32_t size = len - AEAD_OVERHEAD;
    std::string plain(size == 0 ? 1 : size, '\0');
    if (!Decrypt(key, cipher, len, reinterpret_cast<unsigned char*>(plain.data()), size)) {
        return {};
    }
    plain.resize(size);
    return plain;
}

bool CryptoUtil::Encrypt(const std::string& key, const unsigned char* plain, int32_t len, unsigned char* out,
                         int32_t& out_len)
{
    if (!plain || !out || len < 0 || key.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES ||
        out_len < AEAD_OVERHEAD || len > out_len - AEAD_OVERHEAD) {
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
    if (!cipher || !out || len < AEAD_OVERHEAD || key.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES ||
        out_len < len - AEAD_OVERHEAD) {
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
