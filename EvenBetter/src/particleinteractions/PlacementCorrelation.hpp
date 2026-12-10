#pragma once
#include "PlacementPolicy.hpp"
#include <cstdint>
#include <string_view>
namespace particle_interactions {
// Tentative synchronous correlation: ordinary client-side block changes are
// accepted only while the same thread is inside local useItemOn. Deferred
// server updates will be missed; this is intentionally a conservative WIP.
struct IntentState {unsigned depth{};std::uintptr_t source{};BlockPos clicked{};bool hasClicked{};std::array<BlockPos,16> seen{};std::size_t seenCount{};};
inline thread_local IntentState intent;
class LocalUseScope {
 IntentState previous_;
public:
 explicit LocalUseScope(std::uintptr_t source,const BlockPos* clicked=nullptr)noexcept:previous_(intent){
  // A nested use without valid context must NOT inherit the caller's context.
  intent={};if(source){intent.depth=previous_.depth+1;intent.source=source;if(clicked){intent.clicked=*clicked;intent.hasClicked=true;}}
 }
 ~LocalUseScope(){intent=previous_;}
 LocalUseScope(const LocalUseScope&)=delete;LocalUseScope& operator=(const LocalUseScope&)=delete;
};
inline bool nearClick(BlockPos changed,BlockPos click)noexcept {
 // Blocks placed in the clicked cell, on an adjacent face, and the second half
 // of a door/bed are allowed. This filters remote updates but does not prove
 // placement; block state, event flags and face ABI are not verified yet.
 const auto ax=[](std::int64_t x){return x<0?-x:x;};
 const auto dx=ax(std::int64_t(changed.x)-click.x),dy=ax(std::int64_t(changed.y)-click.y),dz=ax(std::int64_t(changed.z)-click.z);
 return dx<=2&&dy<=2&&dz<=2&&dx+dy+dz<=2;
}
inline bool withinLocalUse(std::uintptr_t source,std::string_view before,std::string_view after,unsigned layer,const BlockPos* changed=nullptr)noexcept {
 if(source==0||intent.depth==0||intent.source!=source||!candidate(before,after,layer))return false;
 if(intent.hasClicked&&(!changed||!nearClick(*changed,intent.clicked)))return false;
 return true;
}
// Deduplicate by block position only within a single synchronous use call.
// Refuse overflow rather than silently treating repeated events as placements.
inline bool recordCandidate(BlockPos pos)noexcept {
 if(!intent.depth)return false;
 for(std::size_t i=0;i<intent.seenCount;++i)if(samePos(intent.seen[i],pos))return false;
 if(intent.seenCount>=intent.seen.size())return false;
 intent.seen[intent.seenCount++]=pos;return true;
}
// FNV-1a is a dedup fingerprint, never a substitute for a verified block state.
inline std::uint32_t fingerprint(std::string_view name)noexcept {
 std::uint32_t h=2166136261u;for(unsigned char c:name){h^=c;h*=16777619u;}return h;
}
}
