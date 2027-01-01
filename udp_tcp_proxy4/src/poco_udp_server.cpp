//
// poco_udp_server.cpp
//
// Copyright (c) 2005-2006, Applied Informatics Software Engineering GmbH.
// and Contributors.
//
// SPDX-License-Identifier:	BSL-1.0
//

#include "poco_udp_server.h"
#include "Poco/Net/NetException.h"
#include "Poco/Net/SocketAddress.h"
#include "Poco/Timespan.h"
#include "logger.h"
#include <iostream>

#ifdef _WIN32
#    include <windows.h>
#    include <winsock2.h>
#else
#    include <cerrno>
#    include <cstring>
#endif

using Poco::Net::DatagramSocket;
using Poco::Net::IPAddress;
using Poco::Net::Socket;
using Poco::Net::SocketAddress;

PocoUdpServer::PocoUdpServer() : m_thread("PocoUdpServer"), m_stop(true)
{
    m_socket = new Poco::Net::DatagramSocket();
    m_socket->bind(SocketAddress("0.0.0.0", 0), false);
    m_buffer_size = 65535;
    m_buffer      = new char[m_buffer_size];
    // m_thread.start(*this);
    // m_ready.wait();
}

PocoUdpServer::PocoUdpServer(Poco::Net::DatagramSocket* socket) : m_thread("PocoUdpServer"), m_stop(true)
{
    m_socket      = socket;
    m_buffer_size = 65535;
    m_buffer      = new char[m_buffer_size];
}

PocoUdpServer::~PocoUdpServer()
{
    m_stop = true;
    m_thread.join();
}

Poco::UInt16 PocoUdpServer::port() const
{
    return m_socket->address().port();
}

int PocoUdpServer::send(const uint8_t* buffer, const int length, const Poco::Net::SocketAddress& remote)
{
    int n = 0;
    try {
        n = m_socket->sendTo(buffer, length, remote);
    } catch (const Poco::Net::NetException& e) {
        std::cerr << "PocoUdpServer::send Network error occurred: " << e.displayText() << ", remote:" << remote.toString() << std::endl;
    }
    return n;
}

int PocoUdpServer::send(const uint8_t* buffer, const int length, const std::string& remote_addr)
{
    Poco::Net::SocketAddress remote = Poco::Net::SocketAddress(remote_addr);
    int                      n      = 0;
    n                               = this->send(buffer, length, remote);
    return n;
}

void PocoUdpServer::run()
{
    LOG_INFO("PocoUdpServer::run Listening on: " << m_socket->address().toString());
    try {
        int32_t poll_blocking_time = m_blockingTime;
        if (poll_blocking_time == 0) {
            poll_blocking_time = 2;
        }
        Poco::Timespan span(poll_blocking_time * 1000);
        LOG_INFO("PocoUdpServer:run poll_blocking_time:" << poll_blocking_time);
        int           n = 0;
        SocketAddress sender;
        while (!m_stop) {
            // m_ready.set();
            if (m_socket->poll(span, Socket::SELECT_READ)) {
                try {
                    n = m_socket->receiveFrom(m_buffer, m_buffer_size, sender);
                    // auto local = m_socket->address().toString();
                    // std::string addr = sender.toString();
                    if (n > 0 && m_recv_callback) {
                        m_recv_callback(0, m_buffer, n, sender);
                    }
                    // n = m_socket->sendTo(m_buffer, n, sender);
                } catch (Poco::TimeoutException&) {
                    // 超时异常处理
                    // std::cout << "Receive operation timed out" << std::endl;
                    if (m_recv_callback) {
                        m_recv_callback(0, m_buffer, 0, sender);
                    }
                } catch (Poco::Net::ConnectionResetException& exc) {
#ifdef _WIN32
                    DWORD err = WSAGetLastError();
#else
                    int err = errno;
#endif
                    LOG_ERROR("PocoUdpServer: " << exc.displayText() << ", ConnectionResetException err:" << err);
                    Poco::Thread::sleep(static_cast<long>(span.totalMilliseconds()));
                    continue;

                } catch (Poco::Exception& exc) {
#ifdef _WIN32
                    DWORD err = WSAGetLastError();
#else
                    int err = errno;
#endif
                    LOG_ERROR("PocoUdpServer: " << exc.displayText() << ", err:" << err);
                    if (m_recv_callback) {
                        m_recv_callback(err, m_buffer, 0, sender);
                    }
                }
            } else if (m_blockingTime != 0 && m_recv_callback) {
                m_recv_callback(0, m_buffer, 0, sender);
            }
        }
    } catch (Poco::Exception& ex) {
        LOG_ERROR("PocoUdpServer: " << ex.displayText());
        int a = 0;
    }
}

SocketAddress PocoUdpServer::address() const
{
    return m_socket->address();
}

void PocoUdpServer::setBlockingTime(int32_t blocking_time)
{
    m_blockingTime = blocking_time;
    m_socket->setReceiveTimeout(Poco::Timespan(0, m_blockingTime * 1000));
}

void PocoUdpServer::start()
{
    if (m_stop) {
        m_stop = false;
        m_thread.start(*this);
        // m_ready.wait();
    }
}
