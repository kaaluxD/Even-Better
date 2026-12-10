#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"
#include "particleinteractions/BedrockABI.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>

namespace {

constexpr const char* kEnginePath = "/var/tmp/minecraft-1.26.70/libminecraftpe.so";
constexpr std::uintptr_t kFirstLoadLimit = 0x1386d4a0ULL;

struct NamedSite {
    const char* name;
    std::string_view signature;
    std::uintptr_t rva;
};

constexpr std::array<NamedSite, 46> IntegratedV140Sites{{
    {"HudCursorRenderer::render", R"SIG(E9 23 B9 6D FD 7B 01 A9 FC 6F 02 A9 FA 67 03 A9 F8 5F 04 A9 F6 57 05 A9 F4 4F 06 A9 FD 43 00 91 FF 43 12 D1 5C D0 3B D5 F4 03 00 AA 00 40 00 91 88 17 40 F9 F6 03 03 AA F3 03 02 AA F5 03 01 AA)SIG", 0x8d4068cULL},
    {"ScreenRenderer::fill", R"SIG(FF 03 02 D1 EB 2B 03 6D E9 23 04 6D FD 7B 05 A9 F5 33 00 F9 F4 4F 07 A9 FD 43 01 91 55 D0 3B D5 F3 03 01 AA 68 40 20 1E A8 16 40 F9 49 40 20 1E 2A 40 20 1E 0B 40 20 1E E8 17 00 F9 20 18 40 F9)SIG", 0x8ca61e8ULL},
    {"MinecraftUIRenderContext::getScreenContext", R"SIG(00 08 40 F9 C0 03 5F D6 FF 43 03 D1 EB 2B 05 6D E9 23 06 6D FD 7B 07 A9 FC 6F 08 A9 FA 67 09 A9 F8 5F 0A A9 F6 57 0B A9 F4 4F 0C A9 FD C3 01 91 48 D0 3B D5 F9 03 06 2A F7 03 05 AA E8 17 00 F9)SIG", 0xacc984cULL},
    {"Tessellator::begin", R"SIG(E4 03 03 2A E3 03 02 2A 22 00 80 52 ? ? ? ? 00 10 2E 1E 22 00 40 BD E1 03 22 1E 01 10 2E 1E 50 20 20 1E 6D 01 00 54 22 04 40 BD 50 20 20 1E CD 01 00 54 08 50 46 39 01 8C 01 BD 28 02 00 36)SIG", 0xa1c7f54ULL},
    {"Tessellator::vertex", R"SIG(FF C3 02 D1 EA 1B 00 FD E9 23 04 6D FD 7B 05 A9 FC 6F 06 A9 FA 67 07 A9 F8 5F 08 A9 F6 57 09 A9 F4 4F 0A A9 FD 43 01 91 5B D0 3B D5 68 17 40 F9 E8 17 00 F9 08 90 42 B9 09 94 42 B9 1F 01 09 6B)SIG", 0xa1c8590ULL},
    {"MeshHelpers::renderMeshImmediately", R"SIG(FD 7B BC A9 FC 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 FF C3 09 D1 57 D0 3B D5 F6 03 00 AA E0 03 01 AA E8 16 40 F9 F4 03 03 AA F5 03 02 AA F3 03 01 AA A8 83 1F F8 ? ? ? ? C0 02 00 37)SIG", 0xad0bca8ULL},
    {"HitResult::getEntity", R"SIG(FF 43 01 D1 FD 7B 03 A9 F3 23 00 F9 FD C3 00 91 53 D0 3B D5 E8 03 00 AA E0 23 00 91 69 16 40 F9 01 E1 00 91 A9 83 1F F8 ? ? ? ? E0 23 00 91 ? ? ? ? A0 00 00 36 E0 23 00 91 21 00 80 52)SIG", 0x10a296e4ULL},
    {"Actor::getLevel", R"SIG(00 F8 40 F9 C0 03 5F D6 FF 43 02 D1 FD 7B 06 A9 F6 57 07 A9 F4 4F 08 A9 FD 83 01 91 55 D0 3B D5 F3 03 00 AA A8 16 40 F9 A8 83 1F F8 00 40 41 F9 60 00 00 B4 ? ? ? ? 00 0F 00 37 60 6A 41 F9)SIG", 0xf55f42cULL},
    {"Actor::getUniqueID", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 09 08 40 F9 EA F5 8A 52 2A 1F A3 72 28 41 40 B9 2B 1D 40 F9 08 01 0B 4B 08 7D 03 53 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9)SIG", 0xf566558ULL},
    {"Actor::hasType", R"SIG(FD 7B BF A9 FD 03 00 91 09 08 40 F9 2A 83 94 52 2D 1C 00 12 6A ED A9 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 0D 05 00 34 6B 01 40 F9)SIG", 0xf565524ULL},
    {"Actor::getStatusFlag", R"SIG(00 20 00 91 ? ? ? ? 09 08 40 F9 EA 7C 8F 52 AA 9D B8 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9 7F 05 00 B1 80 04 00 54)SIG", 0xf568d88ULL},
    {"Actor::getArmor", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 00 20 00 91 F3 03 01 2A ? ? ? ? 08 00 40 F9 E1 03 13 2A 02 21 40 F9 F3 0B 40 F9 FD 7B C2 A8 40 00 1F D6 00 00 80 12 C0 03 5F D6 00 00 80 12 C0 03 5F D6)SIG", 0xf5780e4ULL},
    {"Actor::getOffhandSlot", R"SIG(FD 7B BF A9 FD 03 00 91 00 20 00 91 ? ? ? ? 08 00 40 F9 02 21 40 F9 21 00 80 52 FD 7B C1 A8 40 00 1F D6 28 1C 00 72 00 01 00 54 1F 05 00 71 61 01 00 54 08 4F 80 52 09 00 40 F9 E1 03 02 AA)SIG", 0xf578904ULL},
    {"Player::isBlocking", R"SIG(FF 03 01 D1 FD 7B 01 A9 F5 13 00 F9 F4 4F 03 A9 FD 43 00 91 55 D0 3B D5 01 09 80 52 F3 03 00 AA A8 16 40 F9 E8 07 00 F9 ? ? ? ? 40 04 00 36 E0 03 13 AA ? ? ? ? 08 00 40 F9 08 BD 42 F9)SIG", 0xfc04e0cULL},
    {"Mob::updateGliding", R"SIG(E0 03 13 AA 01 04 80 52 ? ? ? ? 60 07 00 36 E0 03 13 AA 21 00 80 52 ? ? ? ? 08 00 40 F9 F4 03 00 AA 08 19 40 F9 00 01 3F D6 60 06 00 36 ? ? ? ? 21 E0 37 91 E0 03 14 AA E2 03 1F 2A)SIG", 0xf2b04ecULL},
    {"ItemStackBase::isInstance", R"SIG(E2 01 00 36 FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA E0 03 01 AA ? ? ? ? E2 03 00 AA E3 03 01 AA E0 03 13 AA E1 03 02 AA E2 03 03 AA F3 0B 40 F9 FD 7B C2 A8 ? ? ? ? 08 04 40 F9)SIG", 0xffcd07cULL},
    {"ItemStackBase::getItem", R"SIG(08 04 40 F9 68 00 00 B4 00 01 40 F9 C0 03 5F D6 E0 03 1F AA C0 03 5F D6 08 04 40 F9 E8 00 00 B4 08 01 40 F9 A8 00 00 B4 08 A5 40 F9 1F 01 00 F1 E0 07 9F 1A C0 03 5F D6 E0 03 1F 2A C0 03 5F D6)SIG", 0xffc78f8ULL},
    {"SynchedActorData::getInt64", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 08 00 40 F9 28 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B E9 01 00 54 29 3C 40 92 13 79 69 F8 93 01 00 B4 68 02 40 F9 E0 03 13 AA 08 0D 40 F9 00 01 3F D6 08 1C 00 12 1F 1D 00 71)SIG", 0xf2b7cf8ULL},
    {"SynchedActorData::getCompoundTag", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 08 00 40 F9 C8 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B E9 01 00 54 29 3C 40 92 13 79 69 F8 93 01 00 B4 68 02 40 F9 E0 03 13 AA)SIG", 0xf2bd5c4ULL},
    {"CompoundTag::getByte", R"SIG(FF 03 01 D1 FD 7B 02 A9 F4 4F 03 A9 FD 83 00 91 54 D0 3B D5 F3 03 00 AA 00 20 00 91 88 16 40 F9 A8 83 1F F8 E1 8B 00 A9 E1 23 00 91 ? ? ? ? 68 42 00 91 1F 01 00 EB C0 00 00 54 08 60 40 B9 1F 05 00 71 61 00 00 54)SIG", 0x11b2e280ULL},
    {"FireworksRocketActor::tick", R"SIG(FF 83 05 D1 EA 73 00 FD E9 23 0F 6D FD 7B 10 A9 FC 6F 11 A9 FA 67 12 A9 F8 5F 13 A9 F6 57 14 A9 F4 4F 15 A9 FD 03 04 91 5B D0 3B D5 F3 03 00 AA 00 00 05 91 68 17 40 F9 41 02 80 52 A8 03 1D F8)SIG", 0xfb26b9cULL},
    {"ProjectileComponent::onHit", R"SIG(EC 0F 17 FC EB 2B 01 6D E9 23 02 6D FD 7B 03 A9 FC 6F 04 A9 FA 67 05 A9 F8 5F 06 A9 F6 57 07 A9 F4 4F 08 A9 FD C3 00 91 FF 83 07 D1 5B D0 3B D5 F3 03 00 AA E0 03 02 AA 68 17 40 F9 F7 03 02 AA)SIG", 0xba3da70ULL},
    {"GameMode::attack", R"SIG(FF 43 07 D1 FD 7B 18 A9 FC CB 00 F9 F8 5F 1A A9 F6 57 1B A9 F4 4F 1C A9 FD 03 06 91 58 D0 3B D5 F3 03 00 AA F4 03 03 AA 08 17 40 F9 F5 03 02 2A F6 03 01 AA A8 83 1F F8 00 04 40 F9 ? ? ? ?)SIG", 0xf99c554ULL},
    {"LevelRendererPlayer::playSound", R"SIG(E9 23 B9 6D FD 7B 01 A9 FC 6F 02 A9 FA 67 03 A9 F8 5F 04 A9 F6 57 05 A9 F4 4F 06 A9 FD 43 00 91 FF 43 0A D1 57 D0 3B D5 F4 03 01 AA F6 03 00 AA E8 16 40 F9 E1 03 02 AA F5 03 03 2A 29 40 20 1E)SIG", 0xad63918ULL},
    {"LevelRendererPlayer::extractNameTags", R"SIG(FF 43 07 D1 EB 2B 15 6D E9 23 16 6D FD 7B 17 A9 FC 6F 18 A9 FA 67 19 A9 F8 5F 1A A9 F6 57 1B A9 F4 4F 1C A9 FD C3 05 91 5B D0 3B D5 F7 03 01 AA F5 03 00 AA 69 17 40 F9 F4 03 08 AA A9 03 1D F8)SIG", 0xad68c38ULL},
    {"ActorRenderDispatcher::extractText", R"SIG(EF 3B B6 6D ED 33 01 6D EB 2B 02 6D E9 23 03 6D FD 7B 04 A9 FC 6F 05 A9 FA 67 06 A9 F8 5F 07 A9 F6 57 08 A9 F4 4F 09 A9 FD 03 01 91 FF 43 06 D1 53 D0 3B D5 F7 03 00 AA E0 03 03 AA 69 16 40 F9)SIG", 0xa0db7e8ULL},
    {"Actor::isTame", R"SIG(00 20 00 91 81 03 80 52 ? ? ? ? 00 20 00 91 41 08 80 52 ? ? ? ? FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 13 F8 40 F9 ? ? ? ? 68 02 40 F9 E1 03 00 AA 02 15 41 F9 E0 03 13 AA F3 0B 40 F9)SIG", 0xf568e5cULL},
    {"SynchedActorData::getInt64", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 08 00 40 F9 28 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B E9 01 00 54 29 3C 40 92 13 79 69 F8 93 01 00 B4 68 02 40 F9 E0 03 13 AA 08 0D 40 F9 00 01 3F D6 08 1C 00 12 1F 1D 00 71)SIG", 0xf2b7cf8ULL},
    {"SynchedActorData::getString", R"SIG(FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 08 00 40 F9 E8 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B 89 02 00 54 29 3C 40 92 ? ? ? ? 00 20 25 91 08 79 69 F8 88 01 00 B4)SIG", 0xf2c9a10ULL},
    {"Actor::getVehicle", R"SIG(FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 09 08 40 F9 CA 81 81 52 8A 1C B3 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9 7F 05 00 B1)SIG", 0xf566458ULL},
    {"Actor::getUniqueID", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 09 08 40 F9 EA F5 8A 52 2A 1F A3 72 28 41 40 B9 2B 1D 40 F9 08 01 0B 4B 08 7D 03 53 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9)SIG", 0xf566558ULL},
    {"FontHandle::getFont", R"SIG(08 0C 40 F9 28 01 00 B4 08 01 40 39 C8 01 00 34 ? ? ? ? 09 20 40 F9 4A F1 44 F9 5F 01 09 EB 61 02 00 54 ? ? ? ? ? ? ? ? CA 1B 98 52 29 25 44 F9 AA D5 BB 72 2A 01 00 B9 08 01 40 39)SIG", 0x8cd8f68ULL},
    {"FontHandle::~FontHandle", R"SIG(FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 00 AA ? ? ? ? 08 81 2D 91 08 00 00 F9 ? ? ? ? 21 A0 1E 91 ? ? ? ? 74 1E 40 F9 B4 00 00 B4 81 22 00 91 00 00 80 92 ? ? ? ? 20 03 00 B4)SIG", 0x8cdb040ULL},
    {"NameTagVec::appendRange", R"SIG(FF 03 03 D1 FD 7B 06 A9 FC 6F 07 A9 FA 67 08 A9 F8 5F 09 A9 F6 57 0A A9 F4 4F 0B A9 FD 83 01 91 5A D0 3B D5 48 17 40 F9 9F 04 00 F1 A8 83 1F F8 2B 2E 00 54 19 A0 40 A9 F6 03 04 AA F4 03 02 AA)SIG", 0xad97748ULL},
    {"NameTagVec::destroy", R"SIG(FF 43 01 D1 FD 7B 01 A9 F8 5F 02 A9 F6 57 03 A9 F4 4F 04 A9 FD 43 00 91 55 D0 3B D5 A8 16 40 F9 E8 07 00 F9 16 00 40 F9 F6 03 00 B4 08 04 40 F9 F3 03 00 AA E0 03 16 AA 1F 01 16 EB 00 03 00 54 14 C1 00 D1 17 00 80 12)SIG", 0xa0df678ULL},
    {"kRvaSpriteRender", R"SIG(EF 3B B6 6D ED 33 01 6D EB 2B 02 6D E9 23 03 6D FD 7B 04 A9 FC 6F 05 A9 FA 67 06 A9 F8 5F 07 A9 F6 57 08 A9 F4 4F 09 A9 FD 03 01 91 FF 43 09 D1 57 D0 3B D5 F4 03 00 AA F3 03 01 AA E8 16 40 F9)SIG", 0x8d70f8cULL},
    {"kRvaUiSetCachedPos", R"SIG(FF 83 01 D1 E9 23 02 6D FD 7B 03 A9 F6 57 04 A9 F4 4F 05 A9 FD C3 00 91 56 D0 3B D5 08 E4 00 2F F3 03 00 AA C8 16 40 F9 E8 0F 00 F9 00 44 40 F9 20 03 00 B4 ? ? ? ? 09 E4 00 2F E0 0B 00 F9)SIG", 0x8d87838ULL},
    {"kRvaProducerPrimary", R"SIG(E0 03 18 AA E8 4F 00 B9 ? ? ? ? 68 DA 45 B9 1F 00 08 6B 02 01 00 54 A0 02 41 F8 ? ? ? ? E1 03 00 AA A2 22 40 F9 63 DA 45 B9 E0 03 18 AA)SIG", 0xad550e4ULL},
    {"kRvaAsyncTaskHeadPrimary", R"SIG(FF 03 07 D1 FD 7B 18 A9 FC 5F 19 A9 F6 57 1A A9 F4 4F 1B A9 FD 03 06 91 57 D0 3B D5 ? ? ? ? 94 E2 0D 91 E8 16 40 F9 F3 03 00 AA E0 03 14 AA)SIG", 0xad8e8c8ULL},
    {"PlayerApplyItemCooldown", R"SIG(FF 83 02 D1 FD 7B 06 A9 F7 3B 00 F9 F6 57 08 A9 F4 4F 09 A9 FD 83 01 91 56 D0 3B D5 F4 03 00 AA E0 03 01 AA C8 16 40 F9 F3 03 02 2A F5 03 01 AA A8 83 1F F8 28 00 40 F9 08 9D 41 F9 00 01 3F D6 5D 87 E8 94 62 2C F9 D0 42 FC 15 91 E8 23 00 91 23 01 80 52 BB 48 E2 97 E0 A3 00 91 E1 23 00 91 42 88 E8 94 E8 23 40 39 68 00 00 36 E0 0F 40 F9 27 BC EE 94 E0 A3 00 91 F7 A3 00 91 16 89 E8 94 40 01 00 37 A8 02 40 F9 08 A1 41 F9 E0 03 15 AA 00 01 3F D6 E2 03 00 2A E1 A3 00 91 63 02 00 12)SIG", 0xfc05174ULL},
    {"PlayerIsItemOnCooldown", R"SIG(FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 28 00 40 F9 F3 03 00 AA E0 03 01 AA 08 9D 41 F9 00 01 3F D6 E1 03 00 AA E0 03 13 AA F3 0B 40 F9 FD 7B C2 A8 B2 FF FF 17 20 00 80 52 C0 03 5F D6 00 18 4B B9 C0 03 5F D6 01 18 0B B9 C0 03 5F D6 FF C3 01 D1 FD 7B 03 A9 F8 5F 04 A9 F6 57 05 A9 F4 4F 06 A9 FD C3 00 91 56 D0 3B D5 F5 2A 02 D0 B5 82 11 91 C8 16 40 F9 F3 03 00 AA E0 03 15 AA A8 83 1F F8 C1 3C EE 94 E8 2A 02 D0 17 A1 42 F9 F7 0A 00 B4 E8 02 40 39 A8 0A 00 34 E8 2A 02 D0 14 A5 42 F9)SIG", 0xfc1975cULL},
    {"LocalPlayerNormalTick", R"SIG(E8 0F 19 FC FD 7B 01 A9 FC 6F 02 A9 FA 67 03 A9 F8 5F 04 A9 F6 57 05 A9 F4 4F 06 A9 FD 43 00 91 FF C3 09 D1 54 D0 3B D5 F3 03 00 AA 88 16 40 F9 A8 03 1E F8 08 E0 79 39 E8 02 00 34 68 CA 4C B9 1F 01 00 71 6C 02 00 54 60 62 46 F9 F5 03 14 AA 08 00 40 F9 08 19 43 F9 00 01 3F D6 40 01 00 B4 08 00 40 F9 F4 03 00 AA 08 91 40 F9 00 01 3F D6 A0 00 00 36 88 02 40 F9 E0 03 14 AA 08 35 40 F9 00 01 3F D6 88 0C 80 52 F4 03 15 AA 68 CA 0C B9 7F E2 39 39 60 22 00 91 DA 50 4D 94 20 6C 00 36)SIG", 0xa4d327cULL},
    {"BasicTimerResetInterval", R"SIG(E8 0F 1E FC FD FB 00 A9 F3 0F 00 F9 FD 23 00 91 F3 03 00 AA 00 18 40 F9 40 01 00 B4 08 00 40 F9 08 40 60 1E 08 19 40 F9 00 01 3F D6 68 02 00 6D FD FB 40 A9 F3 0F 40 F9 E8 07 42 FC C0 03 5F D6 94 F0 8F 96 FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA 00 18 40 F9 60 01 00 B4 08 00 40 F9 08 19 40 F9 00 01 3F D6 62 06 40 6D 21 28 62 1E 00 38 61 1E 60 06 00 FD F3 0B 40 F9 FD 7B C2 A8 C0 03 5F D6 83 F0 8F 96 FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 00 E4 00 2F 01 00 40 FD 00 C0 22 1E)SIG", 0x13602d44ULL},
    {"ClientBaiExecutor", R"SIG(FF 43 06 D1 FD 7B 13 A9 FC 6F 14 A9 FA 67 15 A9 F8 5F 16 A9 F6 57 17 A9 F4 4F 18 A9 FD C3 04 91 5B D0 3B D5 F7 03 03 AA F6 03 02 AA 68 17 40 F9 F3 03 00 AA F8 03 01 AA A8 83 1E F8 08 00 40 F9 08 4D 44 F9 00 01 3F D6 05 03 40 B9 E4 03 00 2A E0 13 02 91 21 00 80 52 42 00 80 52 63 00 80 52 A1 AF 2D 95 68 02 40 F9 08 39 40 F9 E0 03 13 AA 00 01 3F D6 F4 03 00 AA E0 3F 00 F9 20 01 00 B4 68 02 40 F9 08 3D 42 F9 E0 03 13 AA 00 01 3F D6 80 00 00 B4 E0 03 14 AA 21 C3 9B 95 20 02 00 36 33 00 80 52 E0 13 02 91 90 AF 2D 95 68 17 40 F9 A9 83 5E F8 1F 01 09 EB 81 35 00 54 E0 03 13 2A)SIG", 0x8e91b94ULL},
    {"GameModeContinueBuildBlock", R"SIG(FF 43 05 D1 EA 6B 00 FD E9 23 0E 6D FD 7B 0F A9 FC 6F 10 A9 FA 67 11 A9 F8 5F 12 A9 F6 57 13 A9 F4 4F 14 A9 FD C3 03 91 5B D0 3B D5 F3 03 00 AA F4 03 01 AA 68 17 40 F9 E1 03 03 2A 08 40 20 1E F5 03 03 2A A8 03 1D F8 00 04 40 F9 E2 53 00 39 15 6A EF 97 E1 03 00 AA E0 A3 00 91 C8 19 19 94 76 06 40 F9 E0 A3 00 91 F4 A5 18 94 A0 01 00 B4 88 02 40 F9 89 0A 40 B9 E8 0F 00 F9 E9 23 00 B9 08 00 40 F9 08 F9 41 F9 E1 A3 00 91 E3 53 00 91 E4 63 00 91 E2 03 16 AA 00 01 3F D6 18 00 00 14 E0 03 16 AA 51 06 EF 97 08 00 40 F9 F6 03 00 AA 08 09 40 F9 E1 03 14 AA 00 01 3F D6 88 02 40 F9)SIG", 0xf99e0c0ULL},
    {"operator_delete_plt", R"SIG(D0 45 00 F0 11 0A 41 F9 10 42 08 91 20 02 1F D6)SIG", 0x137b4280ULL},
}};

constexpr std::array<NamedSite, 18> ParticleRendererSites{{
    {"PI::kRenderEntitiesPass", particular::abi::signatures::kRenderEntitiesPass, 0x0a0917c4ULL},
    {"PI::kBaseActorRendererRenderRopes", particular::abi::signatures::kBaseActorRendererRenderRopes, 0x0a0de098ULL},
    {"PI::kTessellatorBegin", particular::abi::signatures::kTessellatorBegin, 0x0a1c7d40ULL},
    {"PI::kTessellatorColor4f", particular::abi::signatures::kTessellatorColor4f, 0x0a1c82f4ULL},
    {"PI::kTessellatorNormal4f", particular::abi::signatures::kTessellatorNormal4f, 0x0a1c9f08ULL},
    {"PI::kTessellatorVertexUV5f", particular::abi::signatures::kTessellatorVertexUV5f, 0x0a1c84c4ULL},
    {"PI::kRenderMeshImmediately", particular::abi::signatures::kRenderMeshImmediately, 0x0ad0c18cULL},
    {"PI::kHashedStringCtor", particular::abi::signatures::kHashedStringCtor, 0x1362735cULL},
    {"PI::kResourceLocationCtor", particular::abi::signatures::kResourceLocationCtor, 0x1363b624ULL},
    {"PI::kRenderMaterialGroupGetMaterial", particular::abi::signatures::kRenderMaterialGroupGetMaterial, 0x1171dca0ULL},
    {"PI::kTextureGroupGetTexture", particular::abi::signatures::kTextureGroupGetTexture, 0x0a1cf60cULL},
    {"PI::kTextureGroupUploadTexture", particular::abi::signatures::kTextureGroupUploadTexture, 0x0a1d0150ULL},
    {"PI::kDecodePngToImageBuffer", particular::abi::signatures::kDecodePngToImageBuffer, 0x1367d0a4ULL},
    {"PI::kImageBufferFromRaw", particular::abi::signatures::kImageBufferFromRaw, 0x135deae4ULL},
    {"PI::kTextureContainerCtor", particular::abi::signatures::kTextureContainerCtor, 0x11707404ULL},
    {"PI::kImageBufferDtor", particular::abi::signatures::kImageBufferDtor, 0x136e6cb4ULL},
    {"PI::kMatrixStackGetTop", particular::abi::signatures::kMatrixStackGetTop, 0x1197e9c0ULL},
    {"PI::kParticleEngineInitMaterials", particular::abi::signatures::kParticleEngineInitMaterials, 0x0a606588ULL},
}};

bool check(std::uintptr_t rva, std::string_view signature, std::ifstream& file) {
    if (rva >= kFirstLoadLimit) return false;
    const auto read = [&file](void* output, std::uintptr_t address,
                             std::size_t bytes) noexcept -> bool {
        file.clear();
        file.seekg(static_cast<std::streamoff>(address), std::ios::beg);
        if (!file.good()) return false;
        file.read(static_cast<char*>(output), static_cast<std::streamsize>(bytes));
        return file.good();
    };
    return evenbetter::matchesVerifiedSignature(rva, signature, read);
}

}

