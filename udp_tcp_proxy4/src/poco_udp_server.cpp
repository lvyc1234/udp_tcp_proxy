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
#include <chrono>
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

PocoUdpServer::PocoUdpServer() :
  m_owned_socket(std::make_unique<DatagramSocket>()), m_socket(m_owned_socket.get())
{
    m_socket->bind(SocketAddress("0.0.0.0", 0), false);
}

PocoUdpServer::PocoUdpServer(Poco::Net::DatagramSocket* socket) : m_socket(socket) {}

PocoUdpServer::~PocoUdpServer()
{
    stop();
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
    SocketAddress sender;
    try {
        LOG_INFO("PocoUdpServer::run Listening on: " << m_socket->address().toString());
        int32_t poll_blocking_time = m_blockingTime;
        if (poll_blocking_time == 0) {
            poll_blocking_time = 2;
        }
        using Clock = std::chrono::steady_clock;
        const auto interval = std::chrono::milliseconds(poll_blocking_time);
        auto next_tick = Clock::now() + interval;
        Poco::Timespan span(1000LL * poll_blocking_time);
        LOG_INFO("PocoUdpServer:run poll_blocking_time:" << poll_blocking_time);
        while (!m_stop) {
            if (m_periodicTimeout) {
                const auto now = Clock::now();
                if (now >= next_tick) {
                    next_tick = now + interval;
                    if (m_recv_callback) {
                        m_recv_callback(0, m_buffer.get(), 0, sender);
                    }
                    continue;
                }
                // POCO poll uses whole milliseconds on several platforms.
                const auto left = std::chrono::ceil<std::chrono::milliseconds>(next_tick - now);
                span = Poco::Timespan(1000LL * left.count());
            }
            const bool readable = m_socket->poll(span, Socket::SELECT_READ);
            if (m_stop) {
                break;
            }
            if (readable) {
                try {
                    const int n = m_socket->receiveFrom(m_buffer.get(), m_buffer_size, sender);
                    if (!m_stop && n > 0 && m_recv_callback) {
                        m_recv_callback(0, m_buffer.get(), n, sender);
                    }
                } catch (Poco::TimeoutException&) {
                    // 超时异常处理
                    // std::cout << "Receive operation timed out" << std::endl;
                    if (!m_periodicTimeout && !m_stop && m_recv_callback) {
                        m_recv_callback(0, m_buffer.get(), 0, sender);
                    }
                } catch (Poco::Net::ConnectionResetException& exc) {
#ifdef _WIN32
                    DWORD err = WSAGetLastError();
#else
                    int err = errno;
#endif
                    LOG_ERROR("PocoUdpServer: " << exc.displayText() << ", ConnectionResetException err:" << err);
                    // Advance the timeout state even when each send gets an ICMP error.
                    Poco::Thread::sleep(static_cast<long>(span.totalMilliseconds()));
                    if (!m_periodicTimeout && !m_stop && m_recv_callback) {
                        m_recv_callback(0, m_buffer.get(), 0, sender);
                    }
                    continue;

                } catch (Poco::Exception& exc) {
#ifdef _WIN32
                    DWORD err = WSAGetLastError();
#else
                    int err = errno;
#endif
                    LOG_ERROR("PocoUdpServer: " << exc.displayText() << ", err:" << err);
                    if (!m_stop && m_recv_callback) {
                        m_recv_callback(err, m_buffer.get(), 0, sender);
                    }
                }
            } else if (!m_periodicTimeout && m_blockingTime != 0 && m_recv_callback) {
                m_recv_callback(0, m_buffer.get(), 0, sender);
            }
        }
    } catch (Poco::Exception& ex) {
        LOG_ERROR("PocoUdpServer: " << ex.displayText());
        if (!m_stop && m_recv_callback) {
            m_recv_callback(ex.code() ? ex.code() : -1, m_buffer.get(), 0, sender);
        }
    }
    m_stop = true;
}

SocketAddress PocoUdpServer::address() const
{
    return m_socket->address();
}

void PocoUdpServer::setBlockingTime(int32_t blocking_time)
{
    m_blockingTime = blocking_time;
    m_periodicTimeout = false;
    m_socket->setReceiveTimeout(Poco::Timespan(1000LL * m_blockingTime));
}

void PocoUdpServer::setPeriodicTimeout(int32_t interval_ms)
{
    setBlockingTime(interval_ms);
    m_periodicTimeout = true;
}

void PocoUdpServer::start()
{
    if (Poco::Thread::current() == &m_thread) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_thread_mutex);
    if (!m_stop) {
        return;
    }
    joinReceiver();
    m_stop = false;
    try {
        m_thread.start(*this);
        m_joinable = true;
    } catch (...) {
        m_stop = true;
        throw;
    }
}

void PocoUdpServer::stop()
{
    // The owner can be waiting in joinReceiver() while the callback requests a stop.
    if (Poco::Thread::current() == &m_thread) {
        m_stop = true;
        return;
    }
    std::lock_guard<std::mutex> lock(m_thread_mutex);
    m_stop = true;
    joinReceiver();
}

void PocoUdpServer::joinReceiver()
{
    if (m_joinable) {
        m_thread.join();
        m_joinable = false;
    }
}
