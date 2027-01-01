#ifndef __POCO_UDP_SERVER_H__
#define __POCO_UDP_SERVER_H__


#include <functional>
#include "Poco/Net/Net.h"
#include "Poco/Net/DatagramSocket.h"
#include "Poco/Net/SocketAddress.h"
#include "Poco/Thread.h"
#include "Poco/Event.h"


class PocoUdpServer : public Poco::Runnable
	/// A simple sequential UDP echo server.
{
public:
	PocoUdpServer();
	/// Creates the PocoUdpServer.

	PocoUdpServer(Poco::Net::DatagramSocket* socket);
	/// Creates the PocoUdpServer and binds it to
	/// the given address.

	~PocoUdpServer();
	/// Destroys the PocoUdpServer.

	Poco::UInt16 port() const;
	/// Returns the port the echo server is
	/// listening on.

	Poco::Net::SocketAddress address() const;
	/// Returns the address of the server.

	// ms
	void setBlockingTime(int32_t blocking_time);

	void start();
	void stop() { m_stop = true; };


	int send(const uint8_t* buffer, const int length, const Poco::Net::SocketAddress& remote);
	int send(const uint8_t* buffer, const int length, const std::string& remote_addr);

	void run();
	/// Does the work.


	using PocoUdpServerRecvCallback = std::function<int(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote)>;
	void setCallback(PocoUdpServerRecvCallback callback) { m_recv_callback = callback; };

private:
	Poco::Net::DatagramSocket* m_socket = nullptr;
	Poco::Thread m_thread;
	Poco::Event  m_ready;
	std::atomic<bool> m_stop;
	PocoUdpServerRecvCallback m_recv_callback = nullptr;
	// ms
	int32_t m_blockingTime = 0;
	char* m_buffer = nullptr;
	int32_t m_buffer_size = 0;
};

#endif // __POCO_UDP_SERVER_H__
