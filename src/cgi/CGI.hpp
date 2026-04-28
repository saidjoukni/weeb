#ifndef CGI_HPP
#define CGI_HPP

#include <map>
#include <string>
#include <vector>
#include <ctime>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
class HttpRequest;
class Server;
class Location;

class CGI {
private:
    std::map<std::string, std::string> _envVars;   
    std::string _scriptPath;                       
    std::string _interpreterPath;                  
    std::string _body;                             
    int _inputPipe[2];                             
    int _outputPipe[2];                            
    pid_t _pid;                                    
    int _exitStatus;                               
    int _timeout;                                  
    std::string _rawOutput;                        
    std::map<std::string, std::string> _cgiHeaders;
    std::string _responseBody;                     
    time_t _startTime;

    CGI(const CGI& other);
    CGI& operator=(const CGI& other);

public:
    CGI();
    ~CGI();
    
    // Configuration
    void setScriptPath(const std::string& path);
    void setInterpreter(const std::string& interpreter);
    void setRequestBody(const std::string& body);
    void setTimeout(int seconds);
    
    // Environment
    void buildEnvironment(const HttpRequest& req, Server& srv, Location& loc);
    void addEnvVar(const std::string& key, const std::string& value);
    
    // Non-Blocking execution API for the Poller/event loop
    bool startCGI();                // Forks and sets up pipes. Returns false on failure.
    int getReadFd() const;          // Returns the FD to read CGI output from
    int getWriteFd() const;         // Returns the FD to write the POST body to
    pid_t getPid() const;           // Returns the child process PID
    
    // IO Methods (Called when Poller says FD is ready)
    ssize_t writeBodyChunk();       // Write piece of _body to CGI. Returns bytes written or -1.
    ssize_t readOutputChunk();      // Read output from CGI. Returns bytes read, 0 on EOF, or -1.
    
    // Check if process finished
    bool isDone();
    void killCGI();
    bool checkTimeout();

    // Standard API
    void parseOutput();                                // Separate headers from body (call after isDone)
    std::string getOutput() const;                      // Parsed body only
    std::string getRawOutput() const;                   // Full output with headers
    std::map<std::string, std::string> getHeaders();    // Parsed CGI headers
    int getExitStatus() const;
    
private:
    // Internal helpers
    void _setupPipes();
    void _closePipes();
    void _executeChild();
    char** _envToArray();
    void _freeEnvArray(char** env);
};

#endif
