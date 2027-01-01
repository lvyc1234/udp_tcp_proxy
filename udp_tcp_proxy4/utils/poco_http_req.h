#ifndef __POCO_HTTP_REQ_H__
#define __POCO_HTTP_REQ_H__

#include <string>

class PocoHttpReq
{
public:
    PocoHttpReq();
    ~PocoHttpReq();

    // ·µ»Ø HTTP×´Ì¬Âë£»body Êä³öµ½ out_body
    static int Get(const std::string& url, std::string& out_body);
};

#endif // __POCO_HTTP_REQ_H__
