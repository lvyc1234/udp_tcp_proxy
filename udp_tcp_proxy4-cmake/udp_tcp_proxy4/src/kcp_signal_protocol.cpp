#include <cstring>
#include <iostream>
#include <sstream>

#include <Poco/BinaryReader.h>
#include <Poco/BinaryWriter.h>
#include <Poco/Exception.h>
#include <Poco/MemoryStream.h>

#include "kcp_signal_protocol.h"
#include "logger.h"

// --- 辅助函数实现 ---
void KcpSignalProtocol::WriteUint16ToStringLE(std::string& s, size_t offset, uint16_t value)
{
    if (offset + 2 > s.size())
        return;
    s[offset]     = static_cast<char>(value & 0xFF);
    s[offset + 1] = static_cast<char>((value >> 8) & 0xFF);
}

uint16_t KcpSignalProtocol::ReadUint16FromBufferLE(const uint8_t* buffer, size_t offset)
{
    uint16_t lo = buffer[offset];
    uint16_t hi = buffer[offset + 1];
    return static_cast<uint16_t>(lo | (hi << 8));
}

// --- 通用入口：Encode / Decode ---
std::string KcpSignalProtocol::Encode(const KcpSignalCmd& cmd)
{
    switch (cmd.type) {
        case HEARTBEAT:
            return EncodeHeartbeat();
        case CREATE:
            return EncodeCreate(cmd);
        case CREATE_ACK:
            return EncodeCreateAck(cmd);
        case CLOSE:
            return EncodeClose(cmd);
        case CLOSE_ACK:
            return EncodeCloseAck(cmd);
        default:
            LOG_ERROR("Encode: unknown type " << static_cast<int>(cmd.type));
            return std::string();
    }
}

bool KcpSignalProtocol::Decode(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd)
{
    if (buffer == nullptr || len <= 0)
        return false;

    // 读取 type（第 0 字节）
    cmd.type = buffer[0];

    if (cmd.type == HEARTBEAT) {
        // 心跳包只有 1 字节
        return DecodeHeartbeat(buffer, len, cmd);
    }

    // 需要至少 3 字节（type + len(2)）
    if (len < 3) {
        LOG_ERROR("KcpSignalProtocol::Decode: buffer too short for header");
        return false;
    }

    // 读取 16-bit len (LE) —— 表示包体长度（不含前 3 字节）
    cmd.len = ReadUint16FromBufferLE(buffer, 1);

    // 检查总体
    if (len < static_cast<int32_t>(3 + cmd.len)) {
        LOG_ERROR("KcpSignalProtocol::Decode: buffer too short for declared length! have=" << len << " need=" << (3 + cmd.len));
        return false;
    }

    // 分发到具体解码
    switch (cmd.type) {
        case CREATE:
            return DecodeCreate(buffer, len, cmd);
        case CREATE_ACK:
            return DecodeCreateAck(buffer, len, cmd);
        case CLOSE:
            return DecodeClose(buffer, len, cmd);
        case CLOSE_ACK:
            return DecodeCloseAck(buffer, len, cmd);
        default:
            LOG_ERROR("KcpSignalProtocol::Decode: unknown type " << static_cast<int>(cmd.type));
            return false;
    }
}

// --- Heartbeat ---
std::string KcpSignalProtocol::EncodeHeartbeat()
{
    return std::string(1, static_cast<char>(HEARTBEAT));
}

bool KcpSignalProtocol::DecodeHeartbeat(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd)
{
    if (len < 1)
        return false;
    cmd.type = buffer[0];
    cmd.len  = 1;
    return true;
}

