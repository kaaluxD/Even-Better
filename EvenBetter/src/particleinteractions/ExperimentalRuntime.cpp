#include "ExperimentalRuntime.hpp"
#include "ProbeLog.hpp"
#include "PlacementPipeline.hpp"
#include "AppearanceLookup.hpp"
#include "BedrockBlockAdapter.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <vector>
namespace particle_interactions {
namespace {
std::atomic<bool> receivedCandidate{false};
struct Visual {Particle particle;const appearance_data::Appearance* appearance;double spriteSeed;AppearanceMotion motion;Color color;std::chrono::steady_clock::time_point birth{std::chrono::steady_clock::now()};};
struct Runtime {SpawnQueue<256> queue;std::vector<Visual> particles;BedrockRenderer renderer;std::uint64_t random=0x8e9b5d2a71cd43f1ull;std::chrono::steady_clock::time_point last{};double accumulator{};};
Runtime& runtime(){static Runtime* p=new Runtime;return *p;}
std::uint64_t nextRandom(Runtime& r){auto x=r.random;x^=x>>12;x^=x<<25;x^=x>>27;r.random=x;return x*2685821657736338717ull;}
double unit(Runtime& r){return double(nextRandom(r)>>11)*(1.0/9007199254740992.0);}
Color appearanceTint(const appearance_data::Appearance* app)noexcept{
 Color c{1,1,1,1};if(!app||!app->originalJson)return c;
 const char* k=std::strstr(app->originalJson,"base_colour");if(!k)return c;
 const char* h=std::strchr(k,'#');if(!h)return c;
 auto hex=[&](int i)->int{char ch=h[i];if(ch>='0'&&ch<='9')return ch-'0';if(ch>='a'&&ch<='f')return ch-'a'+10;if(ch>='A'&&ch<='F')return ch-'A'+10;return -1;};
 int v[6];for(int i=0;i<6;++i){v[i]=hex(i+1);if(v[i]<0)return c;}
 c.r=float(v[0]*16+v[1])/255.f;c.g=float(v[2]*16+v[3])/255.f;c.b=float(v[4]*16+v[5])/255.f;return c;
}
bool appearanceHas(const appearance_data::Appearance* app,const char* needle)noexcept{return app&&app->originalJson&&std::strstr(app->originalJson,needle);}
}
void runtimePlacement(BlockPos pos,std::string_view name,bool oldWater)noexcept{
 try {if(name.empty()||name.size()>=96)return;auto& r=runtime();SpawnRequest e{};e.interaction=oldWater?Interaction::UnderwaterPlace:Interaction::PlaceBlock;e.pos=pos;e.session=r.queue.session();std::memcpy(e.blockId.data(),name.data(),name.size());e.blockId[name.size()]=0;if(r.queue.push(e)){receivedCandidate.store(true,std::memory_order_release);probeLogOnce(1,"placement candidate enqueued");}else probeLogOnce(2,"placement queue rejected event");}catch(...){probeLogOnce(15,"exception enqueuing placement");}
}
void runtimeInteraction(BlockPos pos,std::string_view name,const char* origin,bool toAir)noexcept{
 try {if(name.empty()||name.size()>=96||!origin)return;auto& r=runtime();SpawnRequest e{};e.interaction=toAir?Interaction::BreakBlock:Interaction::ToolUse;e.pos=pos;e.session=r.queue.session();std::memcpy(e.blockId.data(),name.data(),name.size());e.blockId[name.size()]=0;std::strncpy(e.origin.data(),origin,31);if(r.queue.push(e))receivedCandidate.store(true,std::memory_order_release);}catch(...){}
}
struct AmbientBlock{BlockPos pos;int kind;std::array<char,32> name;std::chrono::steady_clock::time_point next{};};
std::mutex ambientMutex;std::vector<AmbientBlock> ambientBlocks;
void runtimeObserveAmbient(BlockPos pos,std::string_view newName)noexcept{
 try {
  const auto id=identifier(newName);
  int kind=-1;if(id=="campfire"||id=="soul_campfire")kind=0;else if(id=="fire"||id=="soul_fire")kind=1;else if(id=="lava")kind=2;else if(id=="beehive"||id=="bee_nest")kind=3;else if(id=="seagrass"||id=="tall_seagrass")kind=4;
  std::lock_guard lock(ambientMutex);
  auto it=std::find_if(ambientBlocks.begin(),ambientBlocks.end(),[&](const AmbientBlock& b){return b.pos.x==pos.x&&b.pos.y==pos.y&&b.pos.z==pos.z;});
  if(kind<0){if(it!=ambientBlocks.end())ambientBlocks.erase(it);return;}
  if(it==ambientBlocks.end()){
   if(ambientBlocks.size()>=96)ambientBlocks.erase(ambientBlocks.begin());
   AmbientBlock b{};b.pos=pos;b.kind=kind;std::memcpy(b.name.data(),newName.data(),std::min<std::size_t>(newName.size(),31));ambientBlocks.push_back(b);receivedCandidate.store(true,std::memory_order_release);
  } else {it->kind=kind;std::memset(it->name.data(),0,it->name.size());std::memcpy(it->name.data(),newName.data(),std::min<std::size_t>(newName.size(),31));}
 }catch(...){}
}
void runtimeUseBurst(BlockPos pos,const char* rule,std::string_view blockName)noexcept{
 try {if(blockName.empty()||blockName.size()>=96||!rule)return;auto& r=runtime();SpawnRequest e{};e.interaction=Interaction::ToolUse;e.pos=pos;e.session=r.queue.session();std::memcpy(e.blockId.data(),blockName.data(),blockName.size());std::strncpy(e.origin.data(),rule,47);if(r.queue.push(e))receivedCandidate.store(true,std::memory_order_release);}catch(...){}
}
bool runtimeHasWork()noexcept{return receivedCandidate.load(std::memory_order_acquire);}
void runtimeRender(void* barc,const particular::abi::ResolvedSymbols& syms)noexcept{
 try {
  auto& r=runtime();SpawnRequest e{};unsigned processed=0;
  { // If the entity render pass stalled (inventory/menu opened), the sim
    // froze mid-air. On resume, wash all stale particles off instead of
    // leaving dust hanging on screen, and drop per-particle wall-clock
    // overruns so nothing can outlive its tick lifetime in real time.
   auto wallNow=std::chrono::steady_clock::now();
   if(r.last.time_since_epoch().count()!=0){
    double gap=std::chrono::duration<double>(wallNow-r.last).count();
    if(gap>1.0){r.particles.clear();r.accumulator=0;r.last=wallNow;}
   }
   std::erase_if(r.particles,[&](const Visual& v){return std::chrono::duration<double>(wallNow-v.birth).count()>double(v.particle.lifetime)*.05+1.0;});
  }
  while(processed++<32&&r.queue.pop(e)){
   probeLogOnce(3,"render thread consumed placement");
   StateRef state=approximateBedrockState(e.blockId.data());auto rng=[&](){return nextRandom(r);};
   unsigned actual=0,missing=0,missingSprite=0,approxTerrain=0;
   const char* origin=e.origin[0]?e.origin.data():"block/placed";
   if(std::string_view(origin).starts_with("ruleset:")){
    // Station-use burst (anvil / grindstone / stonecutter): sparks at the top face.
    EmitterContext useCtx{state};unsigned burst=0;
    const bool flint=std::string_view(origin).find("flint")!=std::string_view::npos;
    const unsigned burstCount=flint?13u:14u;
    for(unsigned i=0;i<burstCount&&r.particles.size()<2048;++i){
     auto* em=resolveEmitter(origin,"default",useCtx,rng);if(!em||std::string_view(em->type)!="particle_interactions")continue;
     auto* def=findParticleDefinition(em->particle);if(!def)continue;
     auto* app=findAppearance(em->appearance[0]?em->appearance:def->appearance);if(!app)continue;
     SimVec where,vel;
     if(flint){
      where={double(e.pos.x)+.5+(unit(r)-.5)*.1,double(e.pos.y)+.55+(unit(r)-.5)*.1,double(e.pos.z)+.5+(unit(r)-.5)*.1};
      vel={(unit(r)-.5)*.25,(unit(r)+.8)*.2,(unit(r)-.5)*.25};
     } else {
      const double ang=unit(r)*6.283185307179586,rad=.16;
      where={double(e.pos.x)+.5+std::cos(ang)*rad,double(e.pos.y)+1.02,double(e.pos.z)+.5+std::sin(ang)*rad};
      vel={std::cos(ang)*.14,.2+unit(r)*.12,std::sin(ang)*.14};
     }
     Particle p{};AppearanceMotion m{};
     if(!makeParticle(*def,where,vel,rng,p)||!initialAppearance(*app,rng,m))continue;
     Color tc=appearanceTint(app);
     r.particles.push_back({p,app,unit(r),m,tc});++burst;
     if(unit(r)<.2){auto* fd=findParticleDefinition("spark/flash");auto* fa=findAppearance("spark/flash");
      if(fd&&fa){Particle fp{};AppearanceMotion fm{};if(makeParticle(*fd,where,{0,0,0},rng,fp)&&initialAppearance(*fa,rng,fm))r.particles.push_back({fp,fa,unit(r),fm,tc});}}
    }
    char msg[160];std::snprintf(msg,sizeof(msg),"use-burst rule=%s block=%.80s created=%u",origin,e.blockId.data(),burst);probeLog(msg);
    continue;
   }
   auto stats=simulatePlacement(state,e.pos,{0,0,0},{1,1,1},3,rng,
    [&](const particledata::Definition& d,const emitdata::Node& node,const Particle& p){
     if(r.particles.size()>=2048)return;
     auto appearance=findAppearance(node.appearance[0]?node.appearance:d.appearance);
     AppearanceMotion motion{};
     if(appearance&&initialAppearance(*appearance,rng,motion)){++actual;auto* sample=availableAppearanceSprite(*appearance,0,.5,.5);if(!sample||!sample->inAtlas)++missingSprite;{Color tc=appearanceTint(appearance);Color bc=needsBlockTint(appearance->id)?approximateBlockColor(state.id):tc;if(bc.r==1&&bc.g==1&&bc.b==1)bc=tc;r.particles.push_back({p,appearance,unit(r),motion,bc});}probeLogOnce(4,"custom particle created");}else {++missing;probeLogOnce(5,"custom particle appearance unavailable");}
    },
    [&](const emitdata::Node& node,SimVec where,SimVec velocity){
     // Explicitly approximate special block particles with tinted upstream dust.
     // No attempt to dereference a game block or sample its actual texture.
     if(std::string_view(node.type)!="special_particle"||std::string_view(node.particle)!="block"||!hasApproximateTerrainColor(state.id)||r.particles.size()>=2048)return;
     const auto* def=findParticleDefinition("dust/block");const auto* app=findAppearance("dust/block");
     Particle p{};AppearanceMotion motion{};
     // The vanilla special emitter carries velocity 4.0. Java's custom
     // block-dust path uses an effective 0.1 multiplier from the block
     // centre (Sand/Gravel). 4.0 * 0.025 == 0.1, so Dirt now gets exactly
     // Sand's contained launch instead of four times Sand's launch.
     SimVec contained{velocity.x*.025,velocity.y*.025,velocity.z*.025};
     if(!def||!app||!makeParticle(*def,where,contained,rng,p)||!initialAppearance(*app,rng,motion))return;
     // Terrain dust must fall and settle like Sand's, not hang in the air:
     // stronger gravity and a shorter life (Java dust dies on the ground;
     // we have no collision, so cap the lifetime instead).
     p.gravity*=3.0; if(p.lifetime>40)p.lifetime=40;
     r.particles.push_back({p,app,unit(r),motion,approximateBlockColor(state.id)});++approxTerrain;
    },origin);
   // Extra inferred one-shot events from the SAME observed placement callback.
   // Water is only known when the old layer-0 block reports water, not for
   // every waterlogged block; no fluid queries or surface collision are used.
   const bool water=e.interaction==Interaction::UnderwaterPlace;
   const auto id=identifier(state.id);const bool fire=id=="fire"||id=="soul_fire";
   const char* rule=water?"ruleset:interaction/block_placed_underwater":fire?"ruleset:interaction/fire_placed":nullptr;
   unsigned extra=0;
   if(rule){EmitterContext context{state};
    for(unsigned i=0;i<(water?8u:12u)&&r.particles.size()<2048;++i){
     auto* emitter=resolveEmitter(rule,"default",context,rng);if(!emitter||std::string_view(emitter->type)!="particle_interactions")continue;
     auto* def=findParticleDefinition(emitter->particle);if(!def)continue;
     auto* app=findAppearance(emitter->appearance[0]?emitter->appearance:def->appearance);if(!app)continue;
     SimVec pos{e.pos.x+unit(r),e.pos.y+(water?unit(r):.15),e.pos.z+unit(r)};
     SimVec velocity{(unit(r)-.5)*.08,water?.03:unit(r)*.1,(unit(r)-.5)*.08};Particle p{};AppearanceMotion m{};
     if(!makeParticle(*def,pos,velocity,rng,p)||!initialAppearance(*app,rng,m))continue;
     if(water){p.inFluid=true;p.lifetime=std::min(p.lifetime,30u);} // approximation: no fluid exit hook
     r.particles.push_back({p,app,unit(r),m,{1,1,1,1}});++extra;
    }
    char msg[160];std::snprintf(msg,sizeof(msg),"extra placement kind=%s block=%.80s created=%u",water?"water":"fire",e.blockId.data(),extra);probeLog(msg);
   }
   static unsigned reports=0;if(reports++<120){char msg[220];std::snprintf(msg,sizeof(msg),"placement-result block=%.90s custom=%u vanilla_requested=%u terrain_approx=%u empty=%u unsupported=%u created=%u appearance_missing=%u sprite_missing=%u",e.blockId.data(),stats.custom,stats.vanilla,approxTerrain,stats.empty,stats.unsupported,actual,missing,missingSprite);probeLog(msg);}
  }
  // Ambient emitters: tracked campfires / fires / lava emit continuously.
  {
   auto rngA=[&](){return nextRandom(r);};
   std::vector<AmbientBlock> snapshot;{std::lock_guard lock(ambientMutex);snapshot=ambientBlocks;}
   auto nowA=std::chrono::steady_clock::now();unsigned spawnedAmbient=0;
   for(const auto& b:snapshot){
    if(nowA<b.next||r.particles.size()>=1900||spawnedAmbient>=6)continue;
    const char* rule=nullptr;bool embers=true;unsigned spawnCount=1;
    if(b.kind==0){embers=unit(r)<.69;rule=embers?"ruleset:ambient/campfire/embers":"ruleset:ambient/campfire/sparks";spawnCount=embers?unsigned(1+unit(r)*4):unsigned(1+unit(r)*3);}
    else if(b.kind==1){embers=unit(r)<.64;rule=embers?"ruleset:ambient/fire/embers":"ruleset:ambient/fire/sparks";spawnCount=embers?unsigned(1+unit(r)*4):unsigned(1+unit(r)*3);}
    else if(b.kind==3){rule="ruleset:ambient/beehive_drip";spawnCount=1;}
    else if(b.kind==4){rule="ruleset:ambient/underwater_bubble_stream";spawnCount=2;}
    else {rule="ruleset:ambient/lava_surface";spawnCount=2;}
    StateRef st=approximateBedrockState(std::string_view(b.name.data()));
    EmitterContext actx{st};
    auto* em=resolveEmitter(rule,"default",actx,rngA);
    double nextSecs=b.kind==2?.5+unit(r)*1.0:b.kind==3?2.0+unit(r)*3.0:b.kind==4?.4+unit(r)*.8:(embers?.45+unit(r)*1.1:.18+unit(r)*.5);
    {std::lock_guard lock(ambientMutex);for(auto& live:ambientBlocks)if(live.pos.x==b.pos.x&&live.pos.y==b.pos.y&&live.pos.z==b.pos.z)live.next=nowA+std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(nextSecs));}
    if(!em||std::string_view(em->type)!="particle_interactions")continue;
    auto* def=findParticleDefinition(em->particle);if(!def)continue;
    auto* app=findAppearance(em->appearance[0]?em->appearance:def->appearance);if(!app)continue;
    for(unsigned n=0;n<spawnCount&&r.particles.size()<1900;++n){
     const bool sparkKind=(b.kind==0||b.kind==1)&&!embers;
     SimVec where,vel;
     if(sparkKind){
      where={double(b.pos.x)+.5,double(b.pos.y)+.5,double(b.pos.z)+.5};
      vel={(unit(r)-.5)*.04,.25+unit(r)*.05,(unit(r)-.5)*.04};
     } else if(b.kind==0||b.kind==1){
      where={double(b.pos.x)+.125+unit(r)*.75,double(b.pos.y)+.125+unit(r)*.75,double(b.pos.z)+.125+unit(r)*.75};
      vel={0,0,0};
     } else {
      where={double(b.pos.x)+.15+unit(r)*.7,double(b.pos.y)+(b.kind==3?.05:b.kind==1?.25+unit(r)*.6:.45+unit(r)*.3),double(b.pos.z)+.15+unit(r)*.7};
      vel={(unit(r)-.5)*.03,b.kind==4?.06+unit(r)*.05:.03+unit(r)*.05,(unit(r)-.5)*.03};
     }
     Particle p{};AppearanceMotion m{};
     if(!makeParticle(*def,where,vel,rngA,p)||!initialAppearance(*app,rngA,m))continue;
     if(b.kind==4)p.inFluid=true;
     Color tc=appearanceTint(app);
     r.particles.push_back({p,app,unit(r),m,tc});++spawnedAmbient;
     if(sparkKind&&unit(r)<.2){auto* fd=findParticleDefinition("spark/flash");auto* fa=findAppearance("spark/flash");
      if(fd&&fa){Particle fp{};AppearanceMotion fm{};if(makeParticle(*fd,where,{0,0,0},rngA,fp)&&initialAppearance(*fa,rngA,fm))r.particles.push_back({fp,fa,unit(r),fm,tc});}}
    }
   }
  }
  auto now=std::chrono::steady_clock::now();
  if(r.last.time_since_epoch().count()==0)r.last=now;
  double dt=std::clamp(std::chrono::duration<double>(now-r.last).count(),0.0,.25);r.last=now;r.accumulator+=dt;
  auto move=[](Particle&,SimVec delta){return delta;};unsigned ticks=0;
  while(r.accumulator>=.05&&ticks++<5){r.accumulator-=.05;std::size_t i=0;while(i<r.particles.size()){
    if(tick(r.particles[i].particle,move)){tickAppearance(r.particles[i].motion,r.particles[i].particle.onGround);++i;}else{r.particles[i]=r.particles.back();r.particles.pop_back();}
  }}
  std::vector<RenderSprite> sprites;sprites.reserve(r.particles.size());
  for(const auto& v:r.particles){const auto& p=v.particle;auto* sprite=availableAppearanceSprite(*v.appearance,double(p.age)/p.lifetime,v.spriteSeed,unit(r));UVRect uv{};if(!spriteUV(sprite,uv)){probeLogOnce(6,"sprite missing from embedded atlas");continue;}
   // Tint approximates selected block colors; biome sampling and appearance events remain unimplemented.
   auto pos=interpolated(p,r.accumulator/.05);auto blend=std::string_view(v.appearance->layer)=="translucent"?BlendMode::Translucent:BlendMode::Cutout;
   const auto alpha=std::clamp(r.accumulator/.05,0.0,1.0);
   const float rotation=float(v.motion.previousSpin+(v.motion.spin-v.motion.previousSpin)*alpha);
   Color col=v.color;const double frac=p.lifetime?double(p.age)/double(p.lifetime):0.0;
   if(appearanceHas(v.appearance,"age_based_alpha")&&frac>0.5)col.a*=float(1.0-(frac-0.5)*2.0);
   float sc=v.motion.scale;if(appearanceHas(v.appearance,"age_based_scale"))sc*=float(std::max(0.0,1.0-frac));
   const bool isSpark=v.appearance&&(std::string_view(v.appearance->id)=="spark/spark"||std::string_view(v.appearance->id)=="spark/soul_spark");
   SimVec mv{p.position.x-p.previous.x,p.position.y-p.previous.y,p.position.z-p.previous.z};
   sprites.push_back({pos,sc,uv,col,blend,rotation,mv,isSpark});
  }
  if(!sprites.empty()){if(r.renderer.render(barc,syms,sprites))probeLogOnce(7,"particle draw submitted");else probeLogOnce(8,"particle renderer returned without drawing");}
 }catch(...){probeLogOnce(9,"C++ exception in render runtime");}
}
}
