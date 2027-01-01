#include <sstream>

#include "Poco/Net/HTTPClientSession.h"
#include "Poco/Net/HTTPRequest.h"
#include "Poco/Net/HTTPResponse.h"
#include "Poco/StreamCopier.h"
#include "Poco/URI.h"

#include "poco_http_req.h"

PocoHttpReq::PocoHttpReq() {}

PocoHttpReq::~PocoHttpReq() {}

int PocoHttpReq::Get(const std::string& url, std::string& out_body)
{
    using namespace Poco;
    using namespace Poco::Net;

    try {
        URI uri(url);

        const std::string    host = uri.getHost();
        const unsigned short port = uri.getPort() ? uri.getPort() : 80;
        const std::string    path = uri.getPathEtc().empty() ? "/" : uri.getPathEtc();

        HTTPClientSession session(host, port);

        HTTPRequest req(HTTPRequest::HTTP_GET, path, HTTPMessage::HTTP_1_1);
        session.sendRequest(req);

        HTTPResponse  res;
        std::istream& rs = session.receiveResponse(res);

        std::ostringstream oss;
        StreamCopier::copyStream(rs, oss);
        out_body = oss.str();

        return (int)res.getStatus();
    } catch (const Poco::Exception& e) {
        out_body = e.displayText();
        return -1;
    } catch (const std::exception& e) {
        out_body = e.what();
        return -2;
    }
}
