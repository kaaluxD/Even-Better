// Adapted from Particular's ParticleRenderer.cpp (LGPL-3.0). This bridge is
// experimental; running a mismatched native ABI may crash Minecraft.
#include "BedrockRenderer.hpp"
#include "ProbeLog.hpp"
#include "EmbeddedAtlas.hpp"
#include <cmath>
#include <cstring>
#include <utility>
namespace particle_interactions {
namespace abi=particular::abi;
namespace {
struct ShaderSpec {std::size_t offset;std::string_view name;std::uint8_t type;float neutral[4];};
constexpr ShaderSpec shaderSpecs[]={
 {abi::offsets::kHintOverlayColor,"OVERLAY_COLOR",4,{0,0,0,0}},
 {abi::offsets::kHintTileLightColor,"TILE_LIGHT_COLOR",4,{1,1,1,1}},
 {abi::offsets::kHintTileLightIntensity,"TILE_LIGHT_INTENSITY",2,{.9375f,.9375f,0,0}},
 {abi::offsets::kHintBlockLightColor,"BLOCK_LIGHT_COLOR",4,{1,1,1,0}},
 {abi::offsets::kHintChangeColor,"CHANGE_COLOR",4,{0,0,0,0}},
 {abi::offsets::kHintGlintColor,"GLINT_COLOR",4,{0,0,0,0}},
 {abi::offsets::kHintUvAnim,"UV_ANIM",4,{0,0,1,1}},
 {abi::offsets::kHintMultTintChangeColor,"MULTIPLICATIVE_TINT_CHANGE_COLOR",4,{1,1,1,1}},
 {abi::offsets::kHintUvOffset,"UV_OFFSET",2,{0,0,0,0}},
 {abi::offsets::kHintUvRotation,"UV_ROTATION",2,{0,0,0,0}},
 {abi::offsets::kHintCurrentColor,"CURRENT_COLOR",4,{1,1,1,1}},
 {abi::offsets::kHintDarken,"DARKEN",4,{0,0,0,0}},
};
class ShaderGuard {
 struct Saved {std::uint8_t* object;float* data;float values[4];unsigned count;};
 Saved saved_[std::size(shaderSpecs)]{};unsigned count_{};
public:
 // Do not alter any constant until ALL expected layouts validate.
 bool acquire(void* root){
  if(!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(root)))return false;
  for(unsigned i=0;i<std::size(shaderSpecs);++i){auto& spec=shaderSpecs[i];void* object=nullptr;std::memcpy(&object,static_cast<char*>(root)+spec.offset,sizeof(object));
   if(!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(object)))return false;
   auto* p=static_cast<std::uint8_t*>(object);
   if(p[abi::offsets::kShaderConstType]!=spec.type||abi::readLibcxxStringView(p+abi::offsets::kShaderConstName)!=spec.name)return false;
   float* data=nullptr;std::memcpy(&data,p+abi::offsets::kShaderConstData,sizeof(data));if(!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(data)))return false;
   saved_[i].object=p;saved_[i].data=data;saved_[i].count=spec.type;
  }
  for(unsigned i=0;i<std::size(shaderSpecs);++i){auto& s=saved_[i];std::memcpy(s.values,s.data,s.count*sizeof(float));std::memcpy(s.data,shaderSpecs[i].neutral,s.count*sizeof(float));s.object[abi::offsets::kShaderConstDirty]=1;++count_;}
  return true;
 }
 ~ShaderGuard(){while(count_){auto& s=saved_[--count_];std::memcpy(s.data,s.values,s.count*sizeof(float));s.object[abi::offsets::kShaderConstDirty]=1;}}
};
}
bool BedrockRenderer::materials(const Abi& s){
 if(materialReady_)return true;
 auto get=[&](void* group,const char* name,abi::RawMaterialPtr& dest){
  if(!group)return false;
  abi::RawHashedString id{};s.hashedStringCtor(&id,name,std::strlen(name));
  abi::RawMaterialPtr p{};s.renderMaterialGroupGetMaterial(&p,group,&id);
  if(!s.materialPtrIsValid(&p))return false;dest=std::move(p);return true;
 };
 bool a=get(s.renderMaterialGroupCommon,"particles_alpha",alpha_);
 bool b=get(s.renderMaterialGroupCommon,"particles_blend",blend_);
 if(!a)a=get(s.renderMaterialGroupSwitchable,"entity_alphatest",alpha_);
 if(!b)b=get(s.renderMaterialGroupSwitchable,"entity_alphablend",blend_);
 if(!a||!b){alpha_={};blend_={};return false;}
 return materialReady_=true;
}
bool BedrockRenderer::atlas(void* group,const Abi& s){
 if(textureReady_&&s.texturePtrIsValid(&texture_))return true;
 abi::RawResourceLocation loc{};constexpr std::string_view path="textures/particle_interactions/native_atlas";const abi::StringViewArg sv{path.data(),path.size()};s.resourceLocationCtor(&loc,&sv);
 abi::RawImageData raw{};s.rawBufInit(raw.bytes+0x18);
 auto result=s.decodePngToImageBuffer(&raw,4u,embedded_atlas::png,embedded_atlas::size,0u);
 if(!result.ok){s.imageBufferDtor(raw.bytes+0x18);return false;}
 abi::RawCgImageBuffer image{};s.imageBufferFromRaw(&image,&raw);
 abi::RawTextureContainer container{};s.textureContainerCtor(&container,&image,1u);
 s.textureGroupUploadTexture(group,&loc,&container,"",0u);
 auto uploaded=s.textureGroupGetTexture(group,&loc,0,0,0);
 reinterpret_cast<std::shared_ptr<void>*>(container.bytes)->~shared_ptr();s.imageBufferDtor(image.bytes);s.imageBufferDtor(raw.bytes+0x18);
 if(!s.texturePtrIsValid(&uploaded)){s.texturePtrDtor(&uploaded);return false;}
 if(textureReady_)s.texturePtrDtor(&texture_);
 texture_=uploaded;textureReady_=true;return true;
}
void BedrockRenderer::draw(void* screen,void* tess,const Abi& s,const abi::RawMaterialPtr& mat,const std::vector<ParticleVertex>& v){
 if(v.empty())return;
 s.tessellatorBegin(tess,0,static_cast<std::uint32_t>(abi::PrimitiveMode::TriangleList),static_cast<std::int32_t>(v.size()),false);
 s.tessellatorNormal4f(tess,0,1,0,0);
 for(const auto& p:v){s.tessellatorColor4f(tess,p.r,p.g,p.b,p.a);s.tessellatorVertexUV(tess,p.x,p.y,p.z,p.u,p.v);}
 abi::RawTextureVariant1 t1{};s.texturePtrCopy(&t1.texture,&texture_);t1.index=1;abi::RawTextureVariant2 t2{};
 s.renderMeshImmediately(screen,tess,&mat,&t1,&t2);s.texturePtrDtor(&t1.texture);
}
bool BedrockRenderer::render(void* barc,const Abi& s,const std::vector<RenderSprite>& sprites,double){
 if(!barc||!s.rendererReady()||!s.matrixStackGetTop||sprites.empty())return false;
 void* screen=nullptr;void* cameraState=nullptr;std::memcpy(&screen,static_cast<char*>(barc)+abi::offsets::kBarcScreenContext,sizeof(screen));std::memcpy(&cameraState,static_cast<char*>(barc)+abi::offsets::kBarcCameraState,sizeof(cameraState));
 if(!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(screen))||!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(cameraState)))return false;
 void* tess=nullptr;void* stack=nullptr;std::memcpy(&tess,static_cast<char*>(screen)+abi::offsets::kScreenContextTessellator,sizeof(tess));std::memcpy(&stack,static_cast<char*>(screen)+abi::offsets::kScreenContextMatrixStackGroup,sizeof(stack));
 if(!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(tess))||!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(stack)))return false;
 abi::Vec3 c{};std::memcpy(&c,static_cast<char*>(cameraState)+abi::offsets::kCameraStateTargetPos,sizeof(c));
 auto m=s.matrixStackGetTop(stack);if(!m||!abi::isPlausiblePointer(reinterpret_cast<uintptr_t>(m)))return false;
 const SimVec right{m[0],m[4],m[8]},up{m[1],m[5],m[9]},camera{c.x,c.y,c.z};
 auto batch=buildRenderBatch(sprites,camera,right,up);
 if(batch.cutout.empty()&&batch.translucent.empty())return false;
 if(!materials(s)){probeLogOnce(10,"renderer materials unavailable");return false;}auto group=s.barcGetTextureGroup(barc);if(!group){probeLogOnce(11,"texture group unavailable");return false;}
 if(textureGroup_!=group.get()){if(textureReady_)s.texturePtrDtor(&texture_);texture_={};textureReady_=false;textureGroup_=group.get();}
 if(!atlas(group.get(),s)){probeLogOnce(12,"atlas upload failed");return false;}probeLogOnce(13,"atlas uploaded");
 void* shaderRoot=nullptr;std::memcpy(&shaderRoot,static_cast<char*>(screen)+abi::offsets::kScreenContextShaderConstants,sizeof(shaderRoot));
 ShaderGuard guard;if(!guard.acquire(shaderRoot)){probeLogOnce(14,"shader guard incomplete; draw skipped");return false;}
 draw(screen,tess,s,alpha_,batch.cutout);draw(screen,tess,s,blend_,batch.translucent);return true;
}
}
