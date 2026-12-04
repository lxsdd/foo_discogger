// Compile with the same minimum SDK target as the product, not SDK defaults.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native-artwork-identity-fixture.h"
#include <iostream>
int main() {
    try {
        const auto root = std::filesystem::temp_directory_path() /
            ("discogger-native-identity-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        const auto checks = discogger_native_identity_qa::run(root,
            [](const std::filesystem::path& path, const std::string& bytes) { discogger_native_identity_qa::write(path, bytes); });
        std::cout << "DISCOGGER_NATIVE_ARTWORK_IDENTITIES=PASS checks=" << checks << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "DISCOGGER_NATIVE_ARTWORK_IDENTITIES=FAIL: " << e.what() << '\n';
        return 1;
    }
}
