#pragma once
// Adapted from Particular native renderer (LGPL-3.0); Particle Interactions
// artwork/data are CC BY-NC 4.0. Engine ABI is inferred and untested here.
#include "BedrockABI.hpp"
#include "RenderBatch.hpp"
#include <memory>
namespace particle_interactions {
class BedrockRenderer {
 using Abi=particular::abi::ResolvedSymbols;
 particular::abi::RawMaterialPtr alpha_{},blend_{};
 particular::abi::RawTexturePtr texture_{};
 void* textureGroup_{};bool materialReady_{},textureReady_{};
 bool materials(const Abi&);
 bool atlas(void* group,const Abi&);
 void draw(void* screen,void* tess,const Abi&,const particular::abi::RawMaterialPtr&,const std::vector<ParticleVertex>&);
public:
 // Must execute on the game's render thread; syms must correspond to the exact
 // supported ELF. API leaves shader-state isolation to caller, pending review.
 bool render(void* barc,const Abi&,const std::vector<RenderSprite>&,double interpolation=1.0);
};
}
