#include <Poco/Net/DatagramSocket.h>
#include <Poco/Net/SocketAddress.h>
#include <iostream>
#include <uv.h>

// ======================= FD 转移工具（最简实现） ======================
class PocoSocketTransfer
{
public:
#if defined(_WIN32)
    using HandleType = SOCKET;
#else
    using HandleType = int;
#endif

    static HandleType GetNative(Poco::Net::Socket& sock) { return (HandleType)sock.impl()->sockfd(); }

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
#else
        int newfd = ::dup(orig);
        if (newfd < 0)
            return false;

        out_handle = newfd;
        return true;
#endif
    }

    static bool ExtractAndRelease(Poco::Net::Socket& pocoSock, HandleType& out_handle)
    {
        if (!Duplicate(pocoSock, out_handle))
            return false;
        try {
            pocoSock.close();
        } catch (...) {
        }
        return true;
    }
};

// ======================= Libuv UDP 回调 ======================
void uv_udp_alloc_cb(uv_handle_t*, size_t suggested, uv_buf_t* buf)
{
    buf->base = (char*)malloc(suggested);
    buf->len  = suggested;
}

void uv_udp_recv_cb_fun(uv_udp_t* handle, ssize_t nread, const uv_buf_t* buf, const struct sockaddr* addr,
                        unsigned flags)
{
    if (nread > 0) {
        std::string msg(buf->base, nread);
        std::cout << "[libuv] recv: " << msg << std::endl;

        msg = "libuv echo: " + msg;
        // echo back
        uv_buf_t       snd = uv_buf_init((char*)msg.data(), msg.size());
        uv_udp_send_t* req = (uv_udp_send_t*)malloc(sizeof(uv_udp_send_t));
        uv_udp_send(req, handle, &snd, 1, addr, [](uv_udp_send_t* req, int status) { free(req); });
    }

    free(buf->base);
}

int main_test()
//int main()
{
    std::cout << "=== Poco → libuv UDP fd 转移 demo ===" << std::endl;

    // Step 1: 使用 Poco 创建 UDP socket
    Poco::Net::DatagramSocket* pocoUdp =
        new Poco::Net::DatagramSocket(Poco::Net::SocketAddress("0.0.0.0", 50000), false);

    std::cout << "[Poco] UDP started on 0.0.0.0:50000" << std::endl;

    // Step 2: 阻塞等待一次消息，并回消息
    {
        char                     buf[1024];
        Poco::Net::SocketAddress sender;

        std::cout << "[Poco] Waiting for datagram..." << std::endl;
        int n = pocoUdp->receiveFrom(buf, sizeof(buf), sender);

        std::string msg(buf, n);
        std::cout << "[Poco] recv: " << msg << std::endl;

        msg = "poco echo: " + msg;
        // 回一次 echo
        pocoUdp->sendTo(msg.data(), msg.size(), sender);
        std::cout << "[Poco] echoed." << std::endl;
    }

    // Step 3: 将 Poco socket 移交给 libuv
    PocoSocketTransfer::HandleType fd;
    if (!PocoSocketTransfer::ExtractAndRelease(*pocoUdp, fd)) {
        std::cerr << "ERROR: extract fd from Poco failed!" << std::endl;
        return -1;
    }
    delete pocoUdp;
    pocoUdp = nullptr;
    std::cout << "[Transfer] FD moved to libuv = " << fd << std::endl;

    // Step 4: 交给 libuv 接管
    uv_loop_t* loop = uv_default_loop();

    uv_udp_t uvudp;
    uv_udp_init(loop, &uvudp);

#if defined(_WIN32)
    uv_udp_open(&uvudp, (uv_os_sock_t)fd);
#else
    uv_udp_open(&uvudp, fd);
#endif

    std::cout << "[libuv] UDP now controlled by libuv" << std::endl;

    uv_udp_recv_start(&uvudp, uv_udp_alloc_cb, uv_udp_recv_cb_fun);

    std::cout << "[libuv] Running loop..." << std::endl;
    uv_run(loop, UV_RUN_DEFAULT);

    return 0;
}
