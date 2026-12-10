#pragma once
// Small, game-independent rule primitives. This is NOT a complete upstream
// JSON loader; it intentionally refuses unknown/missing predicates.
#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>
namespace particle_interactions {
struct StateProperty {std::string key,value;};
struct StateRef {std::string_view id;std::vector<StateProperty> properties;std::vector<std::string> tags;};
struct StatePattern {std::string id;std::vector<StateProperty> properties;};
struct BlockList {std::vector<std::string> blocks,tags;std::vector<StatePattern> states;};
inline std::string_view identifier(std::string_view s) noexcept {
 constexpr std::string_view prefix="minecraft:";
 return s.starts_with(prefix)?s.substr(prefix.size()):s;
}
inline bool hasProperty(const StateRef& s,const StateProperty& p)noexcept{
 for(const auto& x:s.properties)if(x.key==p.key&&x.value==p.value)return true;
 return false;
}
inline bool matches(const BlockList& list,const StateRef& s)noexcept{
 if(s.id.empty())return false;
 for(const auto& b:list.blocks)if(identifier(b)==identifier(s.id))return true;
 for(const auto& required:list.tags)for(const auto& actual:s.tags)if(identifier(required)==identifier(actual))return true;
 for(const auto& pattern:list.states){if(identifier(pattern.id)!=identifier(s.id))continue;
  if(std::all_of(pattern.properties.begin(),pattern.properties.end(),[&](const auto& p){return hasProperty(s,p);}))return true;}
 return false;
}
struct WeightedChoice{std::string value;std::uint32_t weight;};
// Rejection sampling avoids modulo bias; invalid/empty weighted rules fail closed.
template<class Random> const WeightedChoice* weighted(const std::vector<WeightedChoice>& choices,Random&& next) noexcept{
 std::uint64_t total=0;for(auto& c:choices){if(c.value.empty())return nullptr;if(std::numeric_limits<std::uint64_t>::max()-total<c.weight)return nullptr;total+=c.weight;}if(!total)return nullptr;
 const auto threshold=std::uint64_t(-total)%total;
 std::uint64_t r=0;unsigned tries=0;do{r=next();if(++tries>128)return nullptr;}while(r<threshold);
 auto pick=r%total;for(auto& c:choices){if(pick<c.weight)return &c;pick-=c.weight;}return nullptr;
}
}
