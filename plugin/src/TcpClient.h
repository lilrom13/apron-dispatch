#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace apron_plugin {

/**
 * Non-blocking loopback TCP client (127.0.0.1:8771) polled from X-Plane's flight loop (~5 Hz).
 * Never blocks X-Plane's main thread and requires no worker threads.
 */
class TcpClient {
public:
    TcpClient();
    ~TcpClient();

    void start(uint16_t port = 8771);
    void stop();

    bool isConnected() const { return m_state == State::Connected; }

    // Call periodically (e.g. every 0.2 s) from X-Plane's flight loop.
    // Returns newly received complete JSON lines, plus reports connect/disconnect edges.
    struct PollResult {
        bool justConnected = false;
        bool justDisconnected = false;
        std::vector<std::string> lines;
    };
    PollResult poll(double nowSec);

    void sendLine(const std::string& line);

private:
    enum class State { Stopped, Disconnected, Connecting, Connected };

    void closeSocket();
    void beginConnect(double nowSec);
    void flushTx();

    State m_state = State::Stopped;
    uint16_t m_port = 8771;
    uintptr_t m_sock = ~uintptr_t(0);
    double m_lastConnectTrySec = -100.0;
    double m_lastRxSec = 0.0;
    double m_lastTxSec = 0.0;
    std::string m_rxBuf;
    std::string m_txBuf;
    bool m_wsaReady = false;
    bool m_lostWhileSending = false;
};

} // namespace apron_plugin
