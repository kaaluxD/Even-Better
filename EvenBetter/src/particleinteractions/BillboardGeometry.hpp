#pragma once
// CPU-side billboard construction, no Minecraft GPU calls.
#include "ParticleSimulation.hpp"
#include <array>
#include <cmath>
namespace particle_interactions {
struct UVRect {float u0,v0,u1,v1;};
struct Color {float r,g,b,a;};
struct ParticleVertex {float x,y,z,u,v,r,g,b,a;};
inline bool finiteVec(SimVec v)noexcept{return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
// right/up must be orthonormal unit vectors taken from a validated camera basis.
inline bool billboard(SimVec position,SimVec camera,SimVec right,SimVec up,float scale,UVRect uv,Color c,std::array<ParticleVertex,4>& out,float rotation=0,float stretch=1)noexcept{
 if(!std::isfinite(rotation)||!finiteVec(position)||!finiteVec(camera)||!finiteVec(right)||!finiteVec(up)||!std::isfinite(scale)||scale<=0||scale>64)return false;
 const auto norm=[](SimVec a){return a.x*a.x+a.y*a.y+a.z*a.z;};
 if(std::abs(norm(right)-1)>0.01||std::abs(norm(up)-1)>0.01||std::abs(right.x*up.x+right.y*up.y+right.z*up.z)>0.01)return false;
 if(!std::isfinite(uv.u0)||!std::isfinite(uv.u1)||!std::isfinite(uv.v0)||!std::isfinite(uv.v1)||uv.u0<0||uv.v0<0||uv.u1>1||uv.v1>1||uv.u0>=uv.u1||uv.v0>=uv.v1)return false;
 if(!std::isfinite(c.r)||!std::isfinite(c.g)||!std::isfinite(c.b)||!std::isfinite(c.a))return false;
 const auto center=SimVec{position.x-camera.x,position.y-camera.y,position.z-camera.z};
 // order matches upstream (+right,-up), (+right,+up), (-right,+up), (-right,-up)
 constexpr float corner[4][2]={{.5f,-.5f},{.5f,.5f},{-.5f,.5f},{-.5f,-.5f}};
 const float U[4]={uv.u1,uv.u1,uv.u0,uv.u0};const float V[4]={uv.v1,uv.v0,uv.v0,uv.v1};
 for(int i=0;i<4;++i){const double cx=corner[i][0]*scale,cy=corner[i][1]*scale*stretch;
  const double x=cx*std::cos(rotation)-cy*std::sin(rotation),y=cx*std::sin(rotation)+cy*std::cos(rotation);
  const double px=center.x+right.x*x+up.x*y,py=center.y+right.y*x+up.y*y,pz=center.z+right.z*x+up.z*y;
  if(std::abs(px)>1e7||std::abs(py)>1e7||std::abs(pz)>1e7)return false;
  out[i]={float(px),float(py),float(pz),U[i],V[i],c.r,c.g,c.b,c.a};
 }return true;
}
}
