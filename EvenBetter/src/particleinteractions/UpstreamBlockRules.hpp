#pragma once
// Pure data evaluator matching the shipped upstream default override rule files.
// Identifiers, tags and property values are Java data; callers MUST translate
// Bedrock registry identifiers and states before using this in Minecraft.
#include "RuleEngine.hpp"
#include "UpstreamBlockData.hpp"
namespace particle_interactions {
inline bool upstreamListMatches(std::string_view name,const StateRef& state)noexcept{
 if(state.id.empty())return false;
 for(const auto& entry:upstream::lists){if(name!=entry.list)continue;
  const std::string_view kind=entry.kind;
  if(kind=="block"&&identifier(entry.value)==identifier(state.id))return true;
  if(kind=="tag")for(const auto& tag:state.tags)if(identifier(entry.value)==identifier(tag))return true;
  if(kind=="state"&&identifier(entry.value)==identifier(state.id))for(const auto& p:state.properties)if(p.key==entry.property&&p.value==entry.expected)return true;
 }return false;
}
inline std::vector<WeightedChoice> upstreamBlockOverrides(const StateRef& state,std::string_view origin){
 std::vector<WeightedChoice> result;
 for(const auto& w:upstream::weights){
  if(w.origin!=std::string_view("default")&&w.origin!=origin)continue;
  if(!upstreamListMatches(w.list,state))continue;
  bool hasOriginExclusions=false,excluded=false;
  for(const auto& e:upstream::exclusions)if(e.overrideId==std::string_view(w.overrideId)&&e.origin==origin){hasOriginExclusions=true;break;}
  const auto exclusionOrigin=hasOriginExclusions?origin:std::string_view("default");
  for(const auto& e:upstream::exclusions)if(e.overrideId==std::string_view(w.overrideId)&&e.origin==exclusionOrigin&&upstreamListMatches(e.list,state)){excluded=true;break;}
  if(excluded)continue;
  auto existing=std::find_if(result.begin(),result.end(),[&](const WeightedChoice& x){return x.value==w.overrideId;});
  if(existing==result.end())result.push_back({w.overrideId,w.weight});
  else if(w.weight<=std::numeric_limits<std::uint32_t>::max()-existing->weight)existing->weight+=w.weight;
  else return {}; // fail closed on overflow
 }
 result.erase(std::remove_if(result.begin(),result.end(),[](const auto& x){return x.weight==0;}),result.end());
 return result; // empty => upstream default preset; caller implements fallback
}
}
