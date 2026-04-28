#include "HttpRequest.hpp"
#include "../config/Server.hpp"
#include "../config/Location.hpp"

std::string toLower(std::string s) 
{
    for (size_t i = 0; i < s.length(); i++)
        s[i] = std::tolower(s[i]);
    return s;
}

std::string trim(const std::string& s) 
{
    std::string::size_type start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) 
        return "";
    std::string::size_type end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string HttpRequest::_decodePercent(std::string uri)
{
    std::string result;
    for (size_t i = 0; i < uri.length(); i++) 
    {
        if (uri[i] == '%' && i + 2 < uri.length()) 
        {
            std::string hex = uri.substr(i + 1, 2);
            char decodedChar = static_cast<char>(std::strtol(hex.c_str(), NULL, 16));
            result += decodedChar;
            i += 2;
        } 
        else 
        {
            result += uri[i];
        }
    }
    return result;
}


void HttpRequest::_handleHeader(const std::string& line) 
{
    size_t pos = line.find(":");
    if (pos == std::string::npos) 
    {
        _state = ERROR; _statusCode = 400;
        return;
    }
    std::string key = toLower(trim(line.substr(0, pos)));
    std::string value = trim(line.substr(pos + 1));
    _headers[key] = value;
}


void HttpRequest::_handleRequestLine(const std::string& line) 
{
    std::stringstream ss(line);
    std::string m, u, v, extra;

    if (!(ss >> m >> u >> v) || (ss >> extra)) 
    {
        _statusCode = 400; 
        _state = ERROR; 
        return;
    }

    if (m != "GET" && m != "POST" && m != "DELETE") 
    {
        _statusCode = 501; 
        _state = ERROR; 
        return;
    }

    if (u.compare(0, 7, "http://") == 0) 
    {
        size_t pos = u.find('/', 7);
        u = (pos != std::string::npos) ? u.substr(pos) : "/";
    }

    if (u.empty() || u[0] != '/') 
    {
        _statusCode = 400; 
        _state = ERROR; 
        return;
    }
    
    if (v != "HTTP/1.0" && v != "HTTP/1.1") 
    {
        _statusCode = 400; 
        _state = ERROR; 
        return;
    }

    u = _decodePercent(u);

    if (u.find("/../") != std::string::npos || (u.length() >= 3 && u.compare(u.length() - 3, 3, "/..") == 0)) 
    {
        _statusCode = 400; 
        _state = ERROR;
        return;
    }
    
    _method = m; 
    _uri = u; 
    _httpversion = v;

    size_t qpos = _uri.find('?');
    if (qpos != std::string::npos) {
        _path = _uri.substr(0, qpos);
        _queryString = _uri.substr(qpos + 1);
    } else {
        _path = _uri;
        _queryString = "";
    }

    _state = HEADERS;
}

void HttpRequest::_parse() 
{
    while (_state != DONE && _state != ERROR) 
    {
        if (_state == REQUEST_LINE || _state == HEADERS) 
        {
            size_t pos = _internalbuffer.find("\r\n");
            if (pos == std::string::npos) 
            {
                if (_internalbuffer.size() > MAX_HEADER_SIZE) 
                {
                    _state = ERROR; 
                    _statusCode = 400;
                }
                break;
            }
            std::string line = _internalbuffer.substr(0, pos);
            _internalbuffer.erase(0, pos + 2);

            if (_state == REQUEST_LINE) 
            {
                _handleRequestLine(line);
            } 
            else if (_state == HEADERS) 
            {
                if (line.empty()) 
                {
                    if (_httpversion == "HTTP/1.1" && _headers.find("host") == _headers.end()) 
                    {
                        _state = ERROR; 
                        _statusCode = 400;
                    } 
                    else if (_headers.count("transfer-encoding") 
                             && toLower(_headers["transfer-encoding"]) == "chunked")
                    {
                        _chunked = true;
                        _state = CHUNKED_BODY;
                    }
                    else if (_headers.count("content-length")) 
                    {
                        _contentLength = std::strtoul(_headers["content-length"].c_str(), NULL, 10);
                        _state = (_contentLength > _getMaxBodySize()) ? ERROR : BODY;
                        if (_state == ERROR) 
                        _statusCode = 413; // Payload Too Large
                    } 
                    else if (_method == "POST") 
                    {
                        _state = ERROR; 
                        _statusCode = 400;
                    } 
                    else 
                    {
                        _state = DONE;
                    }
                } 
                else 
                {
                    _handleHeader(line);
                }
            }
        }
        else if (_state == BODY) 
        {
            if (_internalbuffer.size() < _contentLength) break;
            _body = _internalbuffer.substr(0, _contentLength);
            _internalbuffer.erase(0, _contentLength);
            _state = DONE;
        }
        else if (_state == CHUNKED_BODY)
        {
            _parseChunkedBody();
            break;
        }
    }
}

void HttpRequest::_parseChunkedBody()
{
    while (_state == CHUNKED_BODY)
    {
        size_t pos = _internalbuffer.find("\r\n");
        if (pos == std::string::npos)
            return;

        std::string sizeLine = _internalbuffer.substr(0, pos);
        char *endptr = NULL;
        unsigned long chunkSize = std::strtoul(sizeLine.c_str(), &endptr, 16);

        if (endptr == sizeLine.c_str())
        {
            _statusCode = 400;
            _state = ERROR;
            return;
        }

        if (chunkSize == 0)
        {
            // Terminal chunk: consume "0\r\n\r\n"
            if (_internalbuffer.size() < pos + 4)
                return; // need more data for trailing CRLF
            _internalbuffer.erase(0, pos + 4);
            _contentLength = _body.size();
            _state = DONE;
            return;
        }

        // Need: sizeLine + CRLF + chunkData + CRLF
        if (_internalbuffer.size() < pos + 2 + chunkSize + 2)
            return; // need more data

        _body.append(_internalbuffer, pos + 2, chunkSize);
        _internalbuffer.erase(0, pos + 2 + chunkSize + 2);

        if (_body.size() > _getMaxBodySize())
        {
            _statusCode = 413;
            _state = ERROR;
            return;
        }
    }
}

bool HttpRequest::feed(const std::string &data) 
{
    _internalbuffer += data;
    
    // this is for https request 
    if (_state == REQUEST_LINE && !_internalbuffer.empty()) 
    {
        if (_internalbuffer[0] < 'A' || _internalbuffer[0] > 'Z') 
        {
            _statusCode = 400;
            _state = ERROR;
            return true;
        }
    }
    _parse();
    return (_state == DONE || _state == ERROR);
}

void HttpRequest::setHeader(const std::string& key, const std::string& value) {
    std::string lowerKey = key;
    for (size_t i = 0; i < lowerKey.length(); ++i) {
        lowerKey[i] = std::tolower(static_cast<unsigned char>(lowerKey[i]));
    }
    _headers[lowerKey] = value;
}

unsigned long HttpRequest::_getMaxBodySize() const
{
    if (!_serverConfig) 
        return 1048576; 

    return _serverConfig->getmaxBody();
}