#include "../discogger_master_versions.h"
#include <cassert>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

struct release { std::string id; std::string title; };
using ptr = std::shared_ptr<release>;
using rows = std::vector<ptr>;
ptr make(const char* id, const char* title) {
    return std::make_shared<release>(release{id,title});
}
int main() {
    const auto old=make("41","stale preview");
    const auto a=make("42","retained clone");
    const auto b=make("43","page one");
    const auto c=make("44","page two");
    const rows staged{old,a,b,c};
    const auto key=[](const ptr& p) { return p->id; };
    const auto noop=[] {};
    unsigned checks=0;
    const auto check=[&](bool ok) {
        if(!ok) throw std::runtime_error("full versions check "+std::to_string(checks+1));
        ++checks;
    };
    const auto select=[&](const rows& source,const std::vector<std::string>& order) {
        return discogger_master::select_full_versions<ptr>(source,order,key,noop);
    };
    auto got=select(staged,{"43","42","44"});
    check(got && *got==rows{b,a,c});
    check(staged==rows{old,a,b,c});
    check(got->at(1)==a && a->title=="retained clone");
    got=select(staged,{});
    check(got && got->empty());
    got=select({},{});
    check(got && got->empty());
    got=select(staged,{"41","42","43","44"});
    check(got && *got==staged);
    check(!select(staged,{"43","999"}));
    check(!select(staged,{"42","42"}));
    check(!select({a,a},{"42"}));
    check(!select({a,make("42","other clone")},{"42"}));
    check(!select({a,nullptr},{"42"}));
    check(!select({a,make("","invalid")},{"42"}));
    check(!select({}, {"42"}));
    // Cancellation during indexing, output construction and final fence.
    for(unsigned stop:{1u,4u,5u,7u,8u}) {
        unsigned calls=0; bool denied=false;
        try {
            (void)discogger_master::select_full_versions<ptr>(staged,{"43","42","44"},key,[&] {
                if(++calls==stop) throw std::runtime_error("cancel");
            });
        } catch(const std::runtime_error&) {denied=true;}
        check(denied && calls==stop && staged==rows{old,a,b,c});
    }
    check(old->title=="stale preview" && a->title=="retained clone");
    std::cout << "FULL_VERSION_MEMBERSHIP_PASS checks=" << checks << '\n';
}
