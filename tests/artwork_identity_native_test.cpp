// Compile with the same minimum SDK target as the product, not SDK defaults.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native-artwork-identity-fixture.h"
#include <iostream>
// Run a second process that exits without C++ destructors after reserving the
// synthetic marker. Reopen from the parent, with a new session-review object.
static void restart_process_case(const std::filesystem::path& base) {
    using namespace discogger_write_safety;
    namespace fs = std::filesystem;
    const auto root = base / ("discogger-restart-process-" +
        std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    discogger_native_identity_qa::require(fs::create_directory(root), "Cannot create synthetic process root");
    struct cleanup {
        fs::path root;
        ~cleanup() { std::error_code ec; fs::remove_all(root, ec); }
    } cleanup_root{root};
    const auto path = root / "artwork-crash.pending";
    wchar_t executable[32768]{};
    const DWORD count = GetModuleFileNameW(nullptr, executable, 32768);
    discogger_native_identity_qa::require(count && count < 32768, "Cannot locate synthetic child executable");
    std::wstring command = std::wstring(L"\"") + executable + L"\" --restart-marker-child \"" + path.native() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = static_cast<DWORD>(sizeof(startup));
    PROCESS_INFORMATION process{};
    discogger_native_identity_qa::require(CreateProcessW(executable, command.data(), nullptr, nullptr,
        FALSE, 0, nullptr, nullptr, &startup, &process) != 0, "Cannot launch synthetic interruption child");
    const DWORD wait = WaitForSingleObject(process.hProcess, 30000);
    DWORD exit_code = 1;
    const bool ok = wait == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exit_code) && exit_code == 0;
    if (wait != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 1); // only our disposable test child
        WaitForSingleObject(process.hProcess, 30000);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    discogger_native_identity_qa::require(ok && fs::exists(path) && fs::file_size(path) == 0,
        "Abrupt child exit did not preserve empty restart marker");
    {
        artwork_restart_marker marker(path);
        artwork_recovery_review restarted;
        const bool persisted = marker.open_pending();
        discogger_native_identity_qa::require(persisted && !restarted.approve_new_request([](const char*) { return false; }, persisted),
            "New process bypassed pending review");
    }
    {
        artwork_restart_marker marker(path);
        artwork_recovery_review restarted;
        const bool persisted = marker.open_pending();
        discogger_native_identity_qa::require(persisted && restarted.approve_new_request([&](const char*) {
            marker.clear(); return true;
        }, persisted), "New process could not acknowledge interruption");
    }
    discogger_native_identity_qa::require(!fs::exists(path), "Reviewed process interruption marker remains");
    std::cout << "DISCOGGER_ARTWORK_RESTART_PROCESS=PASS\n";
}
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 3 && std::wstring(argv[1]) == L"--restart-marker-child") {
            const std::filesystem::path target(argv[2]);
            if (target.filename() != L"artwork-crash.pending" ||
                target.parent_path().filename().native().find(L"discogger-restart-process-") != 0)
                throw std::runtime_error("Invalid synthetic child marker path");
            discogger_write_safety::artwork_restart_marker marker(target);
            marker.arm();
            ExitProcess(0); // do not execute the C++ destructor
        }
        if (argc != 1) throw std::runtime_error("Unexpected native test arguments");
        wchar_t runner[32768]{};
        const DWORD length = GetEnvironmentVariableW(L"RUNNER_TEMP", runner, 32768);
        wchar_t actions[16]{};
        const DWORD actions_length = GetEnvironmentVariableW(L"GITHUB_ACTIONS", actions, 16);
        if (actions_length == 4 && std::wstring(actions) == L"true" && (!length || length >= 32768))
            throw std::runtime_error("Native identity CI requires RUNNER_TEMP");
        const auto base = length && length < 32768 ? std::filesystem::path(runner) : std::filesystem::temp_directory_path();
        const auto root = base /
            ("discogger-native-identity-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        restart_process_case(base);
        const auto checks = discogger_native_identity_qa::run(root,
            [](const std::filesystem::path& path, const std::string& bytes) { discogger_native_identity_qa::write(path, bytes); });
        std::cout << "DISCOGGER_NATIVE_ARTWORK_IDENTITIES=PASS checks=" << checks << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "DISCOGGER_NATIVE_ARTWORK_IDENTITIES=FAIL: " << e.what() << '\n';
        return 1;
    }
}
