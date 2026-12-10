#include "game_identity.hpp"
#include <cstring>
#include <link.h>
namespace cp::bedrock {
namespace {
std::uint32_t read32(const std::uint8_t* p){std::uint32_t v;std::memcpy(&v,p,4);return v;}
bool aligned(std::size_t n,std::size_t& result){if(n>static_cast<std::size_t>(-1)-3)return false;result=(n+3)&~std::size_t(3);return true;}
std::string hex(const std::uint8_t* p,std::size_t n){static constexpr char h[]="0123456789abcdef";std::string s;s.reserve(n*2);for(std::size_t i=0;i<n;++i){s+=h[p[i]>>4];s+=h[p[i]&15];}return s;}
struct Search{std::string id;};
int find_module(dl_phdr_info* info,std::size_t,void* arg){
 if(!info->dlpi_name)return 0;
 const char* name=std::strrchr(info->dlpi_name,'/');name=name?name+1:info->dlpi_name;if(std::strcmp(name,"libminecraftpe.so"))return 0;
 auto* state=static_cast<Search*>(arg);
 for(std::size_t i=0;i<info->dlpi_phnum;++i){const auto& note=info->dlpi_phdr[i];if(note.p_type!=PT_NOTE||!note.p_memsz||note.p_memsz>1048576)continue;
  bool readable=false;
  // Ensure whole note segment is inside a mapped readable PT_LOAD segment.
  for(std::size_t j=0;j<info->dlpi_phnum;++j){const auto& load=info->dlpi_phdr[j];if(load.p_type!=PT_LOAD||!(load.p_flags&PF_R)||note.p_vaddr<load.p_vaddr)continue;auto delta=note.p_vaddr-load.p_vaddr;if(delta<=load.p_memsz&&note.p_memsz<=load.p_memsz-delta){readable=true;break;}}
  if(!readable)continue;
  auto ptr=reinterpret_cast<const std::uint8_t*>(info->dlpi_addr+note.p_vaddr);auto id=gnu_build_id(ptr,static_cast<std::size_t>(note.p_memsz));if(!id.empty()){state->id=std::move(id);return 1;}
 }
 return 1;
}
}
std::string gnu_build_id(const std::uint8_t* p,std::size_t size){
 if(!p)return {};
 std::size_t off=0;
 while(off<=size&&size-off>=12){std::uint32_t namesz=read32(p+off),descsz=read32(p+off+4),type=read32(p+off+8);off+=12;std::size_t na=0,da=0;if(!aligned(namesz,na)||!aligned(descsz,da)||na>size-off)return {};const auto* name=p+off;off+=na;if(da>size-off)return {};const auto* desc=p+off;off+=da;if(type==3&&namesz==4&&std::memcmp(name,"GNU\0",4)==0&&descsz>0&&descsz<=64)return hex(desc,descsz);}
 return {};
}
std::string loaded_game_build_id(){Search s;dl_iterate_phdr(find_module,&s);return s.id;}
bool matches_supported_game(){return loaded_game_build_id()==kSupportedBuildId;}
}
