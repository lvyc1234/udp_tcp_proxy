#ifndef __KCP_SIGNAL_PROTOCOL_H__
#define __KCP_SIGNAL_PROTOCOL_H__

#include <cstdint>
#include <string>
#include <unordered_map>

enum KcpSignalType
{
    UNKOWN    = 0,
    HEARTBEAT = 1, // 心跳
    CREATE,        // 创建
    CREATE_ACK,    // 创建响应
    CLOSE,         // 关闭
    CLOSE_ACK,     // 关闭响应
};

struct KcpSignalCmd
{
    uint8_t     type              = 0;
    uint16_t    len               = 0; // 包体长度 —— 与协议一致为 2 byte（不包括前 3 字节头）
    uint32_t    conv              = 0;
    int64_t     session_bytes     = -1;
    uint8_t     net_protocol_type = 0; // 0:tcp, 1:udp, 2:origin
    uint8_t     ip_version        = 0;
    uint8_t     ip_len            = 0;
    std::string ip;
    uint16_t    port           = 0;
    uint8_t     enable_encrypt = 0; // 0:no, 1:yes
};

class KcpSignalProtocol
{
public:
    KcpSignalProtocol()  = default;
    ~KcpSignalProtocol() = default;

    // 通用（入口）编/解码（会根据 cmd.type 分发）
    static std::string Encode(const KcpSignalCmd& cmd);
    static bool        Decode(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd);

    // 每种类型单独的编/解码函数
    static std::string EncodeHeartbeat();
    static std::string EncodeCreate(const KcpSignalCmd& cmd);
    static std::string EncodeCreateAck(const KcpSignalCmd& cmd);
    static std::string EncodeClose(const KcpSignalCmd& cmd);
    static std::string EncodeCloseAck(const KcpSignalCmd& cmd);

    static bool        DecodeHeartbeat(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd);
    static bool        DecodeCreate(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd);
    static bool        DecodeCreateAck(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd);
    static bool        DecodeClose(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd);
    static bool        DecodeCloseAck(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd);
    static std::string GetTypeStr(KcpSignalType type)
    {

        if (type == UNKOWN) {
            return "UNKOWN";
        } else if (type == HEARTBEAT) {
            return "HEARTBEAT";
        } else if (type == CREATE) {
            return "CREATE";
        } else if (type == CREATE_ACK) {
            return "CREATE_ACK";
        } else if (type == CLOSE) {
            return "CLOSE";
        } else if (type == CLOSE_ACK) {
            return "CLOSE_ACK";
        } else {
            return "UNKOWN";
        }
    };

private:
    // 辅助函数（内部）
    static void                                    WriteUint16ToStringLE(std::string& s, size_t offset, uint16_t value);
    static uint16_t                                ReadUint16FromBufferLE(const uint8_t* buffer, size_t offset);
    std::unordered_map<KcpSignalType, std::string> m_kcp_signal_types_str;
};

#endif // !__KCP_SIGNAL_PROTOCOL_H__
