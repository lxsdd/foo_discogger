#pragma once
#include <cstddef>
#include <string>

namespace discogger_search {
// QA observation of input evidence only. No identifiers, title/artist
// strings, URLs or decisions; never authorize selection or a write.
struct preselection_probe {
    bool sole_original=false, complete=false, simple=false,
         valid_id=false, credit_equal=false, title_equal=false;
    std::size_t exact=0, other=0, masters=0, releases=0, credits=0;
};
inline std::string preselection_probe_text(const preselection_probe& p) {
    return " [preselect sole="+std::to_string(p.sole_original)+
        " complete="+std::to_string(p.complete)+
        " exact="+std::to_string(p.exact)+" other="+std::to_string(p.other)+
        " masters="+std::to_string(p.masters)+" releases="+std::to_string(p.releases)+
        " credits="+std::to_string(p.credits)+" simple="+std::to_string(p.simple)+
        " id="+std::to_string(p.valid_id)+" credit="+std::to_string(p.credit_equal)+
        " title="+std::to_string(p.title_equal)+"]";
}
}
