#pragma once
// Resolves built-in override emitter graphs. Does not spawn particles; Bedrock
// state/biome conversion, component decoding, and renderer remain TODO.
#include "UpstreamEmittersData.hpp"
#include "UpstreamBlockRules.hpp"
#include <cstdint>
#include <limits>
#include <string_view>
namespace particle_interactions {
struct EmitterContext {StateRef block;int rawLight{-1};bool swampBiomeTag{};bool biomeKnown{};std::string_view entityId{};};
inline bool emitterCondition(const emitdata::Condition& c,const EmitterContext& ctx)noexcept {
 std::string_view type=c.type;
 if(type=="block")return upstreamListMatches(c.value,ctx.block);
 if(type=="raw_light")return ctx.rawLight>=0&&ctx.rawLight>=c.min&&ctx.rawLight<=c.max;
 if(type=="biome")return std::string_view(c.value)=="swampy"&&ctx.biomeKnown&&ctx.swampBiomeTag;
 if(type=="block_property"){
  std::string_view property=c.value;auto split=property.find('=');if(split==property.npos)return false;
  for(const auto& p:ctx.block.properties)if(p.key==property.substr(0,split)&&p.value==property.substr(split+1))return true;
  return false;
 }
 if(type=="entity"){
  const auto id=identifier(ctx.entityId);const std::string_view list=c.value;
  return (list=="glow_item_frames"&&id=="glow_item_frame")||(list=="spectral_arrows"&&id=="spectral_arrow");
 }
 return false;
}
template<class Random> const emitdata::Node* resolveEmitter(std::string_view id,std::string_view origin,const EmitterContext& ctx,Random&& next)noexcept{
 const emitdata::Root* root=nullptr;const emitdata::Root* fallback=nullptr;
 for(const auto& r:emitdata::roots){if(id!=r.overrideId)continue;if(origin==r.origin)root=&r;if(std::string_view(r.origin)=="default")fallback=&r;}
 if(!root)root=fallback;
 if(!root)return nullptr;
 auto index=root->node;
 for(unsigned depth=0;depth<16;++depth){
  if(index>=std::size(emitdata::nodes))return nullptr;
  const auto& n=emitdata::nodes[index];const std::string_view type=n.type;
  if(type=="rules"){
   if(n.begin>std::size(emitdata::edges)||n.count>std::size(emitdata::edges)-n.begin)return nullptr;
   index=n.fallback;
   for(unsigned i=0;i<n.count;++i){const auto& e=emitdata::edges[n.begin+i];
    if(e.conditionStart>std::size(emitdata::conditions)||e.conditionCount>std::size(emitdata::conditions)-e.conditionStart)return nullptr;
    bool match=true;for(unsigned j=0;j<e.conditionCount;++j)if(!emitterCondition(emitdata::conditions[e.conditionStart+j],ctx)){match=false;break;}
    if(match){index=e.child;break;}
   }continue;
  }
  if(type=="random"){
   if(n.begin>std::size(emitdata::edges)||n.count>std::size(emitdata::edges)-n.begin)return nullptr;
   std::uint64_t total=0;for(unsigned i=0;i<n.count;++i)total+=emitdata::edges[n.begin+i].weight;if(!total)return nullptr;
   const std::uint64_t threshold=std::uint64_t(-total)%total;std::uint64_t r=0;unsigned tries=0;
   do{r=next();if(++tries>128)return nullptr;}while(r<threshold);r%=total;
   bool found=false;for(unsigned i=0;i<n.count;++i){const auto& e=emitdata::edges[n.begin+i];if(r<e.weight){index=e.child;found=true;break;}r-=e.weight;}if(!found)return nullptr;continue;
  }
  if(type=="particle_interactions"||type=="special_particle"||type=="vanilla"||type=="empty")return &n;
  return nullptr;
 }return nullptr;
}
}
