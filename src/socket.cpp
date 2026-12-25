#include <windows.h>
#include <winhttp.h>
#include "socket.hpp"

void Socket::setStatus(std::string const& s) {
    std::lock_guard lock(m_mutex);
    m_status = s;
}

std::string Socket::status() {
    std::lock_guard lock(m_mutex);
    return m_status;
}

void Socket::start(std::string const& server) {
    this->stop();
    m_stop = false;
    m_thread = std::thread([this, server] { this->run(server); });
}

void Socket::stop() {
    m_stop = true;
    {
        std::lock_guard lock(m_sendMutex);
        if (m_ws) {
            WinHttpCloseHandle(m_ws);  // unblocks the receive call
            m_ws = nullptr;
        }
    }
    if (m_thread.joinable()) m_thread.join();
    m_connected = false;
}

void Socket::send(std::string const& text) {
    std::lock_guard lock(m_sendMutex);
    if (!m_ws || !m_connected) return;
    WinHttpWebSocketSend(m_ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
        const_cast<char*>(text.data()), static_cast<DWORD>(text.size()));
}

std::vector<std::string> Socket::poll() {
    std::lock_guard lock(m_mutex);
    std::vector<std::string> out;
    out.swap(m_inbox);
    return out;
}

void Socket::run(std::string server) {
    bool secure = server.find("archipelago.gg") != std::string::npos;
    if (server.rfind("wss://", 0) == 0) { secure = true; server.erase(0, 6); }
    else if (server.rfind("ws://", 0) == 0) { secure = false; server.erase(0, 5); }

    unsigned short port = 38281;
    if (auto colon = server.rfind(':'); colon != std::string::npos) {
        int parsed = std::atoi(server.c_str() + colon + 1);
        if (parsed > 0 && parsed < 65536) port = static_cast<unsigned short>(parsed);
        server.erase(colon);
    }
    std::wstring host(server.begin(), server.end());

    while (!m_stop) {
        this->setStatus("connecting...");
        if (!this->session(host, port, secure) && !m_stop) this->setStatus("connection failed, retrying");
        m_connected = false;
        for (int i = 0; i < 50 && !m_stop; ++i) Sleep(100);
    }
}

bool Socket::session(std::wstring const& host, unsigned short port, bool secure) {
    HINTERNET open = WinHttpOpen(L"gd-archipelago", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!open) return false;
    HINTERNET connect = WinHttpConnect(open, host.c_str(), port, 0);
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", L"/", nullptr, nullptr, nullptr,
        secure ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    HINTERNET ws = nullptr;
    if (request
        && WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)
        && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)
        && WinHttpReceiveResponse(request, nullptr)) {
        ws = WinHttpWebSocketCompleteUpgrade(request, 0);
    }
    if (request) WinHttpCloseHandle(request);

    if (ws) {
        {
            std::lock_guard lock(m_sendMutex);
            m_ws = ws;
        }
        m_connected = true;
        this->setStatus("connected");
        std::string message;
        std::vector<char> buffer(65536);
        while (!m_stop) {
            DWORD read = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
            if (WinHttpWebSocketReceive(ws, buffer.data(), static_cast<DWORD>(buffer.size()), &read, &type) != NO_ERROR) break;
            if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) break;
            message.append(buffer.data(), read);
            if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                std::lock_guard lock(m_mutex);
                m_inbox.push_back(std::move(message));
                message.clear();
            }
        }
        std::lock_guard lock(m_sendMutex);
        if (m_ws) {
            WinHttpCloseHandle(m_ws);
            m_ws = nullptr;
        }
    }
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(open);
    return ws != nullptr;
}
