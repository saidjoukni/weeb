#include "../cgi/CGI.hpp"
#include "../cgi/Session.hpp"
#include <sstream>
#include "HttpResponse.hpp"
#include <cstdio>
#include <cctype>
#include <cerrno>

bool parseStatusHeader(const std::string& statusLine, int& code)
{
    std::istringstream iss(statusLine);
    int parsed = 0;
    if (!(iss >> parsed))
        return false;
    if (parsed < 100 || parsed > 599)
        return false;
    code = parsed;
    return true;
}

HttpResponse::HttpResponse(HttpRequest req, Server& srv) 
    : _request(req), _server(srv), _location(NULL), _statusCode(200)
{
    fill_statusmap();
    _matchLocation(); 
}

std::string HttpResponse::getResponseFilePath() const
{
    return responseFilePath;
}

void HttpResponse::sethttpversion(std::string httpversion) 
{
    _httpversion = httpversion;
}

void HttpResponse::setHeader(const std::string& key, const std::string& value){
    _headers[key] = value;
}

void HttpResponse::setContentLength(size_t value)
{
    std::stringstream ss;
    ss << value;
    _contentLength = ss.str();
}

void HttpResponse::_applyCgiHeaders(const std::map<std::string, std::string>& cgiHeaders)
{
    bool hasContentType = false;

    for (std::map<std::string, std::string>::const_iterator it = cgiHeaders.begin(); it != cgiHeaders.end(); ++it)
    {
        const std::string lowerKey = toLower(it->first);
        if (lowerKey == "status")
        {
            int parsedStatus = 0;
            if (!parseStatusHeader(it->second, parsedStatus))
            {
                _statusCode = 500;
                return;
            }
            _statusCode = parsedStatus;
        }
        else if (lowerKey == "content-type")
        {
            _contentType = it->second;
            hasContentType = true;
        }
        else if (lowerKey == "content-length")
        {
            continue;
        }
        else
        {
            _headers[it->first] = it->second;
        }
    }

    if (!hasContentType)
        _contentType = "text/html";

    setContentLength(_body.size());
}

