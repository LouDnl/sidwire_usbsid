#include "msid/RestGet.h"

#include "msid/Net.h"

#include <cctype>
#include <cstdlib>

namespace msid {

namespace {

int request (const char* method, const std::string& host, int port, const std::string& password,
             const std::string& path, std::string& body)
{
    sockaddr_in addr;
    if (! net::resolve (host, port, addr))
        return 0;
    auto s = net::open (SOCK_STREAM);
    if (s == net::kNone)
        return 0;
    net::setTimeouts (s, 2.0);
    if (net::connect (s, (sockaddr*) &addr, sizeof addr) != 0)
    {
        net::close (s);
        return 0;
    }
    std::string req = std::string (method) + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\n";
    if (! password.empty())
        req += "X-Password: " + password + "\r\n";
    if (std::string (method) != "GET")
        req += "Content-Length: 0\r\n";
    req += "Connection: close\r\n\r\n";
    net::send (s, req.data(), req.size());
    std::string resp;
    char buf[2048];
    for (long n; (n = net::recv (s, buf, sizeof buf)) > 0 && resp.size() < 65536;)
        resp.append (buf, (size_t) n);
    net::close (s);
    if (resp.size() < 12 || resp.rfind ("HTTP/", 0) != 0)
        return 0;
    auto hdrEnd = resp.find ("\r\n\r\n");
    body = hdrEnd == std::string::npos ? std::string() : resp.substr (hdrEnd + 4);
    return std::atoi (resp.substr (9, 3).c_str());
}

} // namespace

int httpGet (const std::string& host, int port, const std::string& password, const std::string& path,
             std::string& body)
{
    return request ("GET", host, port, password, path, body);
}

int httpPut (const std::string& host, int port, const std::string& password, const std::string& path,
             std::string& body)
{
    return request ("PUT", host, port, password, path, body);
}

std::string urlEncode (const std::string& s)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s)
    {
        if (std::isalnum (c) || c == '-' || c == '_' || c == '.' || c == '~')
            out += (char) c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string jsonString (const std::string& body, const std::string& key)
{
    auto k = body.find ("\"" + key + "\"");
    if (k == std::string::npos)
        return {};
    auto colon = body.find (':', k);
    auto q1 = colon == std::string::npos ? colon : body.find ('"', colon);
    auto q2 = q1 == std::string::npos ? q1 : body.find ('"', q1 + 1);
    if (q2 == std::string::npos)
        return {};
    return body.substr (q1 + 1, q2 - q1 - 1);
}

} // namespace msid
