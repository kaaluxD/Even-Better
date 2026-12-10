#pragma once
#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <string_view>
namespace particle_interactions {
struct Vec3 {float x,y,z;};
struct BlockPos {int x,y,z;};
struct Placement {BlockPos pos;std::uint32_t state;std::uint64_t tick;};
inline bool emptyOrFluid(std::string_view n) noexcept {
 if(n.starts_with("minecraft:"))n.remove_prefix(10);
 return n=="air"||n=="cave_air"||n=="void_air"||n=="water"||n=="flowing_water"||n=="bubble_column"||n=="lava"||n=="flowing_lava";
}
inline bool isWaterName(std::string_view n) noexcept {
 if(n.starts_with("minecraft:"))n.remove_prefix(10);
 return n=="water"||n=="flowing_water"||n=="bubble_column";
}
// Candidate only. World updates alone cannot prove a player placed a block.
inline bool candidate(std::string_view oldName,std::string_view newName,unsigned layer) noexcept {
 return layer==0&&!oldName.empty()&&!newName.empty()&&emptyOrFluid(oldName)&&!emptyOrFluid(newName);
}
inline bool samePos(BlockPos a,BlockPos b)noexcept{return a.x==b.x&&a.y==b.y&&a.z==b.z;}
template<std::size_t N> struct Deduplicator {
 std::array<Placement,N> events{};std::size_t size=0,next=0;
 bool accept(BlockPos p,std::uint32_t state,std::uint64_t tick,std::uint64_t interval=4)noexcept {
  for(std::size_t i=0;i<size;++i){auto& e=events[i];if(samePos(e.pos,p)&&e.state==state&&tick>=e.tick&&tick-e.tick<=interval)return false;}
  events[next]={p,state,tick};next=(next+1)%N;size=std::min(size+1,N);return true;
 }
 void clear()noexcept{size=next=0;}
};
// Cuboid edge sampling model derived from upstream's per-shape-edge method.
// Real block shapes require a validated Bedrock VoxelShape API; this is pure geometry.
template<typename Emit> void cuboidEdges(Vec3 lo,Vec3 hi,unsigned maxPerEdge,Emit emit){
 if(maxPerEdge==0||!std::isfinite(lo.x)||!std::isfinite(lo.y)||!std::isfinite(lo.z)||!std::isfinite(hi.x)||!std::isfinite(hi.y)||!std::isfinite(hi.z)||hi.x<=lo.x||hi.y<=lo.y||hi.z<=lo.z)return;
 maxPerEdge=std::min(maxPerEdge,20u);
 for(int axis=0;axis<3;++axis){float low[3]={lo.x,lo.y,lo.z},high[3]={hi.x,hi.y,hi.z};const int b=(axis+1)%3,c=(axis+2)%3;float len=high[axis]-low[axis];unsigned count=std::max(1u,static_cast<unsigned>(std::ceil(len*maxPerEdge)));count=std::min(count,80u);
  for(int j=0;j<2;++j)for(int k=0;k<2;++k)for(unsigned i=0;i<count;++i){float xyz[3]={low[0],low[1],low[2]};xyz[axis]=low[axis]+len*(float(i)+.5f)/float(count);xyz[b]=j?high[b]:low[b];xyz[c]=k?high[c]:low[c];emit(Vec3{xyz[0],xyz[1],xyz[2]});}
 }
}
}
