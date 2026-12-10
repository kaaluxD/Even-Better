#pragma once
// Render-thread-owned CPU batch construction only; backend submission not wired.
#include "BillboardGeometry.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace particle_interactions {
enum class BlendMode:std::uint8_t {Cutout,Translucent};
struct RenderSprite {SimVec position;float scale;UVRect uv;Color color;BlendMode blend;float rotation{};SimVec move{};bool spark{};};
struct RenderBatch {std::vector<ParticleVertex> cutout,translucent;std::size_t skipped{};};
inline RenderBatch buildRenderBatch(const std::vector<RenderSprite>& sprites,SimVec camera,SimVec right,SimVec up,std::size_t maxSprites=4096,double maxDistance=64.){
 struct Entry {std::size_t index;double distance;};
 RenderBatch result;std::vector<Entry> opaque,transparent;
 if(!finiteVec(camera)||!std::isfinite(maxDistance)||maxDistance<=0)return result;
 maxSprites=std::min<std::size_t>(maxSprites,16384);
 for(std::size_t i=0;i<sprites.size()&&opaque.size()+transparent.size()<maxSprites;++i){const auto& s=sprites[i];
  if(!finiteVec(s.position)||!std::isfinite(s.color.a)||s.color.a<=0){++result.skipped;continue;}
  const double x=s.position.x-camera.x,y=s.position.y-camera.y,z=s.position.z-camera.z;const double distance=x*x+y*y+z*z;
  if(!std::isfinite(distance)||distance>maxDistance*maxDistance){++result.skipped;continue;}
  if(s.blend==BlendMode::Cutout)opaque.push_back({i,distance});
  else if(s.blend==BlendMode::Translucent)transparent.push_back({i,distance});
  else ++result.skipped;
 }
 std::stable_sort(transparent.begin(),transparent.end(),[](const Entry& a,const Entry& b){return a.distance>b.distance;});
 auto emit=[&](const std::vector<Entry>& entries,std::vector<ParticleVertex>& out){
  out.reserve(entries.size()*6);
  for(const auto& e:entries){const auto& s=sprites[e.index];std::array<ParticleVertex,4> q{};
   float stretch=1.f;double rot=s.rotation;
   if(s.spark){
    const double mx=s.move.x*right.x+s.move.y*right.y+s.move.z*right.z;
    const double my=s.move.x*up.x+s.move.y*up.y+s.move.z*up.z;
    const double sp=std::sqrt(mx*mx+my*my);
    if(sp>1e-5){rot=std::atan2(my,mx)-1.5707963267948966;stretch=float(std::clamp(sp*40.0,1.0,9.0));}
   }
   if(!billboard(s.position,camera,right,up,s.scale,s.uv,s.color,q,float(rot),stretch)){++result.skipped;continue;}
   // Camera-relative normal determines front-facing winding.  Billboard vertices
   // are ordered clockwise in camera-basis XY (see BillboardGeometry.hpp).
   const SimVec center{s.position.x-camera.x,s.position.y-camera.y,s.position.z-camera.z};
   const SimVec cross{right.y*up.z-right.z*up.y,right.z*up.x-right.x*up.z,right.x*up.y-right.y*up.x};
   const bool reverse=cross.x*center.x+cross.y*center.y+cross.z*center.z>0;
   constexpr int front[]={0,1,2,0,2,3};constexpr int back[]={0,2,1,0,3,2};
   const int* indices=reverse?back:front;for(int i=0;i<6;++i)out.push_back(q[indices[i]]);
  }
 };
 emit(opaque,result.cutout);emit(transparent,result.translucent);return result;
}
}