// --- CREATE (type, len(2), conv(4), net_protocol_type(1), ip_version(1), ip_len(1), ip(n), port(2), enable_encrypt(1))
// ---
std::string KcpSignalProtocol::EncodeCreate(const KcpSignalCmd& cmd)
{
    std::ostringstream oss(std::ios::binary);
    Poco::BinaryWriter writer(oss, Poco::BinaryWriter::LITTLE_ENDIAN_BYTE_ORDER);

    // type
    writer << cmd.type;

    // 占位 len (2 bytes)
    writer << static_cast<uint16_t>(0);

    // conv
    writer << cmd.conv;

    // net protocol type, ip_version, ip_len
    writer << cmd.net_protocol_type;
    writer << cmd.ip_version;
    writer << cmd.ip_len;

    // ip data
    if (cmd.ip_len > 0 && !cmd.ip.empty()) {
        // 注意：cmd.ip_len 是 uint8_t，确保 cmd.ip 长度至少 ip_len
        writer.writeRaw(cmd.ip.data(), cmd.ip_len);
    }

    // port
    writer << cmd.port;

    // enable_encrypt
    writer << cmd.enable_encrypt;

    // 设置 len：总长度 - 3（type + len(2)）
    std::string data = oss.str();
    if (data.size() < 3)
        return std::string();
    uint16_t payloadLen = static_cast<uint16_t>(data.size() - 3);
    WriteUint16ToStringLE(data, 1, payloadLen);

    return data;
}

bool KcpSignalProtocol::DecodeCreate(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd)
{
    try {
        // buffer[0] = type, buffer[1..2] = len, body starts at offset 3
        size_t offset = 3;
        // conv (4)
        if (offset + 4 > static_cast<size_t>(len)) {
            LOG_ERROR("DecodeCreate: not enough data for conv");
            return false;
        }
        // using memcpy to avoid alignment issues
        uint32_t conv = 0;
        std::memcpy(&conv, buffer + offset, sizeof(conv));
        // conv is in little-endian in the buffer; convert to host if necessary
        // Poco::BinaryReader would do it for us, but we are parsing raw buffer. To be safe, reconstruct via byte ops:
        conv = static_cast<uint32_t>(buffer[offset]) | (static_cast<uint32_t>(buffer[offset + 1]) << 8)
               | (static_cast<uint32_t>(buffer[offset + 2]) << 16) | (static_cast<uint32_t>(buffer[offset + 3]) << 24);
        cmd.conv = conv;
        offset += 4;

        if (offset + 3 > static_cast<size_t>(len)) {
            LOG_ERROR("DecodeCreate: not enough data for net/ip fields");
            return false;
        }

        cmd.net_protocol_type = buffer[offset++];
        cmd.ip_version        = buffer[offset++];
        cmd.ip_len            = buffer[offset++];

        // ip
        cmd.ip.clear();
        if (cmd.ip_len > 0) {
            if (offset + cmd.ip_len > static_cast<size_t>(len)) {
                LOG_ERROR("DecodeCreate: ip_len overflow");
                return false;
            }
            cmd.ip.assign(reinterpret_cast<const char*>(buffer + offset), cmd.ip_len);
            offset += cmd.ip_len;
        }

        // port (2)
        if (offset + 2 > static_cast<size_t>(len)) {
            LOG_ERROR("DecodeCreate: not enough data for port");
            return false;
        }
        uint16_t port = ReadUint16FromBufferLE(buffer, offset);
        cmd.port      = port;
        offset += 2;

        // enable_encrypt (1)
        if (offset + 1 > static_cast<size_t>(len)) {
            LOG_ERROR("DecodeCreate: not enough data for enable_encrypt");
            return false;
        }
        cmd.enable_encrypt = buffer[offset++];

        return true;
    } catch (const std::exception& ex) {
        LOG_ERROR("DecodeCreate exception: " << ex.what());
        return false;
    } catch (...) {
        LOG_ERROR("DecodeCreate unknown exception");
        return false;
    }
}

