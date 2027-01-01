#ifndef __CRYPTO_UTIL_H__
#define __CRYPTO_UTIL_H__

#include <cstdint>
#include <string>

class CryptoUtil
{
public:
    static void CryptoKeypair(std::string& pk, std::string& sk);

    static void DeriveSessionKey(std::string& rx, std::string& tx, const std::string& my_pk, const std::string& my_sk,
                                 const std::string& peer_pk, bool is_client);

    static void KeypairFromString(std::string& pk, std::string& sk, const std::string& text);

    static std::string GenerateDeterministicHash(const std::string& text);

    static std::string Bytes2HexString(const char* buffer, const int32_t& len);
    static std::string HexString2Bytes(const std::string& hex);

    static std::string Encrypt(const std::string& key, const std::string& plain);
    static std::string Decrypt(const std::string& key, const std::string& cipher);
    static std::string Encrypt(const std::string& key, const unsigned char* plain, int32_t len);
    static std::string Decrypt(const std::string& key, const unsigned char* cipher, int32_t len);
    static bool        Encrypt(const std::string& key, const unsigned char* plain, int32_t len, unsigned char* out,
                               int32_t& out_len);
    static bool        Decrypt(const std::string& key, const unsigned char* cipher, int32_t len, unsigned char* out,
                               int32_t& out_len);
    constexpr static int32_t AEAD_OVERHEAD = 40;

private:
    static void InitSodiumOnce();
};

#endif // __CRYPTO_UTIL_H__
