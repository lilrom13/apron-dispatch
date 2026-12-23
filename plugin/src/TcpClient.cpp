#include "TcpClient.h"
#include "Protocol.h"

#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace apron_plugin {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidSock = INVALID_SOCKET;
int lastNetError() { return WSAGetLastError(); }
bool isWouldBlock(int err) { return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS; }
void closeNative(NativeSocket s) { closesocket(s); }
bool setNonBlocking(NativeSocket s) {
    u_long mode = 1;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidSock = -1;
int lastNetError() { return errno; }
bool isWouldBlock(int err) { return err == EWOULDBLOCK || err == EAGAIN || err == EINPROGRESS; }
void closeNative(NativeSocket s) { close(s); }
bool setNonBlocking(NativeSocket s) {
    int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

constexpr double kReconnectEverySec = 5.0;
constexpr double kPingEverySec = 10.0;
constexpr double kSilentTimeoutSec = 30.0;

} // namespace

TcpClient::TcpClient() {
#ifdef _WIN32
    WSADATA wsa{};
    m_wsaReady = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
#else
    m_wsaReady = true;
#endif
}

TcpClient::~TcpClient() {
    stop();
#ifdef _WIN32
    if (m_wsaReady) WSACleanup();
#endif
}

void TcpClient::start(uint16_t port) {
    m_port = port;
    m_state = State::Disconnected;
    m_lastConnectTrySec = -100.0;
}

void TcpClient::stop() {
    closeSocket();
    m_state = State::Stopped;
}

void TcpClient::closeSocket() {
    const NativeSocket s = static_cast<NativeSocket>(m_sock);
    if (s != kInvalidSock) {
        closeNative(s);
        m_sock = static_cast<uintptr_t>(kInvalidSock);
    }
    m_rxBuf.clear();
    m_txBuf.clear();
}

void TcpClient::beginConnect(double nowSec) {
    if (!m_wsaReady) return;
    closeSocket();
    m_lastConnectTrySec = nowSec;

    NativeSocket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidSock) return;
    if (!setNonBlocking(s)) {
        closeNative(s);
        return;
    }
#ifdef __APPLE__
    {
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    }
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(m_port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    const int rc = connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc == 0) {
        m_sock = static_cast<uintptr_t>(s);
        m_state = State::Connected;
        m_lastRxSec = nowSec;
        m_lastTxSec = nowSec;
        return;
    }
    if (isWouldBlock(lastNetError())) {
        m_sock = static_cast<uintptr_t>(s);
        m_state = State::Connecting;
        return;
    }
    closeNative(s);
}

void TcpClient::sendLine(const std::string& line) {
    if (m_state != State::Connected || line.empty()) return;
    if (m_txBuf.size() + line.size() > 64 * 1024) return;
    m_txBuf += line;
    flushTx();
}

void TcpClient::flushTx() {
    if (m_txBuf.empty() || m_state != State::Connected) return;
    const NativeSocket s = static_cast<NativeSocket>(m_sock);
    if (s == kInvalidSock) return;
#ifdef __linux__
    constexpr int kSendFlags = MSG_NOSIGNAL;
#else
    constexpr int kSendFlags = 0;
#endif
    const int sent = send(s, m_txBuf.data(), static_cast<int>(m_txBuf.size()), kSendFlags);
    if (sent > 0) {
        m_txBuf.erase(0, static_cast<size_t>(sent));
    } else if (sent < 0 && !isWouldBlock(lastNetError())) {
        closeSocket();
        m_state = State::Disconnected;
        m_lostWhileSending = true; // the next poll tells
    }
}

TcpClient::PollResult TcpClient::poll(double nowSec) {
    PollResult out;
    if (m_state == State::Stopped) return out;

    if (m_state == State::Disconnected) {
        out.justDisconnected = std::exchange(m_lostWhileSending, false);
        if (nowSec - m_lastConnectTrySec >= kReconnectEverySec) {
            beginConnect(nowSec);
            if (m_state == State::Connected) {
                out.justConnected = true;
            }
        }
        return out;
    }

    const NativeSocket s = static_cast<NativeSocket>(m_sock);
    if (s == kInvalidSock) {
        m_state = State::Disconnected;
        return out;
    }

    if (m_state == State::Connecting) {
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(s, &wfds);
        FD_SET(s, &efds);
        timeval tv{0, 0};
        const int ready = select(static_cast<int>(s) + 1, nullptr, &wfds, &efds, &tv);
        if (ready > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len);
            if (err == 0 && FD_ISSET(s, &wfds)) {
                m_state = State::Connected;
                m_lastRxSec = nowSec;
                m_lastTxSec = nowSec;
                out.justConnected = true;
            } else {
                closeSocket();
                m_state = State::Disconnected;
            }
        } else if (nowSec - m_lastConnectTrySec >= kReconnectEverySec) {
            closeSocket();
            m_state = State::Disconnected;
        }
        return out;
    }

    // Connected: read all available non-blocking bytes
    char buf[4096];
    for (int iter = 0; iter < 8; ++iter) {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n > 0) {
            m_lastRxSec = nowSec;
            m_rxBuf.append(buf, static_cast<size_t>(n));
            if (m_rxBuf.size() > kMaxLineBytes * 2) {
                // Guard against runaway partial line
                closeSocket();
                m_state = State::Disconnected;
                out.justDisconnected = true;
                return out;
            }
            continue;
        }
        if (n == 0) {
            closeSocket();
            m_state = State::Disconnected;
            out.justDisconnected = true;
            return out;
        }
        if (!isWouldBlock(lastNetError())) {
            closeSocket();
            m_state = State::Disconnected;
            out.justDisconnected = true;
            return out;
        }
        break;
    }

    // Extract newline-delimited JSON frames
    size_t nl = 0;
    while ((nl = m_rxBuf.find('\n')) != std::string::npos) {
        std::string line = m_rxBuf.substr(0, nl);
        m_rxBuf.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.size() <= kMaxLineBytes) {
            out.lines.push_back(std::move(line));
        }
    }

    // Silence timeout (30 s)
    if (nowSec - m_lastRxSec >= kSilentTimeoutSec) {
        closeSocket();
        m_state = State::Disconnected;
        out.justDisconnected = true;
        return out;
    }

    // Keep-alive ping every 10 s
    if (nowSec - m_lastTxSec >= kPingEverySec) {
        m_lastTxSec = nowSec;
        sendLine(encodePing());
    } else {
        flushTx();
    }

    return out;
}

} // namespace apron_plugin
