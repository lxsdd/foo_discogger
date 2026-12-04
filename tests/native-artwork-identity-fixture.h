#pragma once
// Shared by the native MSVC test and the original foobar runner-only QA.
// Every file/junction is created beneath the caller's fresh synthetic root.
#include "../discogger_artwork_identity.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdlib>

namespace discogger_native_identity_qa {
inline std::string utf8_path(const std::filesystem::path& path) {
    // C++17 returns string; C++20 returns u8string. Preserve UTF-8 bytes and
    // expose char storage explicitly to the SDK's pfc::string8 interface.
    const auto bytes = path.u8string();
    return std::string(bytes.begin(), bytes.end());
}
inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
inline void write(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    require(static_cast<bool>(out), "Cannot write synthetic identity fixture");
}
inline std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(static_cast<bool>(in), "Cannot read synthetic identity fixture");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
template<class Writer>
std::size_t run(const std::filesystem::path& root, Writer writer) {
    using namespace discogger_write_safety;
    using admission = artwork_plan_admission;
    require(std::filesystem::create_directory(root), "Identity fixture root already exists");
    const auto junction = root / "junction";
    struct cleanup {
        std::filesystem::path root, junction;
        ~cleanup() {
            // Remove the junction entry explicitly before recursive cleanup.
            RemoveDirectoryW(junction.c_str());
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        }
    } cleanup_files{root, junction};
    const auto directory = root / std::filesystem::path(L"\u00dcber_\u65e5\u672c");
    require(std::filesystem::create_directory(directory), "Cannot create Unicode fixture directory");
    const auto media = directory / std::filesystem::path(L"M\u00dcSIC.bin");
    const auto lower = directory / std::filesystem::path(L"m\u00fcsic.bin");
    const auto other = directory / "other.bin";
    const auto hard = directory / "hard.bin";
    write(media, "media-original"); write(other, "other-original");
    require(CreateHardLinkW(hard.c_str(), media.c_str(), nullptr) != 0, "Cannot create synthetic hard link");
    // cmd's native mklink /J does not require the symlink developer privilege.
    // Both paths are generated inside this disposable root, never user input.
    const std::wstring command = L"cmd.exe /d /c mklink /J \"" + junction.native() + L"\" \"" + directory.native() + L"\" >nul";
    require(_wsystem(command.c_str()) == 0, "Cannot create synthetic directory junction");
    const auto through_junction = junction / media.filename();
    const auto missing = directory / "missing.jpg";
    const auto p = utf8_path;
    std::size_t checks = 0;
    const auto check = [&](bool ok, const char* message) { require(ok, message); ++checks; };
    auto identity = make_artwork_native_identity_reader();
    const auto first = identity(p(media).c_str());
    check(!first.empty(), "Existing file has no native identity");
    check(identity(("file://" + p(media)).c_str()) == first, "File URI did not preserve native identity");
    check(identity(p(lower).c_str()) == first, "Unicode case alias did not preserve native identity");
    check(identity(p(through_junction).c_str()) == first, "Junction did not preserve native identity");
    check(identity(p(hard).c_str()) == first, "Hard link did not preserve native identity");
    check(identity(p(other).c_str()) != first, "Distinct files collapsed to one identity");
    check(identity(p(missing).c_str()).empty(), "Absent file reported an existing identity");
    for (const auto& alias : {hard, lower, through_junction}) {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader());
        check(plan.protect_physical(p(media).c_str()), "Cannot protect original physical fixture");
        check(!plan.protect_physical(p(alias).c_str()), "Physical native alias was accepted twice");
        bool denied = false;
        try { plan.execute([] {}, [](std::size_t) {}); } catch (const std::logic_error&) { denied = true; }
        check(denied && journal.plan_dispatched() == 0, "Rejected physical alias plan dispatched");
    }
    const auto reject_plan = [&](auto setup) {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader());
        int writers = 0;
        auto action = [&] { ++writers; writer(media, "unexpected mutation"); return true; };
        setup(plan, action);
        const auto before_media = read(media), before_other = read(other);
        bool denied = false;
        try { plan.execute([] {}, [](std::size_t) {}); } catch (const std::exception&) { denied = true; }
        check(denied && writers == 0 && journal.plan_dispatched() == 0 &&
              read(media) == before_media && read(other) == before_other,
              "Unsafe native identity plan dispatched a writer");
    };
    reject_plan([&](auto& plan, auto action) {
        require(plan.protect_physical(p(media).c_str()), "Cannot protect physical fixture");
        require(plan.stage(p(hard).c_str(), {}, "A", true, 0, action) == admission::rejected,
                "Sidecar alias of selected media was admitted");
    });
    for (const auto& alias : {hard, through_junction}) reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(media).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage original sidecar");
        require(plan.stage(p(alias).c_str(), {}, "A", true, 1, action) == admission::rejected,
                "Distinct existing sidecar alias was silently deduplicated");
    });
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(missing).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage absent destination");
        write(missing, "external creation");
    });
    std::filesystem::remove(missing);
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(other).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage existing destination");
        std::filesystem::rename(other, directory / "replaced-other.bin");
        write(other, "external replacement");
    });
    reject_plan([&](auto& plan, auto action) {
        require(plan.protect_physical(p(media).c_str()), "Cannot protect physical fixture");
        require(plan.stage(p(missing).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage unchanged destination");
        std::filesystem::rename(media, directory / "replaced-media.bin");
        write(media, "new physical object");
    });
    const auto removed = directory / "removed.bin";
    write(removed, "to be removed");
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(removed).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage removed destination");
        std::filesystem::remove(removed);
    });
    for (const auto& invalid : {p(directory), std::string("C:/invalid-\xFF.bin")}) {
        bool denied = false;
        try { identity(invalid.c_str()); } catch (const std::runtime_error&) { denied = true; }
        check(denied, "Non-file or invalid Unicode identity was accepted");
    }
    const auto locked = directory / "exclusive.bin";
    write(locked, "locked");
    HANDLE lock = CreateFileW(locked.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    require(lock != INVALID_HANDLE_VALUE, "Cannot open exclusive synthetic fixture");
    // Attribute-only lookup can coexist with an exclusive data reader. Do not
    // confuse a metadata handle with an exclusive writer lock.
    const auto locked_identity = identity(p(locked).c_str());
    CloseHandle(lock);
    check(!locked_identity.empty(), "Attribute-only native identity lookup failed");
    // Positive original-writer path: same exact destination deduplicates;
    // two refresh indices still receive the verified single operation.
    const auto positive = directory / "positive.jpg";
    write(positive, "previous artwork");
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader());
        int writers = 0; std::vector<std::size_t> refresh;
        auto action = [&] { ++writers; writer(positive, "verified artwork"); return true; };
        check(plan.stage(p(positive).c_str(), {}, "A", true, 0, action) == admission::added, "Positive native plan not admitted");
        check(plan.stage(p(positive).c_str(), {}, "A", true, 1, action) == admission::duplicate, "Same-path native deduplication changed");
        plan.execute([] {}, [&](std::size_t i) { refresh.push_back(i); });
        check(writers == 1 && refresh == std::vector<std::size_t>{0,1} && read(positive) == "verified artwork",
              "Positive native sidecar plan did not write exactly once");
    }
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader());
        check(plan.protect_physical(p(media).c_str()), "Cannot protect unchanged physical fixture");
        check(plan.stage(p(missing).c_str(), {}, "A", true, 0, [&] { writer(missing, "new artwork"); return true; }) == admission::added,
              "Absent native destination not admitted");
        plan.execute([] {}, [](std::size_t) {});
        check(read(missing) == "new artwork", "Absent destination original writer failed");
    }
    return checks;
}
} // namespace discogger_native_identity_qa
