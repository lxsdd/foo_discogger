#pragma once
#include <atomic>
#include <cstddef>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace discogger_ui {
// Worker-owned cancellation evidence: never dereference a dialog from I/O.
using preview_cancel_token = std::shared_ptr<std::atomic_bool>;
inline bool preview_cancelled(const preview_cancel_token& token) noexcept {
    return token && token->load(std::memory_order_acquire);
}
enum class preview_job_kind { remote, local, links };
struct preview_slot {
    preview_job_kind kind;
    std::size_t index;
    bool artist;
    bool operator<(const preview_slot& other) const noexcept {
        return std::tie(kind,index,artist)<std::tie(other.kind,other.index,other.artist);
    }
};
struct lazy_artwork_job {
    preview_slot slot;
    bool network;
};
// Automatic artwork-pane demand: one selected-edition cover, a bounded
// cache-only batch, and local types. Full remote images remain accessible
// through the existing explicit Fetch artwork command.
inline std::vector<lazy_artwork_job> artwork_pane_jobs(
    std::size_t albums, std::size_t artists, std::size_t local_types,
    std::size_t cache_limit=12) {
    std::vector<lazy_artwork_job> out;
    if (albums) out.push_back({{preview_job_kind::remote,0,false},true});
    for (std::size_t i=1;i<albums && cache_limit;++i,--cache_limit)
        out.push_back({{preview_job_kind::remote,i,false},false});
    for (std::size_t i=0;i<artists && cache_limit;++i,--cache_limit)
        out.push_back({{preview_job_kind::remote,i,true},false});
    for (std::size_t i=0;i<local_types;++i)
        out.push_back({{preview_job_kind::local,i,false},false});
    return out;
}
// UI-thread-only request ledger. The only cross-thread state is its atomic
// cancellation token; active native ownership and version fences are separate.
class lazy_artwork_requests {
    struct request {
        preview_cancel_token token;
        bool network=false;
        bool keep_for_preview=false;
        bool settled=false;
        bool ready=false;
    };
    bool artwork_open_=false;
    std::map<preview_slot,request> slots_;
    static void cancel(request& value) noexcept {
        if (value.token && !value.settled) value.token->store(true,std::memory_order_release);
    }
public:
    lazy_artwork_requests()=default;
    lazy_artwork_requests(const lazy_artwork_requests&)=delete;
    ~lazy_artwork_requests(){cancel_all();}
    void open_artwork() noexcept {
        if (artwork_open_) return;
        // Reopening via the user's artwork-pane command is a new bounded
        // demand. Permit a fresh attempt after a failed or empty result,
        // never from repeated refresh calls while the pane remains open.
        // Keep successful and in-flight work, and do not touch link queries.
        for (auto it=slots_.begin(); it!=slots_.end();) {
            if (it->first.kind!=preview_job_kind::links &&
                it->second.settled && !it->second.ready)
                it=slots_.erase(it);
            else ++it;
        }
        artwork_open_=true;
    }
    void close_artwork() noexcept {
        artwork_open_=false;
        for(auto it=slots_.begin();it!=slots_.end();) {
            auto& value=it->second;
            if(!value.settled && !value.keep_for_preview && it->first.kind!=preview_job_kind::links){
                cancel(value);it=slots_.erase(it);
            } else ++it;
        }
    }
    void cancel_links() noexcept {
        auto it=slots_.find({preview_job_kind::links,0,false});
        if(it!=slots_.end()&&!it->second.settled){cancel(it->second);slots_.erase(it);}
    }
    void cancel_all() noexcept {
        artwork_open_=false;
        for(auto& row:slots_)cancel(row.second);
        slots_.clear();
    }
    preview_cancel_token begin(preview_slot slot, bool network, bool explicit_request=false,
                               bool preview_cover=false) {
        const bool cover=slot.kind==preview_job_kind::remote&&!slot.artist&&slot.index==0;
        if(preview_cover&&!cover) return {};
        if(slot.kind==preview_job_kind::links){if(!explicit_request)return {};}
        else if(!artwork_open_&&!preview_cover)return {};
        auto it=slots_.find(slot);
        if(it!=slots_.end()){
            auto& old=it->second;
            if(!old.settled){
                // Only a real local refresh or cache→network upgrade may
                // supersede in-flight work. Duplicate network clicks coalesce.
                const bool supersede=(explicit_request&&slot.kind==preview_job_kind::local)||
                    (network&&!old.network);
                if(!supersede){
                    old.keep_for_preview=old.keep_for_preview||preview_cover;
                    return {};
                }
                preview_cover=preview_cover||old.keep_for_preview;
                // Allocate first so an allocation failure does not invalidate active work.
                auto token=std::make_shared<std::atomic_bool>(false);
                cancel(old);
                old={token,network,preview_cover,false,false};
                return token;
            } else if(!explicit_request&&(old.ready||old.network||!network))return {};
        }
        auto token=std::make_shared<std::atomic_bool>(false);
        slots_[slot]={token,network,preview_cover,false,false};
        return token;
    }
    // A canceled/late A→B→A callback cannot settle a new slot or publish.
    // Null ticket is reserved for the legacy native regression constructor.
    bool complete(preview_slot slot,const preview_cancel_token& token,bool ready) noexcept {
        if(!token)return true;
        auto it=slots_.find(slot);
        if(it==slots_.end()||it->second.token!=token||it->second.settled||
            preview_cancelled(token))return false;
        it->second.settled=true;
        it->second.ready=ready;
        return true;
    }
};
}
