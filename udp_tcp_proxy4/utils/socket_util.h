#ifndef __SOCKET_UTIL_H__
#define __SOCKET_UTIL_H__

// Poco includes
#include <Poco/Net/Socket.h>
#include <Poco/Net/SocketAddress.h>
#include <Poco/Net/SocketImpl.h>

// Platform socket includes
#if defined(_WIN32)
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    include <winsock2.h>
#    include <ws2tcpip.h>
#    pragma comment(lib, "ws2_32.lib")
#else
#    include <sys/socket.h>
#    include <sys/types.h>
#    include <unistd.h>
#endif

// libuv include
#include <uv.h>

class PocoSocketTransfer
{
public:
#if defined(_WIN32)
    using HandleType = SOCKET; // Windows SOCKET
#else
    using HandleType = int; // POSIX file descriptor
#endif

    static HandleType GetTypeFd(uv_os_fd_t fd) { return HandleType(fd); }
    // 使用原生方案通过原生监听fd接收新的客户端连接
    static uv_os_sock_t AcceptNewClient(uv_os_fd_t listen_fd, int32_t& err, bool nonblock = true)
    {
        struct sockaddr_storage client_addr;
        socklen_t               addr_len = sizeof(client_addr);

        uv_os_sock_t client_fd = accept((uv_os_sock_t)listen_fd, (struct sockaddr*)&client_addr, &addr_len);

        if (client_fd == (uv_os_sock_t)-1) {
#ifdef _WIN32
            err = WSAGetLastError();
#else
            err       = errno;
#endif
            return (uv_os_sock_t)-1;
        }

        // 设置非阻塞（默认启用，可通过参数关闭）
        if (nonblock) {
#ifdef _WIN32
            u_long mode = 1;
            ioctlsocket(client_fd, FIONBIO, &mode);
#else
            int flags = fcntl(client_fd, F_GETFL, 0);
            if (flags >= 0) {
                fcntl(client_fd, F_SETFL, flags | O_NONBLOCK);
            }
#endif
        }

        return client_fd;
    }

    static void CloseClientFd(uv_os_sock_t client_fd, int32_t& err)
    {
        // 第一步：判断fd是否有效（避免关闭无效句柄）
        if (client_fd == (uv_os_sock_t)-1) {
            return;
        }

        // 第二步：按平台调用关闭接口
#ifdef _WIN32
        // Windows下：uv_os_sock_t等价于SOCKET，用closesocket关闭
        int ret = closesocket(client_fd);
        if (ret == SOCKET_ERROR) {
            // 可选：记录关闭失败的错误（WSAGetLastError()）
            err = WSAGetLastError();
        }
#else
        // Unix/Linux/macOS下：uv_os_sock_t等价于int，用close关闭
        int ret = close(client_fd);
        if (ret == -1) {
            // 可选：记录关闭失败的错误（errno）
            err = errno;
        }
#endif

        // 可选：将fd置为无效，避免重复关闭
        client_fd = (uv_os_sock_t)-1;
    }

    // ============================================================
    // ExtractAndRelease(Poco::Net::Socket):
    //   复制句柄 → 输出到 out_handle → 关闭 Poco 原句柄 → 返回成功与否
    //
    // 使用方式：
    //      uint64_t fd;
    //      int32_t ok = PocoSocketTransfer::ExtractAndRelease(pocoSock, fd);
    //
    // 返回值说明（约定）：
    //    0  — 成功
    //   -1  — Duplicate 失败
    //   -2  — Poco close 抛异常（极少）
    // ============================================================
    static int32_t ExtractAndRelease(Poco::Net::Socket& pocoSock, uint64_t& out_handle)
    {
        int32_t    err = 0;
        HandleType newHandle;

        if (!Duplicate(pocoSock, newHandle)) {
            err = -1;
            return err;
        }

        // 复制成功后释放 Poco 的原句柄
        try {
            pocoSock.close();
        } catch (...) {
            // close 出问题（不常见）
            CloseClientFd(newHandle, err);
            return -2;
        }

        out_handle = (uint64_t)newHandle;
        return err;
    }

