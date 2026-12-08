#include "../discogger_version_expand.h"
#include <iostream>
#include <stdexcept>

int main() {
    using discogger_tree::decide_version_expand;
    using A=discogger_tree::version_expand_action;
    unsigned checks=0;
    const auto check=[&](bool ok) {
        if(!ok) throw std::runtime_error("version expansion check failed");
        ++checks;
    };
    // Explicit, independently enumerated truth table. Row bits: loaded,
    // has previews, partial search, restoring. No cache-added bit may
    // suppress a retry: the policy intentionally does not take that flag.
    const A expected[]={
        A::request_versions,A::defer,A::request_versions,A::defer,
        A::request_versions,A::local_rows,A::local_rows,A::local_rows,
        A::local_rows,A::local_rows,A::local_rows,A::local_rows,
        A::local_rows,A::local_rows,A::local_rows,A::local_rows
    };
    for(unsigned i=0;i<16;++i)
        check(decide_version_expand((i&8)!=0,(i&4)!=0,(i&2)!=0,(i&1)!=0)==expected[i]);
    // A failed request does not complete the model; a later explicit expand
    // must still request, even with cached partial rows. A successful empty
    // completion must not start another request.
    for(bool preview:{false,true}) {
        for(int retry=0;retry<3;++retry)
            check(decide_version_expand(false,preview,false,false)==A::request_versions);
        check(decide_version_expand(true,false,false,false)==A::local_rows);
    }
    bool restoring=false;
    {
        discogger_tree::scoped_version_restore outer(restoring);
        check(restoring);
        {
            discogger_tree::scoped_version_restore inner(restoring);
            check(restoring);
        }
        check(restoring);
        check(decide_version_expand(false,false,false,restoring)==A::defer);
    }
    check(!restoring);
    try {
        discogger_tree::scoped_version_restore scope(restoring);
        check(restoring);
        throw std::runtime_error("synthetic unwind");
    } catch (const std::runtime_error&) {}
    check(!restoring);
    restoring=true;
    { discogger_tree::scoped_version_restore scope(restoring); check(restoring); }
    check(restoring);
    std::cout << "VERSION_EXPAND_PASS checks=" << checks << '\n';
}