bool HttpResponse::_runCgi(CGI& cgi, bool writeBody)
{
    if (!cgi.startCGI())
    {
        _statusCode = 500;
        return false;
    }

    while (true)
    {
        if (cgi.checkTimeout())
        {
            _statusCode = 504;
            return false;
        }

        if (writeBody && cgi.writeBodyChunk() == -1)
        {
            _statusCode = 500;
            return false;
        }

        ssize_t readBytes = cgi.readOutputChunk();
        if (readBytes < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
        {
            _statusCode = 500;
            return false;
        }

        if (cgi.isDone())
            break;
    }

    while (true)
    {
        ssize_t bytes = cgi.readOutputChunk();
        if (bytes > 0)
            continue;
        if (bytes == 0)
            break;
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            break;
        if (bytes < 0)
        {
            _statusCode = 500;
            return false;
        }
    }

    if (cgi.getExitStatus() != 0)
    {
        _statusCode = 500;
        return false;
    }

    cgi.parseOutput();
    _body = cgi.getOutput();
    _statusCode = 200;
    _applyCgiHeaders(cgi.getHeaders());
    return (_statusCode < 500);
}

void HttpResponse::handleGet() 
{
    const std::string path = _request.getPath();

    std::string fullPath = _buildFullPath();
    struct stat fileInfo;

    if (stat(fullPath.c_str(), &fileInfo) != 0) {
        _statusCode = 404; 
        return;
    }

    if (_location != NULL && !_location->getcgipass().empty()) 
    {
        if (_isCgiFile(fullPath)) 
        {
            CGI cgi;
            cgi.setScriptPath(fullPath);
            std::string ext = fullPath.substr(fullPath.find_last_of("."));
            cgi.setInterpreter(_location->getcgipass()[ext]);
            cgi.buildEnvironment(_request, _server, *_location);
            cgi.setTimeout(5);
            _runCgi(cgi, false);
            return;
        }
    }
    
    if (S_ISDIR(fileInfo.st_mode)) 
    {
        std::vector<std::string> indices;
        
        if (_location != NULL) 
            indices = _location->getindex();
        else 
            indices = _server.getindex();

        bool indexFound = false;

        for (size_t i = 0; i < indices.size(); ++i) 
        {
            std::string indexPath = fullPath;
            if (fullPath[fullPath.length() - 1] != '/') 
                indexPath += "/";
            indexPath += indices[i];

            if (access(indexPath.c_str(), R_OK) == 0) 
            {
                readfile(indexPath);      
                setContentType(indexPath); 
                indexFound = true;
                break;                    
            }
        }
        
        if (!indexFound) 
        {
            if (_location && _location->getautoindex())
            {
                _body = _generateAutoindex(fullPath);
                if (_body.empty()) 
                {
                    _statusCode = 403; 
                }
                else 
                {
                    _statusCode = 200;
                    _contentType = "text/html";
                    setContentLength(_body.length());
                }
            }
            else 
            {
                _statusCode = 403;
            }
        }
    } 
    else 
    {
        readfile(fullPath);
        setContentType(fullPath);
    }
}

void HttpResponse::handlePost()
{
    // 1 - Check body size FIRST, before CGI or anything else!
    if (_request.getBody().length() > _server.getmaxBody()) 
    {
        _statusCode = 413; 
        return;
    }

    //check loging system
    const std::string path = _request.getPath();

    if (_location != NULL && !_location->getcgipass().empty()) {
        std::string fullPath = _buildFullPath();
        if (_isCgiFile(fullPath)) {
            CGI cgi;
            cgi.setScriptPath(fullPath);
            std::string ext = fullPath.substr(fullPath.find_last_of("."));
            cgi.setInterpreter(_location->getcgipass()[ext]);
            cgi.buildEnvironment(_request, _server, *_location);
            cgi.setRequestBody(_request.getBody());
            cgi.setTimeout(5);
            _runCgi(cgi, true);
            return;
        }
    }

    std::string uploadDir;
    if (_location != NULL && !_location->getuploadstore().empty()) 
        uploadDir = _location->getuploadstore();
    else 
        uploadDir = _server.getroot() + "/uploads";

    std::string fileName = _request.getPath().substr(_request.getPath().find_last_of("/") + 1);
    if (fileName.empty() || fileName == " ") fileName = "uploaded_file.bin";
    
    std::string fileData = _request.getBody();

    // Parse multipart/form-data
    std::map<std::string, std::string> headers = _request.getHeaders();
    std::map<std::string, std::string>::const_iterator it = headers.find("content-type");
    if (it != headers.end() && it->second.find("multipart/form-data") != std::string::npos) {
        size_t bPos = it->second.find("boundary=");
        if (bPos != std::string::npos) {
            std::string boundary = "--" + it->second.substr(bPos + 9);
            size_t startBoundary = fileData.find(boundary);
            if (startBoundary != std::string::npos) {
                size_t headerEnd = fileData.find("\r\n\r\n", startBoundary);
                if (headerEnd != std::string::npos) {
                    std::string partHeaders = fileData.substr(startBoundary, headerEnd - startBoundary);
                    
                    // Extract real filename from part headers
                    size_t fnPos = partHeaders.find("filename=\"");
                    if (fnPos != std::string::npos) {
                        size_t fnEnd = partHeaders.find("\"", fnPos + 10);
                        if (fnEnd != std::string::npos) {
                            std::string extractedName = partHeaders.substr(fnPos + 10, fnEnd - fnPos - 10);
                            if (!extractedName.empty()) {
                                fileName = extractedName;
                            }
                        }
                    }

                    // Extract the pure binary data chunk
                    size_t dataStart = headerEnd + 4;
                    // Find the end boundary to trim trailing data
                    size_t dataEnd = fileData.find("\r\n" + boundary, dataStart);
                    if (dataEnd != std::string::npos) {
                        fileData = fileData.substr(dataStart, dataEnd - dataStart);
                    }
                }
            }
        }
    }

    std::string fullPath = uploadDir + "/" + fileName;

    std::ofstream file(fullPath.c_str(), std::ios::out | std::ios::binary);
    if (!file.is_open()) 
    { 
        _statusCode = 500; 
        return; 
    }

    file.write(fileData.c_str(), fileData.length());
    file.close();
    
    _statusCode = 201; 
    _body = "<html><body><h1>File Created Successfully!</h1></body></html>";
    _contentType = "text/html";
    setContentLength(_body.length());
}

void HttpResponse::handleDelete() 
{
    std::string fullPath = _buildFullPath();
    struct stat fileInfo;

    if (stat(fullPath.c_str(), &fileInfo) != 0) 
    { 
        _statusCode = 404; 
        return; 
    }

    if (S_ISDIR(fileInfo.st_mode)) 
    { 
        _statusCode = 403; 
        return; 
    } 

    if (std::remove(fullPath.c_str()) == 0) 
    {
        _statusCode = 204;
        _body = "";
        setContentLength(0);
    }
    else 
        _statusCode = 500;
}

std::string HttpResponse::generateFinalResponse()
{
    // 1. Ensure the reason phrase (e.g., "OK", "Not Found") is always set
    setreasonPhrase();

    // Force HTTP/1.0 for all responses
    _httpversion = "HTTP/1.0"; 
    
    std::string response = _httpversion + " " + intToString(_statusCode) + " " + _reasonPhrase + "\r\n";
    
    // Add standard headers
    if (!_contentType.empty())
        response += "Content-Type: " + _contentType + "\r\n";
    if (!_contentLength.empty())
        response += "Content-Length: " + _contentLength + "\r\n";
    
    // 2. Loop through and add any custom headers (like 'Location' for redirects)
    for (std::map<std::string, std::string>::iterator it = _headers.begin(); it != _headers.end(); ++it) {
        response += it->first + ": " + it->second + "\r\n";
    }

    // HTTP/1.0 requires connections to be closed after the response
    response += "Connection: close\r\n";
    
    response += "\r\n"; // End of headers
    
    // 3. Append the in-memory body (for autoindex, error pages, etc.)
    if (!_body.empty()) {
        response += _body;
    }
    return response;
}

std::string HttpResponse::buildResponse() 
{
    if (_request.hasError()) 
    {
        _statusCode = _request.getStatusCode();
        _loadErrorPage();
        return generateFinalResponse();
    }

    if (_location != NULL && _location->getredirection().first != 0) 
    {
        _statusCode = _location->getredirection().first; 
        _headers["Location"] = _location->getredirection().second;
        return generateFinalResponse();
    }

    if (!_isMethodAllowed(_request.getMethod())) {
        _statusCode = 405; 
    } 
    else {
        if (_request.getMethod() == "GET") 
            handleGet();
        else if (_request.getMethod() == "POST") 
            handlePost();
        else if (_request.getMethod() == "DELETE") 
            handleDelete();
        else
            _statusCode = 501; 
    }

    if (_statusCode >= 400 && _body.empty()) 
        _loadErrorPage();
    return generateFinalResponse();
}
