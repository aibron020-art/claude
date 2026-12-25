#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Small WebSocket client on top of WinHTTP (handles ws and wss, no extra libraries).
class Socket {
public:
    void start(std::string const& server);
    void stop();
    void send(std::string const& text);
    std::vector<std::string> poll();
    bool connected() const { return m_connected; }
    std::string status();

private:
    void run(std::string server);
    bool session(std::wstring const& host, unsigned short port, bool secure);
    void setStatus(std::string const& s);

    std::thread m_thread;
    std::mutex m_mutex, m_sendMutex;
    std::vector<std::string> m_inbox;
    std::string m_status = "not connected";
    std::atomic<bool> m_stop{false}, m_connected{false};
    void* m_ws = nullptr;
};
