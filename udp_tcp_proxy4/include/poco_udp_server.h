#ifndef __POCO_UDP_SERVER_H__
#define __POCO_UDP_SERVER_H__


#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include "Poco/Net/Net.h"
#include "Poco/Net/DatagramSocket.h"
#include "Poco/Net/SocketAddress.h"
#include "Poco/Thread.h"


class PocoUdpServer : public Poco::Runnable
	/// A simple sequential UDP echo server.
{
public:
	PocoUdpServer();
	/// Creates the PocoUdpServer.

	PocoUdpServer(Poco::Net::DatagramSocket* socket);
	/// Borrows the supplied socket. Its owner must outlive this server.

	~PocoUdpServer();
	/// Destroys the PocoUdpServer.

	Poco::UInt16 port() const;
	/// Returns the port the echo server is
	/// listening on.

	Poco::Net::SocketAddress address() const;
	/// Returns the address of the server.

	// ms
	void setBlockingTime(int32_t blocking_time);
	void setPeriodicTimeout(int32_t interval_ms);
	/// Keeps the retry clock running even if the socket stays readable.

	void start();
	void stop();
	/// Requests a stop in the callback. Outside the callback, also waits for exit.


	int send(const uint8_t* buffer, const int length, const Poco::Net::SocketAddress& remote);
	int send(const uint8_t* buffer, const int length, const std::string& remote_addr);

	void run();
	/// Does the work.


	using PocoUdpServerRecvCallback = std::function<int(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote)>;
	void setCallback(PocoUdpServerRecvCallback callback) { m_recv_callback = callback; };

private:
	void joinReceiver();

	std::unique_ptr<Poco::Net::DatagramSocket> m_owned_socket;
	Poco::Net::DatagramSocket* m_socket;
	Poco::Thread m_thread{"PocoUdpServer"};
	std::mutex m_thread_mutex;
	bool m_joinable = false;
	std::atomic<bool> m_stop{true};
	PocoUdpServerRecvCallback m_recv_callback = nullptr;
	// ms
	int32_t m_blockingTime = 0;
	bool m_periodicTimeout = false;
	static constexpr int32_t m_buffer_size = 65535;
	std::unique_ptr<char[]> m_buffer = std::make_unique<char[]>(m_buffer_size);
};

#endif // __POCO_UDP_SERVER_H__
