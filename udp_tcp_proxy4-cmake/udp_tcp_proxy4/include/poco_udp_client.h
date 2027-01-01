#ifndef __UDP_CLIENT_H__
#define __UDP_CLIENT_H__

#include"poco_udp_server.h"

class PocoUdpClient
{
public:
	PocoUdpClient(Poco::Net::DatagramSocket* socket);
	~PocoUdpClient();


	int Recv(int32_t err, uint8_t* buffer, int len, const Poco::Net::SocketAddress& remote);

	using UdpClientCallback = std::function<int(int32_t err, uint8_t* buffer, int len, const Poco::Net::SocketAddress& remote)>;
	void setCallback(UdpClientCallback callback) { m_callback = callback; }
	void Start() { m_udp_server->start(); };
	int send(uint8_t* buffer, int length, const Poco::Net::SocketAddress& remote);
	int send(uint8_t* buffer, int length, const std::string& remote_addr);
	void setBlockingTime(int32_t blocking_time) {m_udp_server->setBlockingTime(blocking_time); };


private:

	PocoUdpServer* m_udp_server = nullptr;
	UdpClientCallback m_callback = nullptr;
	Poco::Net::DatagramSocket* m_socket = nullptr;

};

#endif // __UDP_CLIENT_H__
