#pragma once
// Standalone subset of ParticleInteractionsParticle.tick, adapted from the
// Enchanted-Games Particle Interactions source (CC BY-NC 4.0). Not a complete
// Java-to-Bedrock conversion: no wind, swirl, spin, events or fluid detection.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
namespace particle_interactions {
struct SimVec { double x{},y{},z{}; };
struct Particle {
 SimVec position{},previous{},velocity{};
 SimVec decay{1,1,1};
 double gravity{},gravityDecay{1},buoyancy{},friction{0.98};
 std::uint32_t age{},lifetime{};
 bool onGround{},inFluid{},onFluid{},removed{};
};
inline bool valid(const Particle& p)noexcept{
 const double numbers[]={p.position.x,p.position.y,p.position.z,p.velocity.x,p.velocity.y,p.velocity.z,p.decay.x,p.decay.y,p.decay.z,p.gravity,p.gravityDecay,p.buoyancy,p.friction};
 for(double n:numbers)if(!std::isfinite(n)||std::abs(n)>1000000.0)return false;
 return p.lifetime>0&&p.lifetime<=12000&&p.age<=p.lifetime&&p.friction>=0&&p.friction<=1;
}
// move receives proposed displacement and returns actual movement after
// collision, plus updated ground flag. Call on owning thread only.
template<typename Move> bool tick(Particle& p,Move&& move){
 if(p.removed)return false;
 p.previous=p.position;
 if(p.age++>=p.lifetime){p.removed=true;return false;}
 if(p.onFluid)p.velocity.y*=0.5;
 else if(!p.onGround||p.inFluid)p.velocity.y-=0.04*p.gravity*(p.inFluid?-p.buoyancy:1.0);
 const auto actual=move(p,p.velocity);
 p.position.x+=actual.x;p.position.y+=actual.y;p.position.z+=actual.z;
 if(p.onGround){p.velocity.x*=1-p.friction;p.velocity.z*=1-p.friction;}
 p.velocity.x*=p.decay.x;p.velocity.y*=p.decay.y;p.velocity.z*=p.decay.z;p.gravity*=p.gravityDecay;
 if(!valid(p)){p.removed=true;return false;}return true;
}
template<std::size_t Capacity> class ParticlePool {
 static_assert(Capacity>0);
 std::array<Particle,Capacity> particles_{};std::size_t size_{};
public:
 bool add(Particle p)noexcept{if(size_==Capacity||p.removed||!valid(p))return false;p.previous=p.position;particles_[size_++]=p;return true;}
 template<typename Move> void update(Move&& move){std::size_t i=0;while(i<size_){if(tick(particles_[i],move)){++i;continue;}particles_[i]=particles_[--size_];}}
 void clear()noexcept{size_=0;}
 std::size_t size()const noexcept{return size_;}
 const Particle& operator[](std::size_t i)const noexcept{return particles_[i];}
};
inline SimVec interpolated(const Particle& p,double alpha)noexcept{
 if(!std::isfinite(alpha))alpha=0;
 alpha=std::clamp(alpha,0.0,1.0);
 return {p.previous.x+(p.position.x-p.previous.x)*alpha,p.previous.y+(p.position.y-p.previous.y)*alpha,p.previous.z+(p.position.z-p.previous.z)*alpha};
}
}
