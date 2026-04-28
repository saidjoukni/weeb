#include "CGI.hpp"
#include <unistd.h>
#include <cstring>
#include <sstream>
#include <csignal>
#include <iostream>
#include <cerrno>
#include <ctime>
#include <sys/wait.h>
#include <stdexcept>
#include "Server.hpp"
#include "Location.hpp"
#include "HttpRequest.hpp"

static std::string _getHeaderValue(const HttpRequest& req, const std::string& key) {
    const std::map<std::string, std::string>& headers = req.getHeaders();
    std::map<std::string, std::string>::const_iterator it = headers.find(key);
    if (it == headers.end())
        return "";
    return it->second;
}

static std::string _toHttpEnvKey(const std::string& headerName) {
    std::string result = "HTTP_";
    for (size_t i = 0; i < headerName.size(); ++i) {
        char c = headerName[i];
        if (c == '-')
            result += '_';
        else if (c >= 'a' && c <= 'z')
            result += static_cast<char>(c - 32);
        else
            result += c;
    }
    return result;
}

CGI::CGI() : _pid(-1), _exitStatus(-1), _timeout(30), _startTime(0) {
    _inputPipe[0] = _inputPipe[1] = -1;
    _outputPipe[0] = _outputPipe[1] = -1;
}

CGI::~CGI() {
    _closePipes();
    killCGI();
}

void CGI::setScriptPath(const std::string& path) { _scriptPath = path; }
void CGI::setInterpreter(const std::string& interpreter) { _interpreterPath = interpreter; }
void CGI::setRequestBody(const std::string& body) { _body = body; }
void CGI::setTimeout(int seconds) { _timeout = seconds; }

void CGI::buildEnvironment(const HttpRequest& req, Server& srv, Location& loc) {
    _envVars.clear();

    std::string uri = req.getUri();
    std::string path = uri;
    std::string query;
    size_t qPos = uri.find('?');
    if (qPos != std::string::npos) {
        path = uri.substr(0, qPos);
        query = uri.substr(qPos + 1);
    }

    if (path.empty())
        path = "/";

    std::ostringstream portStream;
    portStream << srv.getport();

    _envVars["GATEWAY_INTERFACE"] = "CGI/1.1";
    _envVars["SERVER_SOFTWARE"] = "webserv/1.0";
    _envVars["SERVER_PROTOCOL"] = req.getHttpVersion().empty() ? "HTTP/1.1" : req.getHttpVersion();
    _envVars["SERVER_NAME"] = (srv.getservernames())[0];
    _envVars["SERVER_PORT"] = portStream.str();

    _envVars["REQUEST_METHOD"] = req.getMethod();
    _envVars["REQUEST_URI"] = uri;
    _envVars["QUERY_STRING"] = query;
    _envVars["PATH_INFO"] = path;

    std::string docRoot = loc.getroot().empty() ? srv.getroot() : loc.getroot();
    _envVars["DOCUMENT_ROOT"] = docRoot;
    _envVars["SCRIPT_NAME"] = path;
    _envVars["SCRIPT_FILENAME"] = _scriptPath.empty() ? (docRoot + path) : _scriptPath;

    std::string contentType = _getHeaderValue(req, "content-type");
    std::string contentLength = _getHeaderValue(req, "content-length");
    if (contentLength.empty()) {
        std::ostringstream lenStream;
        lenStream << _body.size();
        contentLength = lenStream.str();
    }

    _envVars["CONTENT_TYPE"] = contentType;
    _envVars["CONTENT_LENGTH"] = contentLength;
    _envVars["REDIRECT_STATUS"] = "200";
    _envVars["REMOTE_ADDR"] = "127.0.0.1";
    _envVars["REMOTE_HOST"] = "127.0.0.1";

    const std::map<std::string, std::string>& headers = req.getHeaders();
    for (std::map<std::string, std::string>::const_iterator it = headers.begin(); it != headers.end(); ++it)
        _envVars[_toHttpEnvKey(it->first)] = it->second;
}

void CGI::addEnvVar(const std::string& key, const std::string& value) {
    _envVars[key] = value;
}

void CGI::_setupPipes() {
    if (pipe(_inputPipe) == -1 || pipe(_outputPipe) == -1) {
        throw std::runtime_error("Failed to create CGI pipes");
    }
    fcntl(_outputPipe[0], F_SETFL, O_NONBLOCK);
    fcntl(_inputPipe[1],  F_SETFL, O_NONBLOCK);
}

void CGI::_closePipes() {
    if (_inputPipe[0]  != -1) { close(_inputPipe[0]);  _inputPipe[0] = -1; }
    if (_inputPipe[1]  != -1) { close(_inputPipe[1]);  _inputPipe[1] = -1; }
    if (_outputPipe[0] != -1) { close(_outputPipe[0]); _outputPipe[0] = -1; }
    if (_outputPipe[1] != -1) { close(_outputPipe[1]); _outputPipe[1] = -1; }
}

