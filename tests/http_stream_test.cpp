#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")
#endif
#include "http_stream_fixture.h"
#include <chrono>
#include <iostream>
#include <vector>

struct test_buffer {
    std::vector<unsigned char> bytes;
    void set_size(std::size_t n) {
        if (n > discogger_net::max_http_response_bytes) throw std::runtime_error("Unbounded allocation");
        bytes.resize(n);
    }
    std::size_t get_size() const { return bytes.size(); }
    unsigned char* get_ptr() { return bytes.data(); }
};

#ifdef _WIN32
// No external traffic. Exercise both short EOF and TCP reset on loopback.
static void interruption_test() {
    WSADATA info{};
    if (WSAStartup(MAKEWORD(2,2), &info)) throw std::runtime_error("WSAStartup");
    struct handle {
        SOCKET s;
        ~handle() { if (s != INVALID_SOCKET) closesocket(s); }
    };
    const auto require = [](bool ok) { if (!ok) throw std::runtime_error("loopback response gate"); };
    for (int mode = 0; mode < 4; ++mode) {
        handle server{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(addr);
        auto ptr = reinterpret_cast<sockaddr*>(&addr);
        require(bind(server.s, ptr, size) == 0 && listen(server.s, 1) == 0);
        require(getsockname(server.s, ptr, &size) == 0);
        handle client{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
        require(connect(client.s, ptr, size) == 0);
        handle peer{accept(server.s, nullptr, nullptr)};
        const DWORD timeout = 500;
        require(setsockopt(client.s, SOL_SOCKET, SO_RCVTIMEO,
            reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0);
        require(send(peer.s, "abc", 3, 0) == 3);
        test_buffer body{{9, 9}};
        bool first = true;
        int failure = 0;
        bool complete = false;
        try {
            complete = discogger_net::read_bounded_http_stream(body, [&](void* dest, size_t count) -> size_t {
                const int got = recv(client.s, static_cast<char*>(dest), static_cast<int>(count), 0);
                if (got < 0) throw WSAGetLastError();
                if (first) {
                    first = false;
                    require(got > 0);
                    if (mode == 1) {
                        linger reset{1, 0};
                        require(setsockopt(peer.s, SOL_SOCKET, SO_LINGER,
                            reinterpret_cast<const char*>(&reset), sizeof(reset)) == 0);
                        require(closesocket(peer.s) == 0);
                        peer.s = INVALID_SOCKET;
                    } else if (mode != 2) {
                        if (mode == 3) require(send(peer.s, "def", 3, 0) == 3);
                        require(shutdown(peer.s, SD_SEND) == 0);
                    }
                }
                return static_cast<size_t>(got);
            }, [] {}) && discogger_net::validate_response_length(body, "6");
        } catch (int code) { failure = code; }
        require(!first && complete == (mode == 3));
        require(failure == (mode == 1 ? WSAECONNRESET : mode == 2 ? WSAETIMEDOUT : 0));
        if (complete) require(std::string(body.bytes.begin(), body.bytes.end()) == "abcdef");
        else require(body.bytes.empty());
    }
    WSACleanup();
    std::cout << "R97_TCP=PASS short_eof reset timeout reconnect\n";
}
#endif

int main() {
    try {
#ifdef _WIN32
        interruption_test();
#endif
        test_buffer sample{{1,2,3}};
        for (auto header : {"", "3", " 3 "})
            if (!discogger_net::validate_response_length(sample, header)) return 3;
        for (auto header : {"2", "4", "-1", "3,3", "99999999999999999999999"}) {
            sample.bytes = {1,2,3};
            if (discogger_net::validate_response_length(sample, header) || !sample.bytes.empty()) return 4;
        }
        const auto folder = std::filesystem::temp_directory_path() /
            ("discogger-http-stream-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto checks = discogger_http_qa::run<test_buffer>(folder);
        if (checks != 22) return 2;
        std::cout << "HTTP_STREAM=PASS checks=" << checks << '\n';
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