// --- CREATE_ACK: type + len(2) + conv(4) ---
std::string KcpSignalProtocol::EncodeCreateAck(const KcpSignalCmd& cmd)
{
    std::ostringstream oss(std::ios::binary);
    Poco::BinaryWriter writer(oss, Poco::BinaryWriter::LITTLE_ENDIAN_BYTE_ORDER);

    writer << cmd.type;
    writer << static_cast<uint16_t>(0); // len placeholder
    writer << cmd.conv;

    std::string data = oss.str();
    if (data.size() < 3)
        return std::string();
    uint16_t payloadLen = static_cast<uint16_t>(data.size() - 3);
    WriteUint16ToStringLE(data, 1, payloadLen);
    return data;
}

bool KcpSignalProtocol::DecodeCreateAck(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd)
{
    if (len < 3 + 4) {
        LOG_ERROR("DecodeCreateAck: buffer too short");
        return false;
    }
    // conv at offset 3
    uint32_t conv = static_cast<uint32_t>(buffer[3]) | (static_cast<uint32_t>(buffer[4]) << 8)
                    | (static_cast<uint32_t>(buffer[5]) << 16) | (static_cast<uint32_t>(buffer[6]) << 24);
    cmd.conv = conv;
    return true;
}

// --- CLOSE: type + len(2) + conv(4) + session_bytes(8) ---
std::string KcpSignalProtocol::EncodeClose(const KcpSignalCmd& cmd)
{
    std::ostringstream oss(std::ios::binary);
    Poco::BinaryWriter writer(oss, Poco::BinaryWriter::LITTLE_ENDIAN_BYTE_ORDER);

    writer << cmd.type;
    writer << static_cast<uint16_t>(0); // len placeholder
    writer << cmd.conv;
    writer << cmd.session_bytes;

    std::string data = oss.str();
    if (data.size() < 3)
        return std::string();
    uint16_t payloadLen = static_cast<uint16_t>(data.size() - 3);
    WriteUint16ToStringLE(data, 1, payloadLen);
    return data;
}

bool KcpSignalProtocol::DecodeClose(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd)
{
    // need at least header + conv(4) + session_bytes(8)
    if (len < static_cast<int32_t>(3 + 4 + 8)) {
        LOG_ERROR("DecodeClose: buffer too short");
        return false;
    }
    size_t   offset = 3;
    uint32_t conv   = static_cast<uint32_t>(buffer[offset]) | (static_cast<uint32_t>(buffer[offset + 1]) << 8)
                    | (static_cast<uint32_t>(buffer[offset + 2]) << 16)
                    | (static_cast<uint32_t>(buffer[offset + 3]) << 24);
    cmd.conv = conv;
    offset += 4;

    // session_bytes (int64 little endian)
    // construct manually to avoid alignment/endianness issues:
    uint64_t sb = 0;
    for (int i = 0; i < 8; ++i) {
        sb |= static_cast<uint64_t>(buffer[offset + i]) << (8 * i);
    }
    cmd.session_bytes = static_cast<int64_t>(sb);
    return true;
}

// --- CLOSE_ACK: type + len(2) + conv(4) ---
std::string KcpSignalProtocol::EncodeCloseAck(const KcpSignalCmd& cmd)
{
    // same as CREATE_ACK layout (conv only)
    std::ostringstream oss(std::ios::binary);
    Poco::BinaryWriter writer(oss, Poco::BinaryWriter::LITTLE_ENDIAN_BYTE_ORDER);

    writer << cmd.type;
    writer << static_cast<uint16_t>(0); // len placeholder
    writer << cmd.conv;

    std::string data = oss.str();
    if (data.size() < 3)
        return std::string();
    uint16_t payloadLen = static_cast<uint16_t>(data.size() - 3);
    WriteUint16ToStringLE(data, 1, payloadLen);
    return data;
}

bool KcpSignalProtocol::DecodeCloseAck(const uint8_t* buffer, const int32_t& len, KcpSignalCmd& cmd)
{
    // identical to CreateAck
    return DecodeCreateAck(buffer, len, cmd);
}
