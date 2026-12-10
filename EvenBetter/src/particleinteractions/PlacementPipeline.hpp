#pragma once
// CPU-only placement orchestrator, not hooked to Minecraft. Upstream block
// states must first be translated to Java-style StateRef by a validated adapter.
#include "PlacementPolicy.hpp"
#include "UpstreamBlockRules.hpp"
#include "UpstreamEmitters.hpp"
#include "UpstreamParticleFactory.hpp"
#include <cstdint>
#include <string_view>
namespace particle_interactions {
struct PlacementStats {unsigned examined{},custom{},vanilla{},empty{},unsupported{};};
template<class RNG,class Custom,class Vanilla> PlacementStats simulatePlacement(const StateRef& state,BlockPos block,Vec3 lo,Vec3 hi,unsigned density,RNG&& rng,Custom&& custom,Vanilla&& vanilla,const char* origin="block/placed"){
 PlacementStats result{};
 auto overrides=upstreamBlockOverrides(state,origin);
 if(overrides.empty())overrides.push_back({"vanilla",1});
 EmitterContext context{state};
 auto emitAt=[&](Vec3 offset){

  ++result.examined;
  auto choice=weighted(overrides,rng);if(!choice){++result.unsupported;return;}
  auto emitter=resolveEmitter(choice->value,origin,context,rng);if(!emitter){++result.unsupported;return;}
  std::string_view type=emitter->type;
  if(type=="empty"){++result.empty;return;}
  SimVec world{double(block.x)+offset.x,double(block.y)+offset.y,double(block.z)+offset.z};
  SimVec velocity{(offset.x-(lo.x+hi.x)*.5)*emitter->vx,(offset.y-(lo.y+hi.y)*.5)*emitter->vy,(offset.z-(lo.z+hi.z)*.5)*emitter->vz};
  if(type=="vanilla"||type=="special_particle"){vanilla(*emitter,world,velocity);++result.vanilla;return;}
  if(type!="particle_interactions"){++result.unsupported;return;}
  auto def=findParticleDefinition(emitter->particle);if(!def){++result.unsupported;return;}
  Particle particle{};if(!makeParticle(*def,world,velocity,rng,particle)){++result.unsupported;return;}
  // Emission callback gets the definition and override so it can eventually
  // resolve appearance/components. Ownership stays with the callback.
  custom(*def,*emitter,particle);++result.custom;
 };
 if(std::string_view(origin)=="block/broken"){
  for(unsigned ix=0;ix<4;++ix)for(unsigned iy=0;iy<4;++iy)for(unsigned iz=0;iz<4;++iz)
   emitAt({float(lo.x+(hi.x-lo.x)*(ix+.5)/4),float(lo.y+(hi.y-lo.y)*(iy+.5)/4),float(lo.z+(hi.z-lo.z)*(iz+.5)/4)});
 } else cuboidEdges(lo,hi,density,emitAt);
 return result;
}
}
