#pragma once

#include "error_manager.h"
#include "discogger_write_safety.h"
#include "tag_deletion_preflight.h"
#include "discogger_async_write_lease.h"
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class file_info_manager;

class read_tags_completion : public completion_notify_dummy, public ErrorManager
{
private:
	const file_info_manager &helper;

public:
	void on_completion(unsigned p_code) override;

	read_tags_completion(const file_info_manager &helper) : helper(helper) {}
};


// The SDK receives borrowed pointers: keep both the list arrays and independent
// copies of the staged physical metadata alive through asynchronous completion.
struct discogger_async_tag_payload {
    pfc::array_t<metadb_handle_ptr> items_to_update;
    pfc::array_t<file_info *> infos_to_write;
    pfc::array_t<const file_info *> original_infos;
    discogger_write_safety::stable_write_copies<file_info_impl> staged_infos;
    discogger_write_safety::stable_write_copies<file_info_impl> original_copies;
    // Independent immutable submission witness, not a byte-integrity proof.
    std::vector<std::string> submitted_identities;
    size_t submitted_count = 0;
};

// Read back physical metadata after failure, with a bounded I/O budget.
// Metadata/ReplayGain are checked; this is not a byte-integrity proof.
discogger_write_safety::failed_write_audit discogger_audit_failed_write(
    const discogger_async_tag_payload& payload, size_t read_limit = 16) noexcept;

class write_tags_completion : public completion_notify_dummy, public ErrorManager
{
    discogger_write_safety::write_completion_gate m_gate;
    std::function<void()> m_after_success;
    std::function<void(const std::string&)> m_report;
    std::function<void()> m_verified_tags;
    discogger_write_safety::async_write_gate::lease m_write_lease;
    // The SDK may retain file_info pointers until this callback runs.
    std::shared_ptr<file_info_manager> m_finfo_manager;
    std::shared_ptr<discogger_async_tag_payload> m_write_payload;
public:
    write_tags_completion(std::function<void()> after_success,
        discogger_write_safety::async_write_gate::lease write_lease,
        std::shared_ptr<file_info_manager> finfo_manager,
        std::shared_ptr<discogger_async_tag_payload> write_payload,
        std::function<void(const std::string&)> report = {}, std::function<void()> verified_tags = {})
        : m_after_success(std::move(after_success)), m_report(std::move(report)), m_verified_tags(std::move(verified_tags)), m_write_lease(std::move(write_lease)),
          m_finfo_manager(std::move(finfo_manager)), m_write_payload(std::move(write_payload)) {}
    void on_completion(unsigned p_code) override;
};



class file_info_impl_wrapper
{
public:
	file_info_impl info;
	// Snapshot taken before Discogger modifies the selected physical file_info.
	file_info_impl original_info;
	std::string physical_identity;
	std::string original_physical_identity;
	bool original_captured = false;
	bool mask = false;
};
typedef std::shared_ptr<file_info_impl_wrapper> file_info_impl_wrapper_ptr;


std::function<std::string(const char*)> metadata_identity_reader();
std::string discogger_native_media_path(const char* path);

class file_info_manager : public std::enable_shared_from_this<file_info_manager>
{
    discogger_write_safety::initial_metadata_read m_initial_read;
    std::string read_stage = "not started";
public:
	metadb_handle_list items;
	pfc::array_t<file_info_impl_wrapper_ptr> info_wrappers;

	file_info_manager() {}
	file_info_manager(metadb_handle_list items) : items(items) {
		const size_t count = items.get_count();
		for (size_t i = 0; i < count; i++) {
			file_info_impl_wrapper_ptr info_wrapper = std::make_shared<file_info_impl_wrapper>();
			info_wrapper->mask = false;
			info_wrappers.append_single(std::move(info_wrapper));
		}
	};

    // A new read or a failed commit invalidates all captured physical snapshots.
    // The next writer must obtain a complete new read before staging any tags.
    void begin_physical_read() {
        m_initial_read.begin();
        discogger_write_safety::revoke_snapshot_batch(info_wrappers.get_count(),
            [&](size_t i) {
                auto& wrapper = info_wrappers[i];
                if (wrapper) {
                    wrapper->original_captured = false;
                    wrapper->mask = false;
                    wrapper->physical_identity.clear();
                    wrapper->original_physical_identity.clear();
                }
            });
    }

	// TODO: replace with async version
	bool read_infos();
	void read_infos_new();

	// Dependent artwork must start only after the async tag write succeeds.
	void write_infos(std::function<void()> after_success,
        discogger_write_safety::async_write_gate::lease write_lease,
        bool tag_deletions_approved = false, std::function<void(const std::string&)> report_status = {},
        std::function<void()> verified_tags = {});

	void copy_from(file_info_manager &other, size_t index) {
		items.add_item(other.items[index]);
		info_wrappers.append_single(other.info_wrappers[index]);
	}

	inline  size_t get_item_count() const {
		return items.get_count();
	}

	inline bool is_item_valid(size_t p_index) const {
		return info_wrappers[p_index]->mask;
	}

	inline file_info_impl & get_item(size_t p_index) {
		return info_wrappers[p_index]->info;
	}

	inline metadb_handle_ptr get_item_handle(size_t p_index) const {
		return items[p_index];
	}

	inline void validate_item(size_t p_index) {
		info_wrappers[p_index]->mask = true;
	}


    // A failed or cancelled SDK write may have partially committed physical
    // files. Revoke every snapshot BEFORE copying old preview values back:
    // file_info_impl assignment can throw, but stale approval must never survive.
    void discard_pending_changes() {
        discogger_write_safety::revoke_before_restore(
            [this]() { begin_physical_read(); },
            [this]() {
                for (size_t index = 0; index < info_wrappers.get_count(); ++index) {
                    auto& wrapper = info_wrappers[index];
                    if (wrapper) wrapper->info = wrapper->original_info;
                }
            });
    }

	inline void invalidate_all() {
        // Never capture empty/stale projected tags as the original physical file.
        if (!m_initial_read.ready())
            throw foo_discogs_exception((std::string("Tagging stopped: complete physical metadata could not be read. No tags were submitted. Stage: ") + read_stage).c_str());
        if (items.get_count() != info_wrappers.get_count())
            throw foo_discogs_exception("Tagging stopped: physical metadata count changed after the read.");
		const size_t count = info_wrappers.get_count();
        // Validate the entire batch before changing any original snapshot.
        for (size_t p_index = 0; p_index < count; ++p_index) {
            if (!info_wrappers[p_index] || !info_wrappers[p_index]->mask)
                throw foo_discogs_exception("Tagging stopped: incomplete physical metadata snapshot.");
        }
		for (size_t p_index = 0; p_index < count; p_index++) {
			auto& wrapper = info_wrappers[p_index];
			wrapper->original_info = wrapper->info;
			wrapper->original_physical_identity = wrapper->physical_identity;
			wrapper->original_captured = true;
			wrapper->mask = false;
		}
	}
};
typedef std::shared_ptr<file_info_manager> file_info_manager_ptr;
