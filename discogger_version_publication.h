#pragma once
#include "discogger_version_detach.h"
#include <type_traits>
#include <utility>

namespace discogger_tree {
enum class publication_status { rejected, native_incomplete, published };
struct publication_result { publication_status status; std::size_t deleted; };
// The only graph/cache commit boundary: validate the fully prepared plan,
// detach native children and visible iterators, revalidate, transfer map nodes,
// then publish the preallocated graph. Validate must be a pure ownership/graph
// snapshot check (no native messages). No native message or fallible graph
// operation may run between cache transfer and graph publication.
// A native partial failure is NOT a native rollback; old graph/cache remain.
template<class Coordinates, class Plan, class Cache, class Visible, class Native,
         class Current, class Validate, class OnAttempt, class CommitGraph>
publication_result publish_version_cache(Plan& plan, Cache& cache, Visible& visible,
        Native& native, typename Native::handle_type owner,
        std::size_t master_index, int generation, Current current, Validate validate,
        OnAttempt on_attempt, CommitGraph commit_graph) {
    static_assert(std::is_nothrow_invocable_v<CommitGraph&>,
        "canonical graph publication must be preallocated and nonthrowing");
    if (!current() || !validate() || !current() || !plan.can_detach(cache,generation))
        return {publication_status::rejected,0};
    const auto detached=detach_version_children<Coordinates>(cache,visible,native,
        owner,master_index,current,on_attempt);
    if (detached.status!=detach_status::detached)
        return {detached.status==detach_status::rejected ? publication_status::rejected :
            publication_status::native_incomplete,detached.deleted};
    if (!current() || !validate() || !current() || !plan.commit_detached(cache,visible,generation))
        return {publication_status::native_incomplete,detached.deleted};
    commit_graph();
    return {publication_status::published,detached.deleted};
}
} // namespace discogger_tree
