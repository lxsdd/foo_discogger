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
        wchar_t runner[32768]{};
        const DWORD length = GetEnvironmentVariableW(L"RUNNER_TEMP", runner, 32768);
        wchar_t actions[16]{};
        const DWORD actions_length = GetEnvironmentVariableW(L"GITHUB_ACTIONS", actions, 16);
        if (actions_length == 4 && std::wstring(actions) == L"true" && (!length || length >= 32768))
            throw std::runtime_error("Native identity CI requires RUNNER_TEMP");
        const auto base = length && length < 32768 ? std::filesystem::path(runner) : std::filesystem::temp_directory_path();
        const auto root = base /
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
