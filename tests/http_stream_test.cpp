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

int main() {
    try {
        const auto folder = std::filesystem::temp_directory_path() /
            ("discogger-http-stream-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto checks = discogger_http_qa::run<test_buffer>(folder);
        if (checks != 12) return 2;
        std::cout << "HTTP_STREAM=PASS checks=" << checks << '\n';
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
