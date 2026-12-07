#pragma once
// Shared by the native MSVC test and the original foobar runner-only QA.
// Every file/junction is created beneath the caller's fresh synthetic root.
#include "../discogger_artwork_identity.h"
#include "../discogger_artwork_restart_marker.h"
#include "../discogger_metadata_targets.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdlib>
#include <winioctl.h>

namespace discogger_native_identity_qa {
inline thread_local const char* phase = "not-started";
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
inline FILE_BASIC_INFO basic_state(const std::filesystem::path& path) {
    HANDLE h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    require(h!=INVALID_HANDLE_VALUE,"Cannot inspect synthetic file state");
    FILE_BASIC_INFO state{};
    const BOOL ok=GetFileInformationByHandleEx(h,FileBasicInfo,&state,sizeof(state));
    CloseHandle(h);
    require(ok!=0,"Cannot query synthetic file state");
    return state;
}
inline void restore_write_time(const std::filesystem::path& path, const FILE_BASIC_INFO& state) {
    HANDLE h=CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    require(h!=INVALID_HANDLE_VALUE,"Cannot restore synthetic write timestamp");
    const auto ticks=static_cast<ULONGLONG>(state.LastWriteTime.QuadPart);
    const FILETIME time{static_cast<DWORD>(ticks),static_cast<DWORD>(ticks>>32)};
    const BOOL ok=SetFileTime(h,nullptr,nullptr,&time);
    CloseHandle(h);
    require(ok!=0,"Cannot set synthetic write timestamp");
}
inline void create_junction(const std::filesystem::path& junction, const std::filesystem::path& target) {
    // Build the documented mount-point buffer directly. GUI hosts need not
    // have a console, COMSPEC or a command-interpreter child process.
    require(target.is_absolute() && std::filesystem::create_directory(junction), "Cannot create synthetic junction directory");
    const std::wstring name = target.native(), substitute = L"\\??\\" + name;
    struct mount_header {
        DWORD tag;
        WORD length, reserved, substitute_offset, substitute_length, print_offset, print_length;
    };
    static_assert(sizeof(mount_header) == 16, "Mount-point header layout mismatch");
    const std::size_t bytes = (substitute.size() + name.size() + 2) * sizeof(wchar_t);
    require(bytes + sizeof(mount_header) <= 16384, "Synthetic junction path exceeds reparse buffer");
    const mount_header header{IO_REPARSE_TAG_MOUNT_POINT, static_cast<WORD>(8 + bytes), 0, 0,
        static_cast<WORD>(substitute.size() * sizeof(wchar_t)),
        static_cast<WORD>((substitute.size() + 1) * sizeof(wchar_t)), static_cast<WORD>(name.size() * sizeof(wchar_t))};
    std::vector<unsigned char> data(sizeof(header) + bytes, 0);
    std::memcpy(data.data(), &header, sizeof(header));
    std::memcpy(data.data() + sizeof(header), substitute.data(), substitute.size() * sizeof(wchar_t));
    std::memcpy(data.data() + sizeof(header) + header.print_offset, name.data(), name.size() * sizeof(wchar_t));
    HANDLE handle = CreateFileW(junction.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open synthetic junction, Win32=" + std::to_string(GetLastError()));
    DWORD returned = 0;
    const BOOL success = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, data.data(),
        static_cast<DWORD>(data.size()), nullptr, 0, &returned, nullptr);
    const DWORD error = success ? ERROR_SUCCESS : GetLastError();
    CloseHandle(handle);
    if (!success) throw std::runtime_error("Cannot set synthetic junction, Win32=" + std::to_string(error));
}

template<class Writer>
std::size_t run(const std::filesystem::path& root, Writer writer) {
    using namespace discogger_write_safety;
    using admission = artwork_plan_admission;
    phase = "root-create";
    require(std::filesystem::create_directory(root), "Identity fixture root already exists");
    const auto junction = root / "junction";
    struct cleanup {
        std::filesystem::path root, junction;
        ~cleanup() {
            // Remove the junction entry explicitly before recursive cleanup.
            RemoveDirectoryW(junction.c_str());
            RemoveDirectoryW((root / "dangling").c_str());
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        }
    } cleanup_files{root, junction};
    phase = "unicode-create";
    const auto directory = root / std::filesystem::path(L"\u00dcber_\u65e5\u672c");
    require(std::filesystem::create_directory(directory), "Cannot create Unicode fixture directory");
    const auto media = directory / std::filesystem::path(L"M\u00dcSIC.bin");
    const auto lower = directory / std::filesystem::path(L"m\u00fcsic.bin");
    const auto other = directory / "other.bin";
    const auto hard = directory / "hard.bin";
    write(media, "media-original"); write(other, "other-original");
    phase = "hardlink-create";
    require(CreateHardLinkW(hard.c_str(), media.c_str(), nullptr) != 0, "Cannot create synthetic hard link");
    phase = "junction-create";
    create_junction(junction, directory);
    const auto through_junction = junction / media.filename();
    const auto missing = directory / "missing.jpg";
    const auto p = utf8_path;
    std::size_t checks = 0;
    const auto check = [&](bool ok, const char* message) { require(ok, message); ++checks; };
    phase = "identity-comparison";
    auto identity = make_artwork_native_identity_reader();
    const auto first = identity(p(media).c_str());
    check(!first.empty(), "Existing file has no native identity");
    check(identity(("file://" + p(media)).c_str()) == first, "File URI did not preserve native identity");
    check(identity(p(lower).c_str()) == first, "Unicode case alias did not preserve native identity");
    check(identity(p(through_junction).c_str()) == first, "Junction did not preserve native identity");
    check(identity(p(hard).c_str()) == first, "Hard link did not preserve native identity");
    check(identity(p(other).c_str()) != first, "Distinct files collapsed to one identity");
    check(identity(p(missing).c_str()).empty(), "Absent file reported an existing identity");
    phase = "metadata-native-alias-admission";
    const auto metadata_identity = [&](const std::filesystem::path& second, bool selected = true) {
        const std::string paths[] = {p(media), p(second)};
        return inspect_metadata_target_identities(2,
            [&](std::size_t i) { return i == 0 || selected; },
            [&](std::size_t i) { return paths[i].c_str(); }, identity);
    };
    using metadata_identity_result = metadata_target_identity_decision;
    check(metadata_identity(other) == metadata_identity_result::ready,
          "Distinct native metadata files were rejected");
    for (const auto& alias : {hard, lower, through_junction}) {
        check(metadata_identity(alias) == metadata_identity_result::duplicate,
              "Native metadata file alias was accepted twice");
        check(metadata_identity(alias, false) == metadata_identity_result::ready,
              "Unselected metadata alias entered the write batch");
    }
    check(metadata_identity(missing) == metadata_identity_result::unverified,
          "Missing metadata file acquired write admission");
    phase = "metadata-snapshot-replacement";
    const auto snapshot_file = root / "metadata-snapshot.bin";
    const auto replacement_file = root / "metadata-replacement.bin";
    write(snapshot_file, "identical-metadata-fixture");
    const auto snapshot_time = std::filesystem::last_write_time(snapshot_file);
    const auto snapshot_path = p(snapshot_file);
    // Match production preview lifetimes: retain the ID bytes, not an open
    // provider handle across an external replacement. Each admission is a
    // new read-only observation, not an exclusive filesystem transaction.
    const auto snapshot_id = make_artwork_native_identity_reader()(snapshot_path.c_str());
    const auto snapshot_admission = [&](const std::string& expected) {
        auto current_identity = make_artwork_native_identity_reader();
        return inspect_metadata_target_identities(1, [](std::size_t) { return true; },
            [&](std::size_t) { return snapshot_path.c_str(); }, current_identity,
            [&](std::size_t, const std::string& observed) {
                return metadata_snapshot_identity_matches(expected, observed);
            });
    };
    check(snapshot_admission(snapshot_id) == metadata_identity_result::ready,
          "Unchanged native metadata snapshot was rejected");
    write(replacement_file, read(snapshot_file));
    const BOOL replaced_snapshot = MoveFileExW(replacement_file.c_str(), snapshot_file.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    const DWORD replace_error = replaced_snapshot ? ERROR_SUCCESS : GetLastError();
    if (!replaced_snapshot)
        throw std::runtime_error("Cannot replace synthetic metadata identity fixture, Win32=" + std::to_string(replace_error));
    std::filesystem::last_write_time(snapshot_file, snapshot_time);
    check(read(snapshot_file) == "identical-metadata-fixture" &&
          std::filesystem::last_write_time(snapshot_file) == snapshot_time,
          "Synthetic replacement did not preserve bytes and timestamp");
    check(snapshot_admission(snapshot_id) == metadata_identity_result::stale,
          "Replacement with identical bytes acquired stale snapshot admission");
    check(snapshot_admission(make_artwork_native_identity_reader()(snapshot_path.c_str())) == metadata_identity_result::ready,
          "Fresh snapshot did not recover after native replacement");
    phase = "physical-alias-denial";
    for (const auto& alias : {hard, lower, through_junction}) {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader(), make_artwork_native_destination_reader(), make_artwork_native_version_reader());
        check(plan.protect_physical(p(media).c_str()), "Cannot protect original physical fixture");
        check(!plan.protect_physical(p(alias).c_str()), "Physical native alias was accepted twice");
        bool denied = false;
        try { plan.execute([] {}, [](std::size_t) {}); } catch (const std::logic_error&) { denied = true; }
        check(denied && journal.plan_dispatched() == 0, "Rejected physical alias plan dispatched");
    }
    const auto reject_plan = [&](auto setup) {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader(), make_artwork_native_destination_reader(), make_artwork_native_version_reader());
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
    phase = "media-sidecar-alias";
    reject_plan([&](auto& plan, auto action) {
        require(plan.protect_physical(p(media).c_str()), "Cannot protect physical fixture");
        require(plan.stage(p(hard).c_str(), {}, "A", true, 0, action) == admission::rejected,
                "Sidecar alias of selected media was admitted");
    });
    phase = "sidecar-alias-denial";
    for (const auto& alias : {hard, through_junction}) reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(media).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage original sidecar");
        require(plan.stage(p(alias).c_str(), {}, "A", true, 1, action) == admission::rejected,
                "Distinct existing sidecar alias was silently deduplicated");
    });
    // ASCII folding used to collapse these spellings before native
    // destination evidence could prevent silent same-source deduplication.
    phase = "ascii-case-spelling-denial";
    for (const auto& pair : {std::make_pair(other, directory / "OTHER.BIN"),
                            std::make_pair(missing, directory / "MISSING.JPG")}) {
        reject_plan([&](auto& plan, auto action) {
            require(plan.stage(p(pair.first).c_str(), {}, "A", true, 0, action) == admission::added,
                    "Cannot stage original ASCII spelling");
            require(plan.stage(p(pair.second).c_str(), {}, "A", true, 1, action) == admission::rejected,
                    "Case-folded ASCII spelling silently collapsed a destination");
        });
    }
    phase = "prospective-parent-evidence";
    auto destination = make_artwork_native_destination_reader();
    const auto future_unicode = directory / std::filesystem::path(L"C\u00dcVER.jpg");
    const auto future_lower = directory / std::filesystem::path(L"c\u00fcver.JPG");
    const auto deep = directory / "new-dir" / "deep" / "cover.jpg";
    check(destination(p(missing).c_str()) == destination(p(junction / missing.filename()).c_str()),
          "Absent junction aliases have different prospective identities");
    check(destination(p(future_unicode).c_str()) == destination(p(future_lower).c_str()),
          "Absent Unicode case aliases have different prospective identities");
    check(destination(p(deep).c_str()) == destination(p(junction / "NEW-DIR" / "DEEP" / "COVER.JPG").c_str()),
          "Missing directory chain lost prospective alias identity");
    check(destination(p(missing).c_str()) != destination(p(future_unicode).c_str()),
          "Distinct prospective filenames collapsed");
    destination = {}; // evidence tokens are local to their provider/plan
    phase = "prospective-alias-denial";
    for (const auto& pair : {std::make_pair(missing, junction / missing.filename()),
                            std::make_pair(future_unicode, future_lower),
                            std::make_pair(deep, junction / "NEW-DIR" / "DEEP" / "COVER.JPG")}) {
        reject_plan([&](auto& plan, auto action) {
            require(plan.stage(p(pair.first).c_str(), {}, "A", true, 0, action) == admission::added,
                    "Cannot stage prospective artwork");
            require(plan.stage(p(pair.second).c_str(), {}, "A", true, 1, action) == admission::rejected,
                    "Prospective destination alias admitted twice");
        });
    }
    // The first missing file could also be used as a parent through a
    // junction or a different Unicode spelling. Neither order may dispatch.
    phase = "prospective-file-parent-denial";
    const auto nested_under_file = junction / std::filesystem::path(L"c\u00fcver.JPG") / "deep" / "front.jpg";
    for (const auto& pair : {std::make_pair(future_unicode, nested_under_file),
                             std::make_pair(nested_under_file, future_unicode),
                             std::make_pair(missing, missing / "front.jpg"),
                             std::make_pair(missing / "front.jpg", missing)}) {
        reject_plan([&](auto& plan, auto action) {
            require(plan.stage(p(pair.first).c_str(), {}, "A", true, 0, action) == admission::added,
                    "Cannot stage original prospective hierarchy");
            bool denied = false;
            try {
                denied = plan.stage(p(pair.second).c_str(), {}, "B", true, 1, action) == admission::rejected;
            } catch (const artwork_identity_error&) { denied = true; }
            require(denied, "Prospective file/parent conflict admitted");
        });
        check(!std::filesystem::exists(pair.first) && !std::filesystem::exists(pair.second),
              "Rejected hierarchy created a prospective entry");
    }
    // Distinct names with a common prefix are not ancestor collisions.
    phase = "prospective-prefix-positive-evidence";
    {
        auto reader = make_artwork_native_destination_reader();
        const auto prefix_peer = junction / std::filesystem::path(L"c\u00fcver.JPG2") / "front.jpg";
        check(reader(p(future_unicode).c_str()) != reader(p(prefix_peer).c_str()),
              "Distinct prospective prefix names collided");
    }
    phase = "missing-media-denial";
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader(), make_artwork_native_destination_reader(), make_artwork_native_version_reader());
        check(!plan.protect_physical(p(missing).c_str()), "Prospective identity authorized nonexistent media");
    }
    phase = "parent-created-before-dispatch";
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(deep).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage missing directory chain");
        require(std::filesystem::create_directory(directory / "new-dir"), "Cannot create external parent fixture");
    });
    std::filesystem::remove(directory / "new-dir");
    phase = "parent-replaced-before-dispatch";
    const auto parent = root / "parent";
    std::filesystem::create_directory(parent);
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(parent / "cover.jpg").c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage original parent");
        std::filesystem::rename(parent, root / "old-parent");
        require(std::filesystem::create_directory(parent), "Cannot replace external parent fixture");
    });
    phase = "junction-retargeted-before-dispatch";
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(junction / missing.filename()).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage original junction parent");
        require(RemoveDirectoryW(junction.c_str()) != 0, "Cannot remove original junction entry");
        create_junction(junction, parent);
    });
    require(RemoveDirectoryW(junction.c_str()) != 0, "Cannot restore original junction entry");
    create_junction(junction, directory);
    phase = "dangling-parent-denial";
    const auto dangling = root / "dangling", dangling_target = root / "dangling-target";
    std::filesystem::create_directory(dangling_target);
    create_junction(dangling, dangling_target);
    std::filesystem::remove(dangling_target);
    reject_plan([&](auto& plan, auto action) {
        bool denied = false;
        try { plan.stage(p(dangling / "cover.jpg").c_str(), {}, "A", true, 0, action); }
        catch (const artwork_identity_error&) { denied = true; }
        require(denied, "Dangling junction was guessed as an ordinary future directory");
    });
    require(RemoveDirectoryW(dangling.c_str()) != 0, "Cannot remove dangling synthetic junction");
    phase = "non-directory-parent-denial";
    reject_plan([&](auto& plan, auto action) {
        bool denied = false;
        try { plan.stage(p(media / "cover.jpg").c_str(), {}, "A", true, 0, action); }
        catch (const artwork_identity_error&) { denied = true; }
        require(denied, "Regular file was accepted as an artwork parent directory");
    });
    phase = "positive-prospective-writers";
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader(), make_artwork_native_destination_reader(), make_artwork_native_version_reader());
        int writers = 0;
        const auto second = directory / "second-new.jpg";
        for (const auto& target : {deep, second}) {
            check(plan.stage(p(target).c_str(), {}, "A", true, 0, [&, target] {
                ++writers;
                std::filesystem::create_directories(target.parent_path());
                writer(target, "prospective artwork"); return true;
            }) == admission::added, "Distinct prospective target was rejected");
        }
        check(plan.stage(p(deep).c_str(), {}, "A", true, 1, [] {return true;}) == admission::duplicate,
              "Exact prospective path did not deduplicate");
        std::vector<std::size_t> refresh;
        plan.execute([] {}, [&](std::size_t index) {refresh.push_back(index);});
        check(writers == 2 && refresh == std::vector<std::size_t>{0,1,0} &&
              read(deep) == "prospective artwork" && read(second) == "prospective artwork",
              "Distinct prospective targets did not reach the original writer exactly once");
    }
    phase = "file-state-positive-evidence";
    auto version = make_artwork_native_version_reader();
    const auto before_version = version(p(media).c_str());
    check(!before_version.empty(), "Existing media has no native file-state evidence");
    check(version(p(media).c_str()) == before_version, "Unchanged file-state query is unstable");
    check(version(p(hard).c_str()) == before_version, "Hard-link file-state evidence diverged");
    check(version(("file://"+p(media)).c_str()) == before_version, "File URI file-state evidence diverged");
    check(version(p(other).c_str()) != before_version, "Distinct file-state evidence collapsed");
    check(version(p(missing).c_str()).empty(), "Absent file reported existing file state");
    read(media);
    check(version(p(media).c_str()) == before_version, "Read-only access invalidated file-state evidence");
    phase = "physical-in-place-state-denial";
    reject_plan([&](auto& plan, auto action) {
        const auto original_id = identity(p(media).c_str());
        require(plan.protect_physical(p(media).c_str()), "Cannot protect versioned physical media");
        require(plan.stage(p(missing).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage versioned media sidecar");
        Sleep(30); // bound timestamp separation in the controlled NTFS fixture
        write(media, "media-modified"); // same 14-byte stream, same file object
        check(identity(p(media).c_str()) == original_id, "In-place media fixture replaced the file object");
    });
    for (int restore=0;restore<2;++restore) {
        phase = restore ? "restored-mtime-state-denial" : "sidecar-in-place-state-denial";
        const auto changed = directory / (restore ? "restored-time.jpg" : "in-place.jpg");
        write(changed, "artwork-one");
        const auto old_state = basic_state(changed);
        const auto old_id = identity(p(changed).c_str());
        reject_plan([&](auto& plan, auto action) {
            require(plan.stage(p(changed).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage versioned sidecar");
            Sleep(30);
            write(changed, "artwork-two"); // same byte length and file ID
            if (restore) restore_write_time(changed, old_state);
            check(identity(p(changed).c_str()) == old_id && std::filesystem::file_size(changed) == 11,
                  "In-place artwork fixture changed file identity or length");
            if (restore) {
                const auto current = basic_state(changed);
                check(current.LastWriteTime.QuadPart == old_state.LastWriteTime.QuadPart &&
                      current.ChangeTime.QuadPart != old_state.ChangeTime.QuadPart,
                      "Restored-mtime fixture did not isolate metadata change time");
            }
        });
    }
    phase = "attribute-state-denial";
    const auto attribute_target = directory / "attribute-state.jpg";
    write(attribute_target, "attributes");
    const DWORD old_attributes=GetFileAttributesW(attribute_target.c_str());
    require(old_attributes!=INVALID_FILE_ATTRIBUTES,"Cannot read synthetic file attributes");
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(attribute_target).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage attribute fixture");
        require(SetFileAttributesW(attribute_target.c_str(), (old_attributes & ~FILE_ATTRIBUTE_NORMAL) | FILE_ATTRIBUTE_HIDDEN)!=0,
                "Cannot change synthetic file attributes");
    });
    require(SetFileAttributesW(attribute_target.c_str(),old_attributes)!=0,"Cannot restore synthetic attributes");
    phase = "in-place-change-during-planning";
    const auto changing = directory / "planning-change.jpg";
    write(changing,"artwork-one");
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(changing).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage planning state fixture");
        Sleep(30);
        write(changing,"artwork-two");
        bool denied=false;
        try { plan.stage(p(changing).c_str(), {}, "A", true, 1, action); }
        catch(const artwork_identity_error& e) {
            denied=std::string(e.what()).find("file state changed while planning")!=std::string::npos;
        }
        require(denied && plan.phase()==artwork_plan_phase::rejected,"In-place change during planning was accepted");
    });
    version = {}; // No metadata provider from these observations outlives QA.
    phase = "creation-before-dispatch";
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(missing).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage absent destination");
        write(missing, "external creation");
    });
    std::filesystem::remove(missing);
    phase = "replacement-before-dispatch";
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
    phase = "deletion-before-dispatch";
    const auto removed = directory / "removed.bin";
    write(removed, "to be removed");
    reject_plan([&](auto& plan, auto action) {
        require(plan.stage(p(removed).c_str(), {}, "A", true, 0, action) == admission::added, "Cannot stage removed destination");
        std::filesystem::remove(removed);
    });
    phase = "invalid-path-denial";
    for (const auto& invalid : {p(directory), std::string("C:/invalid-\xFF.bin")}) {
        bool denied = false;
        try { identity(invalid.c_str()); } catch (const std::runtime_error&) { denied = true; }
        check(denied, "Non-file or invalid Unicode identity was accepted");
    }
    phase = "attribute-sharing";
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
    phase = "positive-existing-writer";
    const auto positive = directory / "positive.jpg";
    write(positive, "previous artwork");
    phase = "positive-baseline-writer";
    writer(positive, "baseline artwork");
    check(read(positive) == "baseline artwork", "Unguarded SDK baseline failed before native identity capture");
    phase = "positive-existing-writer";
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader(), make_artwork_native_destination_reader(), make_artwork_native_version_reader());
        int writers = 0; std::vector<std::size_t> refresh;
        auto action = [&] { ++writers; writer(positive, "verified artwork"); return true; };
        check(plan.stage(p(positive).c_str(), {}, "A", true, 0, action) == admission::added, "Positive native plan not admitted");
        check(plan.stage(p(positive).c_str(), {}, "A", true, 1, action) == admission::duplicate, "Same-path native deduplication changed");
        plan.execute([] {}, [&](std::size_t i) { refresh.push_back(i); });
        check(writers == 1 && refresh == std::vector<std::size_t>{0,1} && read(positive) == "verified artwork",
              "Positive native sidecar plan did not write exactly once");
    }
    phase = "positive-new-writer";
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal, make_artwork_native_identity_reader(), make_artwork_native_destination_reader(), make_artwork_native_version_reader());
        check(plan.protect_physical(p(media).c_str()), "Cannot protect unchanged physical fixture");
        check(plan.stage(p(missing).c_str(), {}, "A", true, 0, [&] { writer(missing, "new artwork"); return true; }) == admission::added,
              "Absent native destination not admitted");
        plan.execute([] {}, [](std::size_t) {});
        check(read(missing) == "new artwork", "Absent destination original writer failed");
    }
    phase = "prepare-before-native-validation";
    for(int mutate_media=0;mutate_media<2;++mutate_media) {
        const auto target=directory / "during-prepare.jpg";
        write(target,"artwork-one");
        artwork_journal journal;
        artwork_batch_plan plan(journal,make_artwork_native_identity_reader(),make_artwork_native_destination_reader(),make_artwork_native_version_reader());
        require(plan.protect_physical(p(media).c_str()),"Cannot protect preparation physical fixture");
        int writers=0,prepared=0;
        auto action=[&](){++writers;writer(target,"unexpected writer");return true;};
        require(plan.stage(p(target).c_str(),{},"A",true,0,action,[&](){++prepared;})==admission::added,"Cannot stage first prepared target");
        require(plan.stage(p(directory / "after-prepare.jpg").c_str(),{},"B",true,1,action,[&](){
            ++prepared; Sleep(30);
            write(mutate_media?media:target,mutate_media?"media-prepared":"artwork-two");
        })==admission::added,"Cannot stage second prepared target");
        bool denied=false;
        try{plan.execute([](){},[](std::size_t){});}catch(const artwork_identity_error&){denied=true;}
        check(denied&&prepared==2&&writers==0&&journal.plan_dispatched()==0,
              "Preparation-time native mutation escaped final validation");
    }
    phase = "late-preparation-native-denial";
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal,make_artwork_native_identity_reader(),make_artwork_native_destination_reader(),make_artwork_native_version_reader());
        int writers=0,prepared=0;
        auto action=[&](){++writers;writer(positive,"unexpected writer");return true;};
        require(plan.stage(p(positive).c_str(),{},"A",true,0,action,[&](){++prepared;})==admission::added,"Cannot stage first valid preparation");
        require(plan.stage(p(directory / "late-failure.jpg").c_str(),{},"B",true,1,action,[&](){++prepared;throw std::runtime_error("synthetic late preparation failure");})==admission::added,"Cannot stage late preparation failure");
        const auto before=read(positive);
        bool denied=false;
        try{plan.execute([](){},[](std::size_t){});}catch(const std::runtime_error&){denied=true;}
        check(denied&&prepared==2&&writers==0&&journal.plan_dispatched()==0&&read(positive)==before,
              "Late preparation failure partially dispatched native artwork");
    }
    phase = "positive-native-preparation";
    {
        artwork_journal journal;
        artwork_batch_plan plan(journal,make_artwork_native_identity_reader(),make_artwork_native_destination_reader(),make_artwork_native_version_reader());
        int prepared=0,writers=0;
        const auto second=directory / "second-prepared.jpg";
        for(const auto& target : {positive,second}) require(plan.stage(p(target).c_str(),{},"A",true,0,[&,target](){
            require(prepared==2,"Native writer preceded complete preparation");
            ++writers;writer(target,"prepared artwork");return true;
        },[&](){++prepared;})==admission::added,"Cannot stage positive prepared target");
        plan.execute([](){},[](std::size_t){});
        check(prepared==2&&writers==2&&read(positive)=="prepared artwork"&&read(second)=="prepared artwork",
              "Prepared native batch did not reach actual writers");
    }
    phase = "restart-marker";
    {
        const auto marker_path = directory / "artwork-interrupted-v1.pending";
        using marker_type = artwork_restart_marker;
        auto expect_denied = [&](auto&& action) {
            bool denied = false;
            try { action(); } catch (const artwork_identity_error&) { denied = true; }
            return denied;
        };
        {
            marker_type marker(marker_path);
            check(!marker.open_pending(), "Fresh profile falsely requires restart review");
            marker.arm();
            check(GetFileAttributesW(marker_path.c_str()) != INVALID_FILE_ATTRIBUTES,
                  "Restart marker was not visible before dispatch");
            check(expect_denied([&] { marker_type competing(marker_path); competing.arm(); }),
                  "Competing marker reservation was admitted");
            check(expect_denied([&] { marker_type competing(marker_path); competing.open_pending(); }),
                  "Live marker allowed concurrent acknowledgement");
            marker.clear();
        }
        check(!std::filesystem::exists(marker_path), "Successful dispatch did not retire marker");
        const auto target = directory / "restart-writer.jpg";
        const auto second = directory / "restart-writer-second.jpg";
        write(target, "before-interruption");
        {
            marker_type marker(marker_path);
            artwork_journal journal;
            artwork_batch_plan plan(journal);
            check(plan.stage(p(target).c_str(), {}, "A", true, 0, [&] {
                require(GetFileAttributesW(marker_path.c_str()) != INVALID_FILE_ATTRIBUTES, "Original writer began before marker existed");
                writer(target, "first-verified"); return true;
            }) == admission::added, "Cannot stage interrupted native writer");
            check(plan.stage(p(second).c_str(), {}, "B", true, 1, []() -> bool {
                throw std::runtime_error("synthetic second dispatch failure");
            }) == admission::added, "Cannot stage native interruption");
            bool failed = false;
            try { plan.execute([] {}, [](std::size_t) {}, [&] { marker.arm(); }, [&] { marker.clear(); }); }
            catch (const std::runtime_error&) { failed = true; }
            check(failed && read(target) == "first-verified" && !std::filesystem::exists(second) &&
                  GetFileAttributesW(marker_path.c_str()) != INVALID_FILE_ATTRIBUTES, "Partial native dispatch did not preserve interruption evidence");
        }
        check(std::filesystem::file_size(marker_path) == 0, "Restart marker persisted private data");
        // A new instance has no in-memory receipts. A negative acknowledgement
        // must preserve the marker and a fresh writer cannot reserve it.
        {
            marker_type marker(marker_path);
            const bool pending = marker.open_pending();
            artwork_recovery_review restarted;
            int prompts = 0;
            check(pending && !restarted.approve_new_request([&](const char*) { ++prompts; return false; }, pending) &&
                  prompts == 1, "Restart review bypassed explicit denial");
        }
        check(expect_denied([&] { marker_type new_writer(marker_path); new_writer.arm(); }) &&
              read(target) == "first-verified", "Unacknowledged restart allowed a writer");
        {
            marker_type marker(marker_path);
            const bool pending = marker.open_pending();
            artwork_recovery_review restarted;
            check(pending && restarted.approve_new_request([&](const char*) { marker.clear(); return true; }, pending),
                  "Reviewed interruption was not retired");
        }
        check(!std::filesystem::exists(marker_path), "Explicit review left a stale marker");
        {
            marker_type marker(marker_path);
            artwork_journal journal;
            artwork_batch_plan plan(journal);
            int writers = 0;
            require(plan.stage(p(second).c_str(), {}, "B", true, 0, [&] {
                ++writers; writer(second, "fresh-request"); return true;
            }) == admission::added, "Cannot stage fresh request after review");
            plan.execute([] {}, [](std::size_t) {}, [&] { marker.arm(); }, [&] { marker.clear(); });
            check(writers == 1 && read(second) == "fresh-request" && !std::filesystem::exists(marker_path),
                  "Fresh native request did not complete and retire marker");
        }
        // Unknown/foreign contents, hard links and directories must never be
        // removed or interpreted as permission. Do not repair them silently.
        write(marker_path, "foreign-content");
        check(expect_denied([&] { marker_type invalid(marker_path); invalid.open_pending(); }) &&
              read(marker_path) == "foreign-content", "Unexpected marker content was not preserved");
        std::filesystem::remove(marker_path);
        write(marker_path, "");
        const auto alias = directory / "restart-marker-hardlink";
        require(CreateHardLinkW(alias.c_str(), marker_path.c_str(), nullptr) != 0, "Cannot create synthetic marker alias");
        check(expect_denied([&] { marker_type invalid(marker_path); invalid.open_pending(); }) &&
              std::filesystem::exists(alias) && std::filesystem::exists(marker_path), "Hard-linked marker was accepted or removed");
        std::filesystem::remove(alias);
        std::filesystem::remove(marker_path);
        require(std::filesystem::create_directory(marker_path), "Cannot create synthetic marker directory");
        check(expect_denied([&] { marker_type invalid(marker_path); invalid.open_pending(); }) &&
              std::filesystem::is_directory(marker_path), "Marker directory was accepted or removed");
        std::filesystem::remove(marker_path);
        const auto missing_parent = directory / "missing-marker-parent" / "marker.pending";
        check(expect_denied([&] { marker_type unavailable(missing_parent); unavailable.open_pending(); }),
              "Missing marker parent authorized writes");
        check(expect_denied([&] { marker_type unavailable(missing_parent); unavailable.arm(); }),
              "Unavailable marker path authorized dispatch");
    }
    phase = "complete";
    return checks;
}
} // namespace discogger_native_identity_qa
