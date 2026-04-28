#ifndef HTTPREQUEST_HPP
#define HTTPREQUEST_HPP

#include <iostream>
#include <string>
#include <map>
#include <sstream>
#include <cstdlib>
#include <algorithm> 
#include <ctime>
#include <fcntl.h>

class Server;

class HttpRequest {
    private :
        Server* _serverConfig;
        std::string _internalbuffer;
        std::string _method, _uri, _httpversion, _body;
        std::string _path, _queryString;
        std::map<std::string, std::string> _headers;
        size_t      _contentLength;
        int         _statusCode;
        bool        _chunked;

        enum State { REQUEST_LINE, HEADERS, BODY, CHUNKED_BODY, DONE, ERROR } _state;

        static const size_t MAX_HEADER_SIZE = 8192; // 8KB

        void _parse();
        void _handleRequestLine(const std::string& line);
        void _handleHeader(const std::string& line);
        void _parseChunkedBody();
        std::string _decodePercent(std::string uri);
        unsigned long _getMaxBodySize() const;

    public :
        HttpRequest() : _serverConfig(NULL), _contentLength(0), _statusCode(200), _chunked(false), _state(REQUEST_LINE) {}                                                                   
        bool feed(const std::string &data); 
        
        void setServerConfig(Server* server) { _serverConfig = server; }

        const std::string& getMethod() const { return _method; }
        const std::string& getUri() const { return _uri; };
        const std::string& getPath() const { return _path; };
        const std::string& getQueryString() const { return _queryString; };
        int getStatusCode() const { return _statusCode; };
        const std::string& getHttpVersion() const { return _httpversion; };
        const std::map<std::string, std::string>& getHeaders() const { return _headers; };
        const std::string& getBody() const { return _body; };
        bool isFinished() const { return _state == DONE; };
        bool hasError() const { return _state == ERROR; };
        size_t getContentLength() const { return _contentLength; };
        void setHeader(const std::string& key, const std::string& value);
};

std::string toLower(std::string s);

#endif