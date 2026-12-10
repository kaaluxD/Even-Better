#pragma once
#include "BedrockRenderer.hpp"
#include "SpawnQueue.hpp"
#include <string_view>
namespace particle_interactions {
// Internal research prototype only. Producer threads enqueue copies; update,
// GPU resource lifetime and render execute on the render thread.
void runtimePlacement(BlockPos pos,std::string_view name,bool oldWater=false)noexcept;
void runtimeInteraction(BlockPos pos,std::string_view stateName,const char* origin,bool toAir)noexcept;
void runtimeObserveAmbient(BlockPos pos,std::string_view newName)noexcept;
void runtimeUseBurst(BlockPos pos,const char* rule,std::string_view blockName)noexcept;
bool runtimeHasWork()noexcept;
void runtimeRender(void* barc,const particular::abi::ResolvedSymbols&)noexcept;
}
