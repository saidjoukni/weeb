#ifndef SESSION_HPP
#define SESSION_HPP

#include "HttpRequest.hpp"
#include <map>
#include <string>
#include <ctime>

class Session {
private:
    std::map<std::string, std::map<std::string,std::string> > _sessions;
    std::map<std::string, time_t> _expiry;
    int _lifetime; // seconds (default 3600 = 1 hour)

public:
    Session() : _lifetime(3600) {}   // FIX: initialize _lifetime — was UB without this

    std::string startSession(const HttpRequest& req);     // returns session ID
    std::string extractSessionId(const HttpRequest& req) const;
    std::string buildSetCookieHeader(const std::string& id) const;
    void        set(const std::string& id, const std::string& key, const std::string& val);
    std::string get(const std::string& id, const std::string& key) const;
    void        destroy(const std::string& id);
    bool        exists(const std::string& id) const;
    void        cleanup(); // remove expired sessions
    void        setLifetime(int seconds) { _lifetime = seconds; }
};

#endif
