#pragma once
// Bounded pointer-free event transport for eventual hook-to-render integration.
// Producers must copy identifiers and coordinates while the engine objects are
// valid. Never put Minecraft pointers or string_views in queued events.
#include "PlacementPolicy.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
namespace particle_interactions {
enum class Interaction : std::uint8_t {PlaceBlock,BreakBlock,UnderwaterPlace,ToolUse,Ambient,Entity};
struct SpawnRequest {
 Interaction interaction{};BlockPos pos{};Vec3 position{},velocity{};
 std::array<char,96> blockId{};std::array<char,48> origin{};std::uint64_t session{};
};
inline bool validRequest(const SpawnRequest& e)noexcept{
 if(e.blockId[0]=='\0')return false;
 bool terminated=false;for(char c:e.blockId)if(c=='\0'){terminated=true;break;}
 if(!terminated)return false;
 const float coords[]={e.position.x,e.position.y,e.position.z,e.velocity.x,e.velocity.y,e.velocity.z};
 for(float n:coords)if(!std::isfinite(n)||std::abs(n)>100000000.f)return false;
 return static_cast<unsigned>(e.interaction)<=static_cast<unsigned>(Interaction::Entity);
}
template<std::size_t Capacity> class SpawnQueue {
 static_assert(Capacity>0);
 std::array<SpawnRequest,Capacity> ring_{};std::size_t head_{},size_{};
 std::uint64_t epoch_{1};std::uint64_t dropped_{};mutable std::mutex mutex_;
public:
 SpawnQueue()=default;SpawnQueue(const SpawnQueue&)=delete;SpawnQueue& operator=(const SpawnQueue&)=delete;
 std::uint64_t session()const{std::lock_guard lock(mutex_);return epoch_;}
 bool push(const SpawnRequest& e){
  if(!validRequest(e))return false;
  std::lock_guard lock(mutex_);
  if(e.session!=epoch_||size_==Capacity){++dropped_;return false;}
  ring_[(head_+size_)%Capacity]=e;++size_;return true;
 }
 bool pop(SpawnRequest& out){std::lock_guard lock(mutex_);if(!size_)return false;out=ring_[head_];head_=(head_+1)%Capacity;--size_;return true;}
 // Invoke on world leave/change; old in-flight producer tokens become invalid.
 std::uint64_t reset(){std::lock_guard lock(mutex_);head_=size_=0;if(++epoch_==0)epoch_=1;return epoch_;}
 std::size_t size()const{std::lock_guard lock(mutex_);return size_;}
 std::uint64_t dropped()const{std::lock_guard lock(mutex_);return dropped_;}
};
}
