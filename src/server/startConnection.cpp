#include "../webserver.hpp"

void nonblocking(int fd)
{
    int nb = fcntl(fd, F_GETFL, 0);
    if(nb == -1)
        throw std::runtime_error("Failed to get rules for user " + intToString(fd));
    if(fcntl(fd, F_SETFL, nb | O_NONBLOCK) == -1)
        throw std::runtime_error("Failed to set rules for user " + intToString(fd));
}

void checkTimeouts(std::map<int, ClientInfo>& map)
{
    std::map<int, ClientInfo>::iterator it = map.begin();
    while (it != map.end())
    {
        if (time(NULL) - it->second.cltime > 10)
        {
            logWarning("⏳ User was silent too long, removing ID: " + intToString(it->first));
            close(it->first);
            std::remove(it->second.path.c_str());
            map.erase(it++);
        }
        else
            ++it;
    }
    g_sessionManager.cleanup();
}

void handleNewConnection(std::map<int, ClientInfo>& map, int fdepoll, int fd, const std::vector<Server*>& candidates)
{
    while(1)
    {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(fd, (struct sockaddr *)&client_addr, &client_len);
        if (client_fd < 0)
        {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            else
            {
                logError("Accept issue: " + intToString(errno));
                break;
            }
        }
        char client_ip[16];
        inet_ntop(AF_INET, &(client_addr.sin_addr), client_ip, 16);
        log("New user arrived: " + std::string(client_ip) + ":" + intToString(ntohs(client_addr.sin_port)) + " (ID: " + intToString(client_fd) + ")");

        nonblocking(client_fd);
        struct epoll_event newcl;
        newcl.data.fd = client_fd;
        newcl.events = EPOLLIN;
        epoll_ctl(fdepoll, EPOLL_CTL_ADD, client_fd, &newcl);

        ClientInfo client;
        std::stringstream ss;
        ss << "/tmp/request_" << client_fd << ".txt";
        client.path = ss.str();
        client.candidates = candidates;
        client.selected = NULL;
        client.cltime = time(0);
        if (!candidates.empty())
            client.req.setServerConfig(candidates[0]);
        map[client_fd] = client;
    }
}

void startConnection(ListenFdMap &listenFdToServers, int fdepoll)
{
    std::map<int , ClientInfo> map;
    int waitepoll;
    while (g_server_running)
    {
        struct epoll_event events[12];
        waitepoll = epoll_wait(fdepoll, events, 12, 5000);
        if (waitepoll == -1)
        {
            if (errno == EINTR) continue;
            logError("Main waiting loop failed");
            break;
        }
        for (int i = 0; i < waitepoll; ++i)
        {
            if (events[i].events & EPOLLIN)
            {
                ListenFdMap::iterator tmp = listenFdToServers.find(events[i].data.fd);
                if (tmp != listenFdToServers.end())
                    handleNewConnection(map, fdepoll, events[i].data.fd, tmp->second);
                else
                    handleClientRead(map, fdepoll, events[i].data.fd);
            }
            if ((events[i].events & EPOLLOUT) && map.find(events[i].data.fd) != map.end())
                handleClientWrite(map, events[i].data.fd);
        }
        checkTimeouts(map);
    }
    cleanupAndExit(map, fdepoll, listenFdToServers);
}


void startListenSocket(std::vector<Server> &servers, ListenFdMap &listenFdToServers)
{
    int fdepoll, fd, opt;
    std::map<std::string, int> endpointToFd;

    fdepoll = epoll_create(1);
    if(fdepoll == -1)
        throw std::runtime_error("Failed to build main organizer");
    for (size_t i = 0; i < servers.size(); i++)
    {
        std::string endpoint = servers[i].gethost() + ":" + intToString(servers[i].getport());
        std::map<std::string, int>::iterator found = endpointToFd.find(endpoint);

        if (found != endpointToFd.end())
        {
            listenFdToServers[found->second].push_back(&servers[i]);
            log("Additional virtual host ready on " + endpoint);
            continue;
        }
        fd = socket(AF_INET, SOCK_STREAM, 0);
        opt = 1;
        if (fd == -1)
            throw std::runtime_error("Failed to build entrance");
        if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0)
        {
            close(fd);
            throw std::runtime_error("Failed to configure entrance rules");
        }
        nonblocking(fd);

        struct sockaddr_in address;
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = inet_addr((servers[i].gethost()).c_str());
        address.sin_port = htons(servers[i].getport());
        if (bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0)
        {
            close(fd);
            throw std::runtime_error("Failed to attach entrance to " + endpoint);
        }
        if (listen(fd, 10) < 0)
        {
            close(fd);
            throw std::runtime_error("Failed to listen at entrance");
        }
        struct epoll_event ev;
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        epoll_ctl(fdepoll, EPOLL_CTL_ADD, fd, &ev);

        endpointToFd[endpoint] = fd;
        listenFdToServers[fd].push_back(&servers[i]);
        log("Ready for users on " + endpoint);
    }
    startConnection(listenFdToServers, fdepoll);
}
