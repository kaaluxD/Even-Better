#pragma once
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
 bool render(void* barc,const Abi&,const std::vector<RenderSprite>&,double interpolation=1.0);
};
}
