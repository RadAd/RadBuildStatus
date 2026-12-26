#pragma once
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct Request
{
    std::string path;       // Without the query
    std::string headers;
    int count;              // Times that this path has been requested, including this one
};

struct Response
{
    std::string body;
    int status = 200;
    std::string headers;    // Each ending with \r\n
    size_t cut = 0;         // Close the connection with this much of the body missing
};

// Answers HTTP requests on this computer
class Server
{
public:
    explicit Server(std::function<Response(const Request&)> handler);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    std::string Url() const;    // http://127.0.0.1:port
    int Count(const std::string& path) const;
    std::string Headers(const std::string& path) const; // Of the last request

private:
    void Run();

    std::function<Response(const Request&)> m_handler;
    uintptr_t m_socket;
    int m_port = 0;
    mutable std::mutex m_mutex;
    std::map<std::string, Request> m_requests;
    std::thread m_thread;
};
