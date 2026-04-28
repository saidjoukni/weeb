#ifndef HTTPRESPONSE_HPP
#define HTTPRESPONSE_HPP

#include <string>
#include <map>
#include <vector>
#include <iostream>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h> 
#include <stdlib.h>
#include <time.h>

#include "HttpRequest.hpp"
#include "../config/Server.hpp"   // Make sure this path matches your folders
#include "../config/Location.hpp" // Make sure this path matches your folders

class Server;
class Location;
class CGI;

class HttpResponse 
{
    private:
        std::string _httpversion;
        HttpRequest _request;
        Server&     _server;   
        Location* _location;  
        int         _statusCode;
        std::string _reasonPhrase;
        std::string _body;
        std::map<std::string, std::string> _headers;
        std::map<int, std::string>         _statusMap;
        std::string _contentType;
        std::string _contentLength;
        
        // This remembers the path of large files so we can send them piece by piece
        std::string responseFilePath; 

        bool        _isMethodAllowed(const std::string& method);
        void        _loadErrorPage();                             
        std::string _generateAutoindex(const std::string& path); 
        std::string _buildFullPath();
        void        _matchLocation();                           
        bool        _isCgiFile(const std::string& path);
        bool        _runCgi(CGI& cgi, bool writeBody);
        void        _applyCgiHeaders(const std::map<std::string, std::string>& cgiHeaders);

    public:
        HttpResponse(HttpRequest req, Server& srv);
        
        void sethttpversion(std::string httpversion);
        void setreasonPhrase();
        void fill_statusmap();
        void setContentType(const std::string& path);
        void setContentLength(size_t value); // Changed to size_t to match the .cpp file
        
        void readfile(std::string& path);
        void handleGet();    
        void handlePost();   
        void handleDelete(); 

        std::string buildResponse();
        std::string generateFinalResponse();
        std::string getResponseFilePath() const;
        void setHeader(const std::string& key, const std::string& value);
};

#endif
