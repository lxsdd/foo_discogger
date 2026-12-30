#pragma once
#include "discogger_match_policy.h"
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include <algorithm>
namespace discogger_match_review {
using discogger_match_policy::match_basis;
constexpr std::size_t row_limit=1024, display_limit=128;
struct Scope{bool pair=false;std::size_t row=0;bool ambiguous_selection=false;};
inline Scope review_scope(std::size_t remote_count,std::size_t local_count,std::size_t remote_row,std::size_t local_row,std::size_t invalid) noexcept{
 if(remote_count==0&&local_count==0)return {};
 if(remote_count>1||local_count>1||
    (remote_count==1&&remote_row==invalid)||(local_count==1&&local_row==invalid)||
    (remote_count==1&&local_count==1&&remote_row!=local_row))return {false,0,true};
 return {true,local_count==1?local_row:remote_row,false};
}
enum class Kind{paired,missing_local,missing_remote,stale};
struct Row{Kind kind=Kind::stale;std::size_t file=0,disc=0,track=0;match_basis basis=match_basis::none;};
inline std::string too_large(std::size_t remote,std::size_t local){
 return "Track matching overview (read only)\r\nDiscogs rows: "+std::to_string(remote)+
     " | Local rows: "+std::to_string(local)+"\r\n"+
     "Not scanned: more than 1024 displayed rows. Select one corresponding row for detailed review. No tags are changed.";
}
inline std::string overview(std::size_t remote,std::size_t local,const std::vector<Row>& rows,bool ambiguous){
 const auto total=(std::max)(remote,local);
 if(total>row_limit)return too_large(remote,local);
 if(rows.size()!=total)return "Track matching overview unavailable: the displayed rows changed. Reopen or review the current lists.";
 std::map<std::size_t,std::size_t> files;std::map<std::pair<std::size_t,std::size_t>,std::size_t> tracks;
 for(const auto& row:rows)if(row.kind==Kind::paired){++files[row.file];++tracks[{row.disc,row.track}];}
 std::size_t paired=0,missing_l=0,missing_r=0,stale=0,duplicate=0,unrecorded=0,assumed=0;
 std::vector<std::size_t> attention,recorded;
 const auto dup=[&](const Row& row){return row.kind==Kind::paired&&(files[row.file]>1||tracks[{row.disc,row.track}]>1);};
 for(std::size_t i=0;i<rows.size();++i){const auto& row=rows[i];bool needs=true;
  switch(row.kind){case Kind::paired:++paired;
   if(dup(row))++duplicate;
   if(row.basis==match_basis::none)++unrecorded;
   else if(row.basis==match_basis::assumed_order)++assumed;
   else needs=dup(row);
   break;
   case Kind::missing_local:++missing_l;break;
   case Kind::missing_remote:++missing_r;break;
   case Kind::stale:++stale;break;}
  (needs?attention:recorded).push_back(i);
 }
 std::string text="Track matching overview (read only)\r\n";
 if(ambiguous)text+="Multiple or different rows selected. Showing all displayed pairs, not a guessed selection.\r\n";
 text+="Discogs rows: "+std::to_string(remote)+" | Local rows: "+std::to_string(local)+"\r\n"+
     "Paired visible rows: "+std::to_string(paired)+"\r\n"+
     "No local file: "+std::to_string(missing_l)+" | No Discogs track: "+std::to_string(missing_r)+" | Stale/unavailable: "+std::to_string(stale)+"\r\n"+
     "Rows with duplicate file/track identity: "+std::to_string(duplicate)+"\r\n"+
     "Pair without recorded match basis: "+std::to_string(unrecorded)+" | Assumed order: "+std::to_string(assumed)+"\r\n"+
     "Historical matching evidence only; not a new verification or write approval.\r\n"+
     "Select one corresponding row in the track lists to see title, version, duration and alternatives. Preview tags before writing.\r\n\r\n";
 if(rows.empty())return text+"No displayed rows.";
 const auto detail=[&](std::size_t i){
  const auto& row=rows[i];std::string line="Row "+std::to_string(i+1)+": ";
  switch(row.kind){
   case Kind::paired:
    line+="File #"+std::to_string(row.file+1)+" -> Disc "+std::to_string(row.disc+1)+", track "+std::to_string(row.track+1)+" | "+discogger_match_policy::basis_label(row.basis);
    if(dup(row))line+=" | DUPLICATE IDENTITY";
    break;
   case Kind::missing_local:line+="No local file";break;
   case Kind::missing_remote:line+="No Discogs track";break;
   case Kind::stale:line+="Displayed identity unavailable";break;
  }
  return line+"\r\n";
 };
 std::size_t shown=0;
 if(!attention.empty()){text+="Check first:\r\n";for(auto i:attention){if(shown==display_limit)break;text+=detail(i);++shown;}}
 if(shown<display_limit&&!recorded.empty()){text+="\r\nOther recorded pairs:\r\n";for(auto i:recorded){if(shown==display_limit)break;text+=detail(i);++shown;}}
 if(shown<rows.size())text+="\r\nShowing "+std::to_string(shown)+" of "+std::to_string(rows.size())+" rows; counts include all displayed rows.";
 return text;
}
}
