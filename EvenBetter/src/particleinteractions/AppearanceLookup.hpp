#pragma once
#include "UpstreamAppearanceData.hpp"
#include "BillboardGeometry.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
namespace particle_interactions {
inline const appearance_data::Appearance* findAppearance(std::string_view id)noexcept{
 for(const auto& a:appearance_data::appearances)if(id==a.id)return &a;
 return nullptr;
}
// Appearance values are sampled once at spawn, as in the upstream Java mod.
template<class Random> bool appearanceValue(unsigned index, Random& next, double& out) noexcept {
 if(index>=std::size(appearance_data::providers))return false;
 const auto& p=appearance_data::providers[index];
 if(!p.count||p.begin>std::size(appearance_data::providerValues)||p.count>std::size(appearance_data::providerValues)-p.begin)return false;
 if(std::string_view(p.kind)=="range"){
  if(p.count!=2)return false; const double u=double(next()>>11)*(1.0/9007199254740992.0);
  out=appearance_data::providerValues[p.begin]+u*(appearance_data::providerValues[p.begin+1]-appearance_data::providerValues[p.begin]);
 } else if(std::string_view(p.kind)=="values"){
  const std::uint64_t n=p.count,threshold=std::uint64_t(-n)%n;std::uint64_t r;unsigned attempts=0;
  do{r=next();if(++attempts>128)return false;}while(r<threshold);
  out=appearance_data::providerValues[p.begin+r%n];
 } else return false;
 return std::isfinite(out);
}
struct AppearanceMotion {float scale{},spin{},previousSpin{},speed{},maxSpeed{},acceleration{};};
template<class Random> bool initialAppearance(const appearance_data::Appearance& a,Random& rng,AppearanceMotion& out) noexcept {
 double scale,angle,speed,maxSpeed,accel;
 if(!appearanceValue(a.scale,rng,scale)||!appearanceValue(a.rotation,rng,angle)||!appearanceValue(a.speed,rng,speed)||!appearanceValue(a.maxSpeed,rng,maxSpeed)||!appearanceValue(a.acceleration,rng,accel))return false;
 if(scale<=0||scale>1024||maxSpeed<0||maxSpeed>100||std::abs(speed)>100||std::abs(accel)>100)return false;
 out={float(scale/16),float(angle*0.017453292519943295),float(angle*0.017453292519943295),float(speed),float(maxSpeed),float(accel)};return true;
}
inline void tickAppearance(AppearanceMotion& a,bool onGround) noexcept {
 bool reached=a.acceleration<0?a.speed<=-a.maxSpeed:a.speed>=a.maxSpeed;
 if(!reached)a.speed+=a.acceleration/2; a.previousSpin=a.spin;
 if(!onGround)a.spin+=a.speed/6.5f;
}
// randomOnSpawn must be saved at spawn to avoid leaf sprite flickering.
inline const appearance_data::Sprite* appearanceSprite(const appearance_data::Appearance& a,double age,double randomOnSpawn,double randomPerTick)noexcept{
 if(std::string_view(a.textureKind)!="sprites"||!a.count||a.begin>std::size(appearance_data::sprites)||a.count>std::size(appearance_data::sprites)-a.begin)return nullptr;
 double sample=0;const std::string_view cycle=a.cycle;
 if(cycle=="age_cycle")sample=age;
 else if(cycle=="random_on_spawn")sample=randomOnSpawn;
 else if(cycle=="random_per_tick")sample=randomPerTick;
 else return nullptr;
 if(!std::isfinite(sample))return nullptr;
 sample=std::clamp(sample,0.0,1.0);auto i=std::min(static_cast<unsigned>(sample*a.count),a.count-1);
 return &appearance_data::sprites[a.begin+i];
}
// When Java vanilla leaf sprites are unavailable, use bundled generic leaf art.
// This is an approximation, not the original vanilla texture.
inline const appearance_data::Sprite* availableAppearanceSprite(const appearance_data::Appearance& a,double age,double spawn,double perTick)noexcept {
 auto* original=appearanceSprite(a,age,spawn,perTick);if(original&&original->inAtlas)return original;
 const std::string_view id=a.id;
 if(id=="leaf/cherry_leaves"||id=="leaf/pale_oak_leaves"||id=="leaf/red_poplar_leaves"||id=="leaf/orange_poplar_leaves"||id=="leaf/yellow_poplar_leaves"){
  auto* fallback=findAppearance("leaf/generic_leaves");return fallback?appearanceSprite(*fallback,age,spawn,perTick):nullptr;
 }
 return original;
}
inline bool spriteUV(const appearance_data::Sprite* s,UVRect& out)noexcept{
 if(!s||!s->inAtlas)return false;
 out={s->u0,s->v0,s->u1,s->v1};return true;
}
}
