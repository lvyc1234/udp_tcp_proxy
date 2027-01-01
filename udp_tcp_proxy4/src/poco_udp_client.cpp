#include "poco_udp_client.h"

PocoUdpClient::PocoUdpClient(Poco::Net::DatagramSocket* socket) : m_socket(socket)
{
	m_udp_server = new PocoUdpServer(socket);
	m_udp_server->setCallback([this](int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote) {
        return Recv(err, (uint8_t*)buffer, len, remote);
		});
}

PocoUdpClient::~PocoUdpClient()
{
	delete m_udp_server;
	m_udp_server = nullptr;
	m_callback = nullptr;
}

int PocoUdpClient::Recv(int32_t err, uint8_t* buffer, int len, const Poco::Net::SocketAddress& remote)
{
	err = m_callback(err, buffer, len, remote);
	return err;
}

int PocoUdpClient::send(uint8_t* buffer, int len, const Poco::Net::SocketAddress& remote)
{
	int n = 0;
	n = m_udp_server->send(buffer, len, remote);
	return n;
}

int PocoUdpClient::send(uint8_t* buffer, int len, const std::string& remote_addr)
{
	Poco::Net::SocketAddress remote = Poco::Net::SocketAddress(remote_addr);
	int n = 0;
	n = send(buffer, len, remote);
	return n;
}
