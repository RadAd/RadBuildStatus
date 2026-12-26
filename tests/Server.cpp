#include "Server.h"

#include <WinSock2.h>
#include <WS2tcpip.h>
#include <stdexcept>

#pragma comment(lib, "Ws2_32.lib")

Server::Server(std::function<Response(const Request&)> handler)
    : m_handler(std::move(handler))
{
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        throw std::runtime_error("WSAStartup");
    m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int len = sizeof(address);
    if (m_socket == INVALID_SOCKET
        || bind(m_socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
        || listen(m_socket, SOMAXCONN) != 0
        || getsockname(m_socket, reinterpret_cast<sockaddr*>(&address), &len) != 0)
        throw std::runtime_error("Unable to start the server");
    m_port = ntohs(address.sin_port);
    m_thread = std::thread(&Server::Run, this);
}

Server::~Server()
{
    closesocket(m_socket);  // Ends accept
    m_thread.join();
    WSACleanup();
}

std::string Server::Url() const
{
    return "http://127.0.0.1:" + std::to_string(m_port);
}

int Server::Count(const std::string& path) const
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_requests.find(path);
    return it != m_requests.end() ? it->second.count : 0;
}

std::string Server::Headers(const std::string& path) const
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_requests.find(path);
    return it != m_requests.end() ? it->second.headers : std::string();
}

void Server::Run()
{
    for (;;)
    {
        const SOCKET client = accept(m_socket, nullptr, nullptr);
        if (client == INVALID_SOCKET)
            return;

        std::string text;
        char buf[4096];
        int len = 0;
        while (text.find("\r\n\r\n") == std::string::npos && (len = recv(client, buf, sizeof(buf), 0)) > 0)
            text.append(buf, len);

        // GET /path?query HTTP/1.1
        const size_t start = text.find(' ');
        const size_t end = text.find_first_of("? ", start + 1);
        if (start != std::string::npos && end != std::string::npos)
        {
            Request request;
            {
                const std::lock_guard<std::mutex> lock(m_mutex);
                Request& r = m_requests[text.substr(start + 1, end - start - 1)];
                r.path = text.substr(start + 1, end - start - 1);
                r.headers = text;
                ++r.count;
                request = r;
            }
            const Response response = m_handler(request);
            std::string reply = "HTTP/1.1 " + std::to_string(response.status) + (response.status == 200 ? " OK" : " Error")
                + "\r\nConnection: close\r\nContent-Length: " + std::to_string(response.body.size()) + "\r\n" + response.headers + "\r\n" + response.body;
            reply.resize(reply.size() - response.cut);
            for (size_t sent = 0; sent < reply.size(); )
            {
                const int n = send(client, reply.data() + sent, static_cast<int>(reply.size() - sent), 0);
                if (n <= 0)
                    break;
                sent += n;
            }
        }
        shutdown(client, SD_BOTH);
        closesocket(client);
    }
}
