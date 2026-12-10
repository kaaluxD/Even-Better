#pragma once
// Subset of upstream instantiation; events, wind, bounce, collision dimensions,
// rendering, component overrides, and appearance are NOT implemented.
#include "ParticleSimulation.hpp"
#include "UpstreamParticleData.hpp"
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string_view>
namespace particle_interactions {
inline const particledata::Definition* findParticleDefinition(std::string_view id)noexcept{
 for(const auto& p:particledata::definitions)if(id==p.id)return &p;
 return nullptr;
}
template<class R> bool sampleProvider(unsigned index,R& next,double& out)noexcept{
 if(index>=std::size(particledata::providers))return false;
 const auto& p=particledata::providers[index];
 if(!p.count||p.begin>std::size(particledata::values)||p.count>std::size(particledata::values)-p.begin)return false;
 if(std::string_view(p.kind)=="range"){
  if(p.count!=2)return false;
  double u=double(next()>>11)*(1.0/9007199254740992.0);
  out=particledata::values[p.begin]+u*(particledata::values[p.begin+1]-particledata::values[p.begin]);return true;
 }
 if(std::string_view(p.kind)=="values"){
  const std::uint64_t n=p.count,threshold=std::uint64_t(-n)%n;std::uint64_t r=0;unsigned tries=0;
  do{r=next();if(++tries>128)return false;}while(r<threshold);
  out=particledata::values[p.begin+r%n];return true;
 }return false;
}
template<class R> bool makeParticle(const particledata::Definition& d,SimVec position,SimVec velocity,R&& next,Particle& out)noexcept{
 Particle p{};p.position=p.previous=position;
 auto uniform=[&](){return double(next()>>11)*(1.0/9007199254740992.0);};
 p.velocity={velocity.x+(uniform()*2-1)*d.randomX,velocity.y+(uniform()*2-1)*d.randomY,velocity.z+(uniform()*2-1)*d.randomZ};
 p.decay={d.decayX,d.decayY,d.decayZ};double lifetime=0;
 if(!sampleProvider(d.gravity,next,p.gravity)||!sampleProvider(d.gravityDecay,next,p.gravityDecay)||!sampleProvider(d.lifetime,next,lifetime)||!sampleProvider(d.buoyancy,next,p.buoyancy)||!sampleProvider(d.friction,next,p.friction))return false;
 if(!std::isfinite(lifetime)||lifetime<.5||lifetime>12000)return false;
 p.lifetime=static_cast<std::uint32_t>(std::floor(lifetime+0.5));
 if(!valid(p))return false;
 out=p;return true;
}
}
