#include "../discogger_pending_expansion.h"
#include <iostream>
#include <stdexcept>

int main() {
    int a=1,b=2,c=3;
    discogger_tree::pending_expansions<int*> pending;
    unsigned checks=0;
    const auto check=[&](bool ok) {
        if (!ok) throw std::runtime_error("pending expansion check failed");
        ++checks;
    };
    check(!pending.take(&a,1));
    pending.remember(nullptr,1);
    check(!pending.contains(nullptr,1));
    for (bool reverse:{false,true}) {
        pending.remember(&a,1);
        pending.remember(&a,1);
        pending.remember(&b,1);
        check(pending.contains(&a,1) && pending.contains(&b,1));
        auto first=reverse?&b:&a;
        auto second=reverse?&a:&b;
        check(pending.take(first,1));
        check(!pending.take(first,1));
        check(pending.contains(second,1));
        check(pending.take(second,1));
    }
    pending.remember(&a,1);
    pending.remember(&b,1);
    pending.cancel(&a);
    check(!pending.take(&a,1) && pending.contains(&b,1));
    pending.remember(&a,2);
    check(!pending.contains(&b,1) && !pending.take(&b,2));
    check(!pending.take(&a,1) && pending.contains(&a,2));
    pending.remember(&c,2);
    pending.clear();
    check(!pending.take(&a,2) && !pending.take(&c,2));
    pending.remember(&a,2);
    check(pending.take(&a,2));
    std::cout << "PENDING_EXPANSION_PASS checks=" << checks << '\n';
}
