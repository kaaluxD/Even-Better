#include "game_identity.hpp"
#include "PlacementCorrelation.hpp"
#include "ProbeLog.hpp"
#include "ExperimentalRuntime.hpp"
#include "RendererSymbols.hpp"
#include <pl/memory/Hook.hpp>
#include <pl/Mod.hpp>
#include <android/log.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <link.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
using namespace particle_interactions;
namespace {
struct Pos{int x,y,z;};struct Vec3ABI{float x,y,z;};
using UseFn=std::uint32_t(*)(void*,void*,const Pos*,std::uint8_t,const Vec3ABI*,std::uint32_t,const void*,bool);
using ChangeFn=void(*)(void*,void*,const Pos*,std::uint32_t,const void*,const void*,std::int32_t,const void*,std::uint8_t,const void*);
using SourceFn=void*(*)(void*);
std::atomic<bool> installed{false};
std::atomic<bool> modEnabled{true};
std::atomic<bool> effectPlacement{true};
std::atomic<bool> effectBreaking{true};
// Persistent static trampoline slots are required for hook chaining.
pl::memory::FuncPtr origUse=nullptr,origChanged=nullptr;
SourceFn getSource=nullptr;
pl::memory::HookHandle* useHandle=nullptr;pl::memory::HookHandle* changeHandle=nullptr;
particular::abi::ResolvedSymbols renderSymbols{};
pl::memory::FuncPtr origRender=nullptr;
pl::memory::HookHandle* renderHandle=nullptr;
using RenderFn=std::uintptr_t(*)(void*,void*);
std::uintptr_t renderDetour(void* list,void* ctx){
 probeLogOnce(0,"render pass hook entered; before original");
 auto fn=reinterpret_cast<RenderFn>(origRender);auto result=fn?fn(list,ctx):0;
 probeLogOnce(16,"render original returned");
 if(installed.load(std::memory_order_acquire)&&modEnabled.load(std::memory_order_relaxed)&&ctx&&runtimeHasWork()){
  probeLogOnce(17,"candidate pending; before render context read");
  void* barc=nullptr;std::memcpy(&barc,ctx,sizeof(barc));
  if(barc){probeLogOnce(18,"before runtime render");runtimeRender(barc,renderSymbols);probeLogOnce(19,"runtime render returned");}
 }
 return result;
}
void logLine(const char* msg)noexcept{probeLog(msg);}

bool plausible(std::uintptr_t p)noexcept{p&=0x00ffffffffffffffull;return p>=0x10000u&&p<0x0001000000000000ull&&(p&7u)==0;}
std::string_view shortId(std::string_view full)noexcept{const auto c=full.rfind(':');return c==std::string_view::npos?full:full.substr(c+1);}
std::string_view blockName(const void* block)noexcept{
 if(!plausible(reinterpret_cast<std::uintptr_t>(block)))return {};
 const void* type=nullptr;std::memcpy(&type,static_cast<const char*>(block)+0x68,sizeof(type));if(!plausible(reinterpret_cast<std::uintptr_t>(type)))return {};
 const auto* hs=static_cast<const unsigned char*>(type)+0xd0;
 std::uint32_t vIdx=0;std::memcpy(&vIdx,hs+0x20,sizeof(vIdx));
 if(vIdx==1u){const char* data=nullptr;std::size_t n=0;std::memcpy(&data,hs+0x08,sizeof(data));std::memcpy(&n,hs+0x10,sizeof(n));if(!plausible(reinterpret_cast<std::uintptr_t>(data))||n>256)return {};return {data,n};}
 const auto* s=hs+8;
 if(!(s[0]&1)){std::size_t n=s[0]>>1;return n<=22?std::string_view(reinterpret_cast<const char*>(s+1),n):std::string_view{};}
 std::size_t n=0;const char* data=nullptr;std::memcpy(&n,s+8,sizeof(n));std::memcpy(&data,s+16,sizeof(data));if(!data||n>256)return {};return {data,n};
}
std::string_view heldItemId(const void* stack)noexcept{
 if(!plausible(reinterpret_cast<std::uintptr_t>(stack)))return {};
 const auto* b=static_cast<const unsigned char*>(stack);
 const void* link=nullptr;std::memcpy(&link,b+8,sizeof(link));if(!plausible(reinterpret_cast<std::uintptr_t>(link)))return {};
 const void* item=nullptr;std::memcpy(&item,link,sizeof(item));if(!plausible(reinterpret_cast<std::uintptr_t>(item)))return {};
 const auto* s=static_cast<const unsigned char*>(item)+0xf8;
 if(!(s[0]&1)){std::size_t n=s[0]>>1;return n<=22?std::string_view(reinterpret_cast<const char*>(s+1),n):std::string_view{};}
 std::size_t n=0;const char* data=nullptr;std::memcpy(&n,s+8,sizeof(n));std::memcpy(&data,s+16,sizeof(data));
 if(!data||n>256)return {};return {data,n};
}
std::uint32_t useDetour(void* mode,void* item,const Pos* pos,std::uint8_t face,const Vec3ABI* hit,std::uint32_t hand,const void* block,bool first){
 probeLogOnce(20,"use item hook entered");
 auto fn=reinterpret_cast<UseFn>(origUse);if(!fn)return 0;
 void* player=nullptr;void* source=nullptr;
 if(installed.load(std::memory_order_acquire)&&mode&&getSource){std::memcpy(&player,static_cast<const char*>(mode)+8,sizeof(player));if(plausible(reinterpret_cast<std::uintptr_t>(player))){probeLogOnce(21,"before get block source");source=getSource(player);probeLogOnce(22,"get block source returned");}}
 BlockPos click{};const BlockPos* clickPtr=nullptr;
 if(pos){click={pos->x,pos->y,pos->z};clickPtr=&click;}
 LocalUseScope scope(reinterpret_cast<std::uintptr_t>(source),clickPtr);
 auto result=fn(mode,item,pos,face,hit,hand,block,first);probeLogOnce(23,"use item original returned");
 if(pos&&block&&modEnabled.load(std::memory_order_acquire)){
  const auto fullBlock=blockName(block);
  const auto clicked=shortId(fullBlock);
  const BlockPos bp{pos->x,pos->y,pos->z};
  if(clicked=="anvil"||clicked=="chipped_anvil"||clicked=="damaged_anvil")runtimeUseBurst(bp,"ruleset:interaction/anvil_use_emission",fullBlock);
  else if(clicked=="grindstone"||clicked=="stonecutter"||clicked=="stonecutter_block")runtimeUseBurst(bp,"ruleset:interaction/grindstone_use_emission",fullBlock);
  else if(clicked=="item_frame"||clicked=="glow_item_frame")runtimeUseBurst(bp,"ruleset:interaction/item_frame_emission",fullBlock);
  else {
   const auto held=shortId(heldItemId(item));
   if(held=="flint_and_steel")runtimeUseBurst(bp,"ruleset:interaction/flint_and_steel_use",fullBlock);
   else if(held=="fire_charge")runtimeUseBurst(bp,"ruleset:ambient/fire/sparks",fullBlock);
   else if(held=="brush"&&(clicked=="suspicious_sand"||clicked=="suspicious_gravel"))runtimeUseBurst(bp,"ruleset:interaction/brush_dust_emission",fullBlock);
   else if(held=="glass_bottle"&&(clicked=="beehive"||clicked=="bee_nest"))runtimeUseBurst(bp,"ruleset:interaction/honey_collection",fullBlock);
  }
 }
 return result;
}
void changedDetour(void* renderer,void* bs,const Pos* pos,std::uint32_t layer,const void* newBlock,const void* oldBlock,std::int32_t flags,const void* sync,std::uint8_t target,const void* actor){
 probeLogOnce(24,"block change hook entered");
 auto fn=reinterpret_cast<ChangeFn>(origChanged);if(fn)fn(renderer,bs,pos,layer,newBlock,oldBlock,flags,sync,target,actor);
 probeLogOnce(25,"block change original returned");
 if(!installed.load(std::memory_order_acquire)||!pos)return;
 if(modEnabled.load(std::memory_order_acquire))
  runtimeObserveAmbient(BlockPos{pos->x,pos->y,pos->z},blockName(newBlock));
 if(!intent.depth||intent.source!=reinterpret_cast<std::uintptr_t>(bs)){
  // Block breaking: a block became air outside any placement scope.
  if(modEnabled.load(std::memory_order_acquire)&&effectBreaking.load(std::memory_order_acquire)&&layer==0){
   const auto oldNameB=blockName(oldBlock),newNameB=blockName(newBlock);
   const auto oldId=shortId(oldNameB),newId=shortId(newNameB);
   if(newId=="air"&&!oldNameB.empty()&&oldId!="air"&&oldId!="water"&&oldId!="lava"&&oldId!="fire"&&oldId!="soul_fire")
    runtimeInteraction(BlockPos{pos->x,pos->y,pos->z},oldNameB,"block/broken",true);
  }
  return;
 }
 probeLogOnce(26,"block change matches use/source");
 const auto oldName=blockName(oldBlock),newName=blockName(newBlock);
 const BlockPos changed{pos->x,pos->y,pos->z};
 if(!withinLocalUse(reinterpret_cast<std::uintptr_t>(bs),oldName,newName,layer,&changed))return;
 if(!recordCandidate(changed))return;
 if(modEnabled.load(std::memory_order_acquire)){
  const auto newId=shortId(newName);
  if(newId=="farmland"){
   runtimeInteraction(changed,oldName,"block/tilled",false);
  } else if(newId=="dirt_path"){
   runtimeInteraction(changed,oldName,"block/flattened",false);
  } else if(newId.find("stripped_")!=std::string_view::npos){
   runtimeInteraction(changed,oldName,"block/stripped",false);
  } else if(effectPlacement.load(std::memory_order_acquire)){
   runtimePlacement(changed,newName,isWaterName(oldName));
  }
 }
}
int findBase(dl_phdr_info* info,std::size_t,void* out){if(info->dlpi_name&&std::strstr(info->dlpi_name,"libminecraftpe.so")){*static_cast<std::uintptr_t*>(out)=info->dlpi_addr;return 1;}return 0;}
bool hasCoInstalledHookMod()noexcept{
 bool found=false;
 dl_iterate_phdr([](dl_phdr_info* info,std::size_t,void* out)->int{
  if(!info||!info->dlpi_name)return 0;
  if(std::strstr(info->dlpi_name,"bedrocktools")||std::strstr(info->dlpi_name,"BedrockTools")){
   *static_cast<bool*>(out)=true;return 1;
  }
  return 0;
 },&found);
 return found;
}
bool bytes(std::uintptr_t p,const unsigned char* a,std::size_t n){return std::memcmp(reinterpret_cast<const void*>(p),a,n)==0;}
void worker(){
 logLine("startup worker running, experimental test session");
 for(int i=0;i<600;++i){void* h=dlopen("libminecraftpe.so",RTLD_LAZY|RTLD_NOLOAD);if(h){dlclose(h);break;}std::this_thread::sleep_for(std::chrono::milliseconds(100));}
 if(!cp::bedrock::matches_supported_game()){logLine("unsupported or missing game build; hooks not installed");return;}
 std::uintptr_t base=0;dl_iterate_phdr(findBase,&base);if(!base){logLine("game base not found");return;}
 if(hasCoInstalledHookMod()){
  // Side-by-side ordering: GameMode::useItemOn is also resolved by
  // BedrockTools. Wait until a co-installed mod's trampoline is present
  // there (then chain on top), or time out if it doesn't hook.
  const auto useAddr=base+0x0f99eac8;
  for(int wait=0;wait<32;++wait){
   std::uint32_t w0=0,w1=0;std::memcpy(&w0,reinterpret_cast<const void*>(useAddr),4);std::memcpy(&w1,reinterpret_cast<const void*>(useAddr+4),4);
   const bool tramp=(w0&0xFF000000u)==0x58000000u&&(w1&0xFFFFFC00u)==0xD61F0000u&&(w0&0x1Fu)==((w1>>5)&0x1Fu);
   if(tramp){logLine("co-installed mod hook detected on useItemOn; chaining on top");break;}
   if(wait==31)logLine("no co-installed mod hook on useItemOn; installing directly");
   std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
 }
 constexpr unsigned char useBytes[]={0xfd,0x7b,0xba,0xa9,0xfc,0x6f,0x01,0xa9,0xfa,0x67,0x02,0xa9,0xf8,0x5f,0x03,0xa9};
 constexpr unsigned char changeBytes[]={0xff,0x83,0x02,0xd1,0xfd,0x7b,0x04,0xa9,0xfc,0x6f,0x05,0xa9,0xfa,0x67,0x06,0xa9};
 constexpr unsigned char sourceBytes[]={0xfd,0x7b,0xbe,0xa9,0xf4,0x4f,0x01,0xa9,0xfd,0x03,0x00,0x91,0xf3,0x03,0x00,0xaa};
 const auto use=base+0x0f99eac8,change=base+0x0ad3e638,source=base+0x0f55faa8;
 const auto* gm=reinterpret_cast<const std::uintptr_t*>(base+0x13e1eca0);const auto* lr=reinterpret_cast<const std::uintptr_t*>(base+0x13be5b30);
 auto guardOk=[&](std::uintptr_t a,const unsigned char* want,std::size_t n){
   if(bytes(a,want,n))return true;
   // Another mod (e.g. BedrockTools) hooked first: GlossHook replaces the
   // prologue with LDR x16,#8 / BR x16 / abs target. Accept the chain.
   std::uint32_t w0=0,w1=0;auto rd=[&](std::uintptr_t at,void* out,std::size_t len){std::memcpy(out,reinterpret_cast<const void*>(at),len);};
   rd(a,&w0,4);rd(a+4,&w1,4);
   return (w0&0xFF000000u)==0x58000000u&&(w1&0xFFFFFC00u)==0xD61F0000u&&(w0&0x1Fu)==((w1>>5)&0x1Fu);
 };
 if(gm[14]!=use||lr[5]!=change||!guardOk(use,useBytes,16)||!guardOk(change,changeBytes,16)||!guardOk(source,sourceBytes,16)){logLine("target ABI guard mismatch; hooks not installed");return;}
 getSource=reinterpret_cast<SourceFn>(source);
 if(!resolveRendererSymbols(renderSymbols)){logLine("renderer symbol resolution failed; hooks not installed");return;}
 Dl_info info{};if(!dladdr(reinterpret_cast<void*>(renderSymbols.renderEntitiesPass),&info)||reinterpret_cast<std::uintptr_t>(info.dli_fbase)!=base){logLine("renderer symbol not from expected game module");return;}
 useHandle=new pl::memory::HookHandle(reinterpret_cast<void*>(use),reinterpret_cast<void*>(&useDetour),&origUse,pl::memory::HookPriority::Low);
 if(!useHandle->installed()){logLine("use hook failed");return;}
 changeHandle=new pl::memory::HookHandle(reinterpret_cast<void*>(change),reinterpret_cast<void*>(&changedDetour),&origChanged,pl::memory::HookPriority::Low);
 if(!changeHandle->installed()){useHandle->reset();logLine("change hook failed; rolled back use hook");return;}
 renderHandle=new pl::memory::HookHandle(reinterpret_cast<void*>(renderSymbols.renderEntitiesPass),reinterpret_cast<void*>(&renderDetour),&origRender,pl::memory::HookPriority::Low);
 if(!renderHandle->installed()){changeHandle->reset();useHandle->reset();logLine("render hook failed; rolled back other hooks");return;}
 installed.store(true,std::memory_order_release);
 logLine("particle renderer hooks installed");
}
namespace particle_mod {
void setEnabled(bool e){modEnabled.store(e,std::memory_order_release);}
void setEffect(int which,bool e){if(which==0)effectPlacement.store(e);else if(which==1)effectBreaking.store(e);}
void start(){static std::atomic<bool> once{false};if(!once.exchange(true))std::thread(worker).detach();}
}
}

namespace evenbetter::particles {
void start(){particle_mod::start();}
void setEnabled(bool e){particle_mod::setEnabled(e);}
void setEffect(int which,bool e){particle_mod::setEffect(which,e);}
}
