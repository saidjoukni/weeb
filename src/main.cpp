#include "webserver.hpp"

bool g_server_running = true;

void signalHandler(int signum)
{
    (void)signum;
    std::cout << "\n" << COLOR_ORANGE << "[SERVER] Signal received! Initiating safe shutdown..." << COLOR_RESET << std::endl;
    g_server_running = false;
}
int main(int ac, char **av)
{
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, signalHandler);
    signal(SIGQUIT, signalHandler);
    
    if (ac == 2)
    {
        std::vector<Server> servers;
        ListenFdMap listenFdToServers;
        try
        {
            parsingConfigFile(av[1], servers);
            log("Settings loaded completely");
            startListenSocket(servers, listenFdToServers);
        }
        catch (const std::exception &e)
        {
            logError("Critical issue: " + std::string(e.what()));
            return 1;
        }
    }
    else
    {
        std::cerr << "Usage: " << av[0] << " [configuration file]\n";//change this 
        return 1;
    }
}