char** CGI::_envToArray() {
    char** env = new char*[_envVars.size() + 1];
    int i = 0;
    for (std::map<std::string, std::string>::const_iterator it = _envVars.begin(); it != _envVars.end(); ++it) {
        std::string envVar = it->first + "=" + it->second;
        env[i] = new char[envVar.size() + 1];
        std::strcpy(env[i], envVar.c_str());
        i++;
    }
    env[i] = NULL;
    return env;
}

void CGI::_freeEnvArray(char** env) {
    if (env) {
        for (int i = 0; env[i] != NULL; i++) delete[] env[i];
        delete[] env;
    }
}

void CGI::_executeChild() {
    if (dup2(_inputPipe[0], STDIN_FILENO) == -1)   _exit(1);
    if (dup2(_outputPipe[1], STDOUT_FILENO) == -1) _exit(1);
    _closePipes();

    for (int fd = 3; fd < 1024; fd++) close(fd);

    char** env = _envToArray();
    char* const args[] = {const_cast<char*>(_interpreterPath.c_str()), const_cast<char*>(_scriptPath.c_str()), NULL};
    execve(_interpreterPath.c_str(), args, env);
    _freeEnvArray(env);
    _exit(1);
}

bool CGI::startCGI() {
    if (_scriptPath.empty() || _interpreterPath.empty()) return false;
    _rawOutput.clear();
    _responseBody.clear();
    _cgiHeaders.clear();
    _exitStatus = -1;
    _setupPipes();
    _startTime = time(NULL);
    _pid = fork();
    if (_pid == -1) return false;
    if (_pid == 0) _executeChild();
    
    // Parent keeps write-end of input pipe and read-end of output pipe
    close(_inputPipe[0]);  _inputPipe[0]  = -1;
    close(_outputPipe[1]); _outputPipe[1] = -1;
    return true;
}

int CGI::getReadFd() const { return _outputPipe[0]; }
int CGI::getWriteFd() const { return _inputPipe[1]; }
pid_t CGI::getPid() const { return _pid; }

ssize_t CGI::writeBodyChunk() {
    if (_inputPipe[1] == -1)
        return 0;
    if (_body.empty()) {
        close(_inputPipe[1]);
        _inputPipe[1] = -1;
        return 0;
    }
    ssize_t bytes = write(_inputPipe[1], _body.c_str(), _body.size());
    if (bytes > 0)
        _body.erase(0, bytes);
    else if (bytes == -1 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        return 0;
    else if (bytes == -1) {
        // Fatal error (e.g., EPIPE)
        close(_inputPipe[1]);
        _inputPipe[1] = -1;
        return -1;
    }
    if (_body.empty()) {
        close(_inputPipe[1]);
        _inputPipe[1] = -1;
    }
    return bytes;
}

ssize_t CGI::readOutputChunk() {
    if (_outputPipe[0] == -1) return 0;
    char buffer[4096];
    ssize_t bytes = read(_outputPipe[0], buffer, sizeof(buffer));
    if (bytes > 0) _rawOutput.append(buffer, bytes);
    else if (bytes == 0) {
        close(_outputPipe[0]);
        _outputPipe[0] = -1;
    }
    return bytes;
}

bool CGI::isDone() {
    if (_pid <= 0) return true;
    int status;
    pid_t res = waitpid(_pid, &status, WNOHANG);
    if (res == _pid) {
        _exitStatus = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        _pid = -1;
        return true;
    }
    return false;
}

bool CGI::checkTimeout() {
    if (_pid > 0 && (time(NULL) - _startTime) >= _timeout) {
        killCGI();
        return true;
    }
    return false;
}

void CGI::killCGI() {
    if (_pid > 0) {
        kill(_pid, SIGKILL);
        waitpid(_pid, NULL, WNOHANG);
        _pid = -1;
    }
}

void CGI::parseOutput() {
    _cgiHeaders.clear();
    _responseBody.clear();

    size_t sep = _rawOutput.find("\r\n\r\n");
    size_t skip = 4;
    if (sep == std::string::npos) { sep = _rawOutput.find("\n\n"); skip = 2; }
    
    if (sep == std::string::npos) {
        _responseBody = _rawOutput;
        return;
    }

    std::string headerBlock = _rawOutput.substr(0, sep);
    _responseBody = _rawOutput.substr(sep + skip);

    std::istringstream stream(headerBlock);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line[line.size()-1] == '\r') line.erase(line.size()-1);
        size_t colon = line.find(": ");
        if (colon != std::string::npos)
            _cgiHeaders[line.substr(0, colon)] = line.substr(colon + 2);
    }
}

std::string CGI::getOutput() const { return _responseBody; }
std::string CGI::getRawOutput() const { return _rawOutput; }
std::map<std::string, std::string> CGI::getHeaders() { return _cgiHeaders; }
int CGI::getExitStatus() const { return _exitStatus; }