    // ============================================================
    // ExtractAndRelease(uv_tcp_t*):
    //   复制 uv_tcp_t 对应的原始句柄（fd/SOCKET）→ 输出到 out_handle
    //   安排关闭 uv_tcp_t（调用 uv_close()，这是异步的）
    //
    // 使用方式：
    //      uint64_t fd;
    //      int32_t ok = PocoSocketTransfer::ExtractAndRelease(uv_tcp_ptr, fd);
    //
    // 返回值说明（约定）：
    //    0  — 成功
    //   -1  — Duplicate 失败（或获取原始句柄失败）
    //   -2  — uv_fileno 调用失败
    // ============================================================
    static int32_t ExtractAndRelease(uv_tcp_t* tcp, uint64_t& out_handle)
    {
        if (tcp == nullptr)
            return -1;
        int32_t    err = 0;
        HandleType newHandle;

        if (!Duplicate(tcp, newHandle)) {
            err = -1;
            return err;
        }

        // 复制成功后安排释放 uv 句柄（异步）
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(tcp))) {
            // 使用空回调（只是确保 uv_close 被调用并最终释放 libuv 侧资源）
            uv_close(reinterpret_cast<uv_handle_t*>(tcp), [](uv_handle_t* handle) {
                // no-op close callback; resource cleanup happens inside libuv
                (void)handle;
            });
        }

        out_handle = (uint64_t)newHandle;
        return err;
    }

    static bool SockaddrToPoco(const struct sockaddr* addr, Poco::Net::SocketAddress& out)
    {
        if (!addr || (addr->sa_family != AF_INET && addr->sa_family != AF_INET6))
            return false;
        const auto addrlen = addr->sa_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
        try {
            out = Poco::Net::SocketAddress(addr, (socklen_t)addrlen);
            return true;
        } catch (...) {
            return false;
        }
    }

    static bool UvTcpGetPeerAddress(uv_tcp_t* tcp, Poco::Net::SocketAddress& out)
    {
        if (!tcp)
            return false;

        struct sockaddr_storage ss;
        std::memset(&ss, 0, sizeof(ss));
        int len = (int)sizeof(ss);

        int r = uv_tcp_getpeername(tcp, (struct sockaddr*)&ss, &len);
        if (r != 0)
            return false;

        return SockaddrToPoco((const struct sockaddr*)&ss, out);
    }

    static bool UvTcpGetAddress(uv_tcp_t* tcp, Poco::Net::SocketAddress& out)
    {
        if (!tcp)
            return false;

        struct sockaddr_storage ss;
        std::memset(&ss, 0, sizeof(ss));
        int len = (int)sizeof(ss);

        int r = uv_tcp_getsockname(tcp, (struct sockaddr*)&ss, &len);
        if (r != 0)
            return false;

        return SockaddrToPoco((const struct sockaddr*)&ss, out);
    }

private:
    // ============================================================
    // 提取 Poco Socket 原始句柄（内部使用）
    // ============================================================
    static HandleType GetNative(Poco::Net::Socket& sock) { return (HandleType)sock.impl()->sockfd(); }

    // ============================================================
    // Duplicate(): 从 Poco::Socket 复制句柄为独立 fd/SOCKET
    // 返回：
    //    true  — 成功（out_handle 设置为新句柄）
    //    false — 失败（out_handle 不修改）
    // ============================================================
    static bool Duplicate(Poco::Net::Socket& pocoSock, HandleType& out_handle)
    {
        HandleType orig = GetNative(pocoSock);

#if defined(_WIN32)
        WSAPROTOCOL_INFOW info;
        if (WSADuplicateSocketW(orig, GetCurrentProcessId(), &info) != 0)
            return false;

        SOCKET newSock =
            WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &info, 0, WSA_FLAG_OVERLAPPED);
        if (newSock == INVALID_SOCKET)
            return false;

        out_handle = newSock;
        return true;

#else // POSIX (Linux/macOS)

        int newfd = ::dup(orig);
        if (newfd < 0)
            return false;

        out_handle = newfd;
        return true;

#endif
    }

    // ============================================================
    // GetNative(uv_tcp_t*): 获取 uv handle 对应的原始 OS socket（uv_os_sock_t）
    // 返回：true 成功并通过 out_orig 设置原始句柄；false 失败
    // ============================================================
    static bool GetNative(uv_tcp_t* tcp, uv_os_sock_t& out_orig)
    {
        if (tcp == nullptr)
            return false;
        // uv_fileno 返回 0 表示成功（API 在不同版本中略有差别，但通常如此）
        // 使用 (uv_handle_t*) 转换以兼容签名
        int r = uv_fileno(reinterpret_cast<const uv_handle_t*>(tcp), reinterpret_cast<uv_os_fd_t*>(&out_orig));
        if (r != 0)
            return false;
        return true;
    }

    // ============================================================
    // Duplicate(): 从 uv_tcp_t 复制句柄为独立 fd/SOCKET
    // 返回：
    //    true  — 成功（out_handle 设置为新句柄）
    //    false — 失败（out_handle 不修改）
    // ============================================================
    static bool Duplicate(uv_tcp_t* tcp, HandleType& out_handle)
    {
        uv_os_sock_t orig;
        if (!GetNative(tcp, orig)) {
            return false;
        }

#if defined(_WIN32)
        // 在 Windows 上，uv_os_sock_t 通常是 SOCKET
        WSAPROTOCOL_INFOW info;
        if (WSADuplicateSocketW(static_cast<SOCKET>(orig), GetCurrentProcessId(), &info) != 0)
            return false;

        SOCKET newSock =
            WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &info, 0, WSA_FLAG_OVERLAPPED);
        if (newSock == INVALID_SOCKET)
            return false;

        out_handle = newSock;
        return true;

#else // POSIX

        int orig_fd = static_cast<int>(orig);
        int newfd   = ::dup(orig_fd);
        if (newfd < 0)
            return false;

        out_handle = newfd;
        return true;

#endif
    }
};

#endif // __SOCKET_UTIL_H__
