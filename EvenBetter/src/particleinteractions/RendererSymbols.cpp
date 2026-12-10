// Renderer symbol scanning adapted from Particular native port (LGPL-3.0).
#include "RendererSymbols.hpp"
#include <pl/memory/Signature.hpp>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <link.h>
#include <new>
#include <string>
#include <vector>
namespace particle_interactions {
namespace abi=particular::abi;
namespace {
struct ReadableRange {
    uintptr_t start{};
    uintptr_t end{};
};

std::vector<ReadableRange> collectReadableRanges(uintptr_t anchorAddr) {
    std::vector<ReadableRange> ranges;

#if defined(__linux__)
    struct PhdrSearch {
        uintptr_t anchor;
        std::vector<ReadableRange>* out;
    };
    PhdrSearch ctx{anchorAddr, &ranges};

    dl_iterate_phdr(
        [](struct dl_phdr_info* info, size_t, void* userData) -> int {
            if (!info || !info->dlpi_phdr || info->dlpi_phnum == 0) return 0;
            auto* search = static_cast<PhdrSearch*>(userData);

            bool containsAnchor = false;
            for (int i = 0; i < info->dlpi_phnum; ++i) {
                const ElfW(Phdr)& ph = info->dlpi_phdr[i];
                if (ph.p_type != PT_LOAD) continue;
                const uintptr_t s = static_cast<uintptr_t>(info->dlpi_addr + ph.p_vaddr);
                const uintptr_t e = s + static_cast<uintptr_t>(ph.p_memsz);
                if (search->anchor >= s && search->anchor < e) {
                    containsAnchor = true;
                    break;
                }
            }
            if (!containsAnchor) return 0;

            for (int i = 0; i < info->dlpi_phnum; ++i) {
                const ElfW(Phdr)& ph = info->dlpi_phdr[i];
                if (ph.p_type != PT_LOAD || (ph.p_flags & PF_R) == 0) continue;
                const uintptr_t s = static_cast<uintptr_t>(info->dlpi_addr + ph.p_vaddr);
                const uintptr_t e = s + static_cast<uintptr_t>(ph.p_memsz);
                if (e > s) {
                    search->out->push_back(ReadableRange{s, e});
                }
            }
            return 1;
        },
        &ctx);

    if (!ranges.empty()) return ranges;
#endif

    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return ranges;

    char line[4096];
    while (std::fgets(line, sizeof(line), maps)) {
        uintptr_t start = 0;
        uintptr_t end = 0;
        char perms[5] = {};
        if (std::sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %4s", &start, &end, perms) == 3 &&
            end > start && perms[0] == 'r') {
            if (!ranges.empty() && ranges.back().end == start) {
                ranges.back().end = end;
            } else {
                ranges.push_back(ReadableRange{start, end});
            }
        }
    }
    std::fclose(maps);
    return ranges;
}

bool isAddressReadable(const std::vector<ReadableRange>& ranges, uintptr_t addr, std::size_t len) noexcept {
    if (!addr || addr + len < addr) return false;
    for (const auto& r : ranges) {
        if (addr >= r.start && addr + len <= r.end) return true;
    }
    return false;
}

uintptr_t findMinecraftBase() noexcept {
    uintptr_t base = 0;
#if defined(__linux__)
    dl_iterate_phdr(
        [](struct dl_phdr_info* info, size_t, void* out) -> int {
            if (info && info->dlpi_name && std::strstr(info->dlpi_name, "libminecraftpe.so")) {
                *static_cast<uintptr_t*>(out) = static_cast<uintptr_t>(info->dlpi_addr);
                return 1;
            }
            return 0;
        },
        &base);
#endif
    return base;
}

bool matchIdaSignatureAt(uintptr_t address, const char* pattern, bool allowHookTrampoline = false) noexcept {
    if (!address || !pattern) return false;
    const auto* cursor = reinterpret_cast<const unsigned char*>(address);
    if (allowHookTrampoline) {
        uint32_t w0 = 0, w1 = 0;
        std::memcpy(&w0, cursor, 4);
        std::memcpy(&w1, cursor + 4, 4);
        if ((w0 & 0xFF000000u) == 0x58000000u &&
            (w1 & 0xFFFFFC00u) == 0xD61F0000u &&
            (w0 & 0x1Fu) == ((w1 >> 5) & 0x1Fu)) {
            return true;
        }
    }
    auto hexNib = [](char c) noexcept -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::size_t idx = 0;
    const char* p = pattern;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (*p == '?') {
            ++p;
            if (*p == '?') ++p;
            ++idx;
            continue;
        }
        const int hi = hexNib(p[0]);
        const int lo = p[1] ? hexNib(p[1]) : -1;
        if (hi < 0 || lo < 0) return false;
        if (cursor[idx] != static_cast<unsigned char>((hi << 4) | lo)) return false;
        p += 2;
        ++idx;
    }
    return idx > 0;
}

struct TexturePtrSharedPair {
    std::shared_ptr<void> clientTex;
    std::shared_ptr<void> resourceLoc;
};
static_assert(sizeof(TexturePtrSharedPair) == sizeof(abi::RawTexturePtr));

bool fallbackMaterialPtrIsValid(const abi::RawMaterialPtr* mat) noexcept {
    if (!mat || !mat->info) return false;
    const void* inner = nullptr;
    std::memcpy(&inner, static_cast<const uint8_t*>(mat->info.get()) + 0x38, sizeof(inner));
    return inner != nullptr;
}

bool fallbackTexturePtrIsValid(const abi::RawTexturePtr* tex) noexcept {
    return tex != nullptr && tex->words[0] != 0;
}

void fallbackTexturePtrCopy(abi::RawTexturePtr* dst, const abi::RawTexturePtr* src) noexcept {
    if (!dst || !src) return;
    const auto* srcPair = reinterpret_cast<const TexturePtrSharedPair*>(src);
    new (dst) TexturePtrSharedPair(*srcPair);
}

void fallbackTexturePtrDtor(abi::RawTexturePtr* self) noexcept {
    if (!self) return;
    reinterpret_cast<TexturePtrSharedPair*>(self)->~TexturePtrSharedPair();
}

// Dynamic string-anchor scanner over BaseActorRenderer::renderRopes to extract
// RenderMaterialGroup::switchable, BARC::getTextureGroup, and MaterialPtr/TexturePtr helpers.
void scanRenderRopesDynamic(uintptr_t renderRopes,
                            const std::vector<ReadableRange>& ranges,
                            abi::ResolvedSymbols& out) noexcept {
    if (!renderRopes || !isAddressReadable(ranges, renderRopes, 0xA00)) return;

    std::array<uintptr_t, 32> adrpPage{};
    std::array<uintptr_t, 32> adrpPc{};
    std::vector<uintptr_t> recentBLs;
    recentBLs.reserve(32);

    bool seenLeadMat = false;
    uintptr_t leadMatPc = 0;
    int leadMatBLIndex = 0;

    bool seenLeadTex = false;
    int leadTexBLIndex = 0;

    uintptr_t lastBL = 0;

    for (std::size_t off = 0; off < 0xA00; off += 4) {
        const uintptr_t pc = renderRopes + off;

        uint32_t adrpRd = 0;
        uintptr_t page = 0;
        if (abi::decodeAArch64Adrp(pc, adrpRd, page)) {
            adrpPage[adrpRd] = page;
            adrpPc[adrpRd] = pc;
            continue;
        }

        uint32_t addRd = 0;
        uint32_t addRn = 0;
        uint32_t addImm = 0;
        if (abi::decodeAArch64AddImm(pc, addRd, addRn, addImm)) {
            if (adrpPc[addRn] != 0 && pc - adrpPc[addRn] <= 32u) {
                const uintptr_t target = adrpPage[addRn] + addImm;
                adrpPc[addRd] = 0;

                if (isAddressReadable(ranges, target, 28u)) {
                    const char* s = reinterpret_cast<const char*>(target);
                    if (!seenLeadMat && std::strncmp(s, "entity_lead_base", 17) == 0) {
                        seenLeadMat = true;
                        leadMatPc = pc;
                        if (!recentBLs.empty() && !out.materialPtrIsValid) {
                            out.materialPtrIsValid =
                                reinterpret_cast<decltype(out.materialPtrIsValid)>(recentBLs.back());
                        }
                        continue;
                    }
                    if (!seenLeadTex && std::strncmp(s, "textures/entity/lead_rope", 26) == 0) {
                        seenLeadTex = true;
                        if (recentBLs.size() >= 2 && !out.texturePtrIsValid) {
                            out.texturePtrIsValid =
                                reinterpret_cast<decltype(out.texturePtrIsValid)>(
                                    recentBLs[recentBLs.size() - 2]);
                        }
                        if (!recentBLs.empty() && !out.barcGetTextureGroup) {
                            out.barcGetTextureGroup =
                                reinterpret_cast<decltype(out.barcGetTextureGroup)>(recentBLs.back());
                        }
                        continue;
                    }
                }

                if (seenLeadMat && !out.renderMaterialGroupSwitchable &&
                    pc > leadMatPc && pc - leadMatPc <= 0x30u &&
                    isAddressReadable(ranges, target, sizeof(void*))) {
                    out.renderMaterialGroupSwitchable = reinterpret_cast<void*>(target);
                }
            }
            continue;
        }

        if (const uintptr_t blTarget = abi::decodeAArch64BL(pc)) {
            if (seenLeadMat && !seenLeadTex && pc - leadMatPc <= 0x40u) {
                ++leadMatBLIndex;
                if (leadMatBLIndex == 1 && !out.hashedStringCtor) {
                    out.hashedStringCtor =
                        reinterpret_cast<decltype(out.hashedStringCtor)>(blTarget);
                } else if (leadMatBLIndex == 2 && !out.renderMaterialGroupGetMaterial) {
                    out.renderMaterialGroupGetMaterial =
                        reinterpret_cast<decltype(out.renderMaterialGroupGetMaterial)>(blTarget);
                }
            }

            if (seenLeadTex && leadTexBLIndex < 6) {
                ++leadTexBLIndex;
                if (leadTexBLIndex == 2 && !out.resourceLocationCtor) {
                    out.resourceLocationCtor =
                        reinterpret_cast<decltype(out.resourceLocationCtor)>(blTarget);
                } else if (leadTexBLIndex == 3 && !out.textureGroupGetTexture) {
                    out.textureGroupGetTexture =
                        reinterpret_cast<decltype(out.textureGroupGetTexture)>(blTarget);
                } else if (leadTexBLIndex == 5 && !out.texturePtrDtor) {
                    out.texturePtrDtor =
                        reinterpret_cast<decltype(out.texturePtrDtor)>(blTarget);
                }
            }

            if (out.renderMeshImmediately &&
                blTarget == reinterpret_cast<uintptr_t>(out.renderMeshImmediately) &&
                lastBL != 0 && !out.texturePtrCopy) {
                out.texturePtrCopy = reinterpret_cast<decltype(out.texturePtrCopy)>(lastBL);
            }

            lastBL = blTarget;
            recentBLs.push_back(blTarget);
            if (recentBLs.size() > 16) {
                recentBLs.erase(recentBLs.begin());
            }
        }
    }
}


} // anonymous
bool resolveRendererSymbols(abi::ResolvedSymbols& out){
 out={};
 struct FastRvaEntry {
  const char* pattern;
  uintptr_t rva;
  bool allowTrampoline;
 };
  constexpr std::array<FastRvaEntry, 18> kVerified12666Rvas{{
  {abi::signatures::kRenderEntitiesPass, 0x0a0917c4u, true},
  {abi::signatures::kBaseActorRendererRenderRopes, 0x0a0de098u, false},
  {abi::signatures::kTessellatorBegin, 0x0a1c7d40u, false},
  {abi::signatures::kTessellatorColor4f, 0x0a1c82f4u, false},
  {abi::signatures::kTessellatorNormal4f, 0x0a1c9f08u, false},
  {abi::signatures::kTessellatorVertexUV5f, 0x0a1c84c4u, false},
  {abi::signatures::kRenderMeshImmediately, 0x0ad0c18cu, false},
  {abi::signatures::kHashedStringCtor, 0x1362735cu, false},
  {abi::signatures::kResourceLocationCtor, 0x1363b624u, false},
  {abi::signatures::kRenderMaterialGroupGetMaterial, 0x1171dca0u, false},
  {abi::signatures::kTextureGroupGetTexture, 0x0a1cf60cu, false},
  {abi::signatures::kTextureGroupUploadTexture, 0x0a1d0150u, false},
  {abi::signatures::kDecodePngToImageBuffer, 0x1367d0a4u, false},
  {abi::signatures::kImageBufferFromRaw, 0x135deae4u, false},
  {abi::signatures::kTextureContainerCtor, 0x11707404u, false},
  {abi::signatures::kImageBufferDtor, 0x136e6cb4u, false},
  {abi::signatures::kMatrixStackGetTop, 0x1197e9c0u, false},
  {abi::signatures::kParticleEngineInitMaterials, 0x0a606588u, false},
 }};

 const uintptr_t mcBase = findMinecraftBase();
 const std::vector<ReadableRange> fastRanges = mcBase ? collectReadableRanges(mcBase + 0x0a0917c4u) : std::vector<ReadableRange>{};
 std::array<uintptr_t, 18> fastAddrs{};
 bool allFastMatched = (mcBase != 0 && !fastRanges.empty());
 if (allFastMatched) {
  for (std::size_t i = 0; i < kVerified12666Rvas.size(); ++i) {
   const uintptr_t candidate = mcBase + kVerified12666Rvas[i].rva;
   if (!isAddressReadable(fastRanges, candidate, 32) ||
       !matchIdaSignatureAt(candidate, kVerified12666Rvas[i].pattern, kVerified12666Rvas[i].allowTrampoline)) {
    allFastMatched = false;
    break;
   }
   fastAddrs[i] = candidate;
  }
 }

 decltype(pl::memory::resolveSignatures(std::vector<std::string>{}, abi::kMinecraftModule)) fallbackResolved;
 if (!allFastMatched) {
  std::vector<std::string> patterns;
  patterns.reserve(kVerified12666Rvas.size());
  for (const auto& entry : kVerified12666Rvas) patterns.emplace_back(entry.pattern);
  fallbackResolved = pl::memory::resolveSignatures(patterns, abi::kMinecraftModule);
 }
 auto get=[&](const char* key)->uintptr_t{
  if (allFastMatched) {
   for (std::size_t i = 0; i < kVerified12666Rvas.size(); ++i) {
    if (kVerified12666Rvas[i].pattern == key) return fastAddrs[i];
   }
  }
  auto it=fallbackResolved.find(key);
  return it==fallbackResolved.end()?0:it->second;
 };
 out.renderEntitiesPass=get(abi::signatures::kRenderEntitiesPass);
 auto ropes=get(abi::signatures::kBaseActorRendererRenderRopes);
 auto init=get(abi::signatures::kParticleEngineInitMaterials);
 auto raw=get(abi::signatures::kImageBufferFromRaw);
#define PI_RESOLVE(field, signature) out.field=reinterpret_cast<decltype(out.field)>(get(abi::signatures::signature))
 PI_RESOLVE(tessellatorBegin,kTessellatorBegin);
 PI_RESOLVE(tessellatorColor4f,kTessellatorColor4f);
 PI_RESOLVE(tessellatorNormal4f,kTessellatorNormal4f);
 PI_RESOLVE(tessellatorVertexUV,kTessellatorVertexUV5f);
 PI_RESOLVE(renderMeshImmediately,kRenderMeshImmediately);
 PI_RESOLVE(hashedStringCtor,kHashedStringCtor);
 PI_RESOLVE(resourceLocationCtor,kResourceLocationCtor);
 PI_RESOLVE(renderMaterialGroupGetMaterial,kRenderMaterialGroupGetMaterial);
 PI_RESOLVE(textureGroupGetTexture,kTextureGroupGetTexture);
 PI_RESOLVE(textureGroupUploadTexture,kTextureGroupUploadTexture);
 PI_RESOLVE(decodePngToImageBuffer,kDecodePngToImageBuffer);
 PI_RESOLVE(imageBufferFromRaw,kImageBufferFromRaw);
 PI_RESOLVE(textureContainerCtor,kTextureContainerCtor);
 PI_RESOLVE(imageBufferDtor,kImageBufferDtor);
 PI_RESOLVE(matrixStackGetTop,kMatrixStackGetTop);
#undef PI_RESOLVE
 auto anchor=ropes?ropes:out.renderEntitiesPass;
 std::vector<ReadableRange> fallbackRanges;
 if(fastRanges.empty()&&anchor)fallbackRanges=collectReadableRanges(anchor);
 const auto& ranges=!fastRanges.empty()?fastRanges:fallbackRanges;
 if(init&&isAddressReadable(ranges,init,0x1a0)){
  auto common=abi::decodeAArch64AdrpAdd(init+0x194);
  if(common&&isAddressReadable(ranges,common,sizeof(void*)))out.renderMaterialGroupCommon=reinterpret_cast<void*>(common);
  if(!out.renderMaterialGroupGetMaterial){auto f=abi::decodeAArch64BL(init+0x1a4);if(f)out.renderMaterialGroupGetMaterial=reinterpret_cast<decltype(out.renderMaterialGroupGetMaterial)>(f);}
 }
 if(raw&&isAddressReadable(ranges,raw,0x48))for(size_t off=0x10;off<0x44;off+=4){auto f=abi::decodeAArch64BL(raw+off);if(f){out.rawBufInit=reinterpret_cast<decltype(out.rawBufInit)>(f);break;}}
 if(ropes)scanRenderRopesDynamic(ropes,ranges,out);
 if(!out.materialPtrIsValid)out.materialPtrIsValid=&fallbackMaterialPtrIsValid;
 if(!out.texturePtrIsValid)out.texturePtrIsValid=&fallbackTexturePtrIsValid;
 if(!out.texturePtrCopy)out.texturePtrCopy=&fallbackTexturePtrCopy;
 if(!out.texturePtrDtor)out.texturePtrDtor=&fallbackTexturePtrDtor;
 return out.rendererReady()&&out.matrixStackGetTop;
}
}