int main() {
    std::ifstream file(kEnginePath, std::ios::binary);
    if (!file) {
        std::cerr << "EXACT ENGINE OPEN FAIL\n";
        return 1;
    }
    std::size_t passed = 0;
    for (const auto& site : evenbetter::CombatExactSites) {
        if (!check(site.rva, site.signature, file)) {
            std::cerr << "COMBAT SITE FAIL " << std::hex << site.rva << std::dec << "\n";
            return 1;
        }
        ++passed;
    }
    for (const auto& site : evenbetter::ChestplateExactSites) {
        if (!check(site.rva, site.signature, file)) {
            std::cerr << "CHESTPLATE SITE FAIL " << std::hex << site.rva << std::dec << "\n";
            return 1;
        }
        ++passed;
    }
    for (const auto& site : evenbetter::VerifiedSites) {
        if (!check(site.expected, site.signature, file)) {
            std::cerr << "EXPANDED SITE FAIL " << std::hex << site.expected << std::dec << "\n";
            return 1;
        }
        ++passed;
    }
    for (const auto& site : IntegratedV140Sites) {
        if (!check(site.rva, site.signature, file)) {
            std::cerr << "V140 SITE FAIL " << site.name << " @ 0x" << std::hex << site.rva << std::dec << "\n";
            return 1;
        }
        ++passed;
    }
    for (const auto& site : ParticleRendererSites) {
        if (!check(site.rva, site.signature, file)) {
            std::cerr << "PI RENDERER SITE FAIL " << site.name << " @ 0x" << std::hex << site.rva << std::dec << "\n";
            return 1;
        }
        ++passed;
    }
    const auto wrongRead = [&file](void* output, std::uintptr_t address,
                                   std::size_t bytes) noexcept -> bool {
        file.clear();
        file.seekg(static_cast<std::streamoff>(address), std::ios::beg);
        if (!file.good()) return false;
        file.read(static_cast<char*>(output), static_cast<std::streamsize>(bytes));
        return file.good();
    };
    if (evenbetter::matchesVerifiedSignature(0, "00 00 00 00", wrongRead)) {
        std::cerr << "NEGATIVE BYTE CHECK FAIL\n";
        return 1;
    }
    std::cout << "EXACT SITE BYTE CHECK PASS " << passed << "\n";
    return 0;
}
