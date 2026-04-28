#include "../webserver.hpp"

Session g_sessionManager;

static std::string stripPort(const std::string& host)
{
    size_t colon = host.find(':');
    if (colon == std::string::npos)
        return host;
    return host.substr(0, colon);
}

static std::string toLowerStr(const std::string& s)
{
    //convert all to lowrcase RFC rule
    std::string out = s;
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(out[i])));
    return out;
}
static Server* pickServerByHost(const std::vector<Server*>& candidates, const HttpRequest& req)
{
    if (candidates.empty())
        return NULL;

    const std::map<std::string, std::string>& headers = req.getHeaders();
    std::map<std::string, std::string>::const_iterator hostIt = headers.find("host");

    std::string cleanedHost;
    if (hostIt != headers.end())
        cleanedHost = toLowerStr(stripPort(hostIt->second));

    if (!cleanedHost.empty())
    {
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            std::vector<std::string>& names = candidates[i]->getservernames();
            for (size_t j = 0; j < names.size(); ++j)
            {
                if (toLowerStr(names[j]) == cleanedHost)
                    return candidates[i];
            }
        }
    }
    return candidates[0];
}

void setMapResponse(std::map<int, ClientInfo>& map, int fd, int fdepoll)
{
    ClientInfo& client = map[fd];

    client.selected = pickServerByHost(client.candidates, client.req);
    if (client.selected == NULL)
    {
        logError("No server candidate available for user: " + intToString(fd));
        closeClient(fd, map);
        return;
    }
    client.req.setServerConfig(client.selected);

    std::string seassionID = g_sessionManager.startSession(client.req);
    std::string cookieStr = g_sessionManager.buildSetCookieHeader(seassionID);
    HttpResponse response(client.req, *client.selected);
    response.setHeader("Set-Cookie", cookieStr);
    client.headers = response.buildResponse();
    client.body_path = response.getResponseFilePath();
    client.resp_read = 0;
    client.reqfile.close(); 

    struct epoll_event ch_ev;
    ch_ev.data.fd = fd;
    ch_ev.events = EPOLLOUT;
    epoll_ctl(fdepoll, EPOLL_CTL_MOD, fd, &ch_ev);
}

void handleClientRead(std::map<int, ClientInfo>& map, int fdepoll, int fd)
{
    char buffer[131072] = {0};
    ssize_t bytes_read = recv(fd, buffer, sizeof(buffer) - 1, 0);
    map[fd].cltime = time(0);

    if (bytes_read > 0)
    {
        if(!(map[fd].reqfile).is_open())
        {
            (map[fd].reqfile).open((map[fd].path).c_str(), std::ios::app);
            if(!(map[fd].reqfile).is_open())
            {
                logError("Failed to save incoming info for user: " + intToString(fd));
                closeClient(fd, map);
                return;
            }
        }
        
        (map[fd].reqfile).write(buffer, bytes_read);

        std::string chunk(buffer, bytes_read);
        map[fd].req.feed(chunk);

        if (map[fd].req.isFinished())
        {
            logSuccess("Finished reading incoming info for user: " + intToString(fd));
            setMapResponse(map, fd, fdepoll);
        }
        else if (map[fd].req.hasError())
        {
            logError("Issue understanding incoming info for user: " + intToString(fd));
            setMapResponse(map, fd, fdepoll);
        }
    }
    else if(bytes_read == 0)
    {
        logClose("User left quietly, ID: " + intToString(fd));
        closeClient(fd, map);
    }
}
