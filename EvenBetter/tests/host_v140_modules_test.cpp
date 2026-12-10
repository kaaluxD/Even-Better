#include "CrosshairModule.hpp"
#include "PetOwnerModule.hpp"
#include "SmoothHudModule.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <string>

int main() {
    using namespace evenbetter;

    assert(crosshair::classifyWorldSound("random.orb", 0.5f, 0.5f) ==
           crosshair::SoundTriggerKind::ArrowHitConfirm);
    assert(crosshair::classifyWorldSound("random.successful_hit", 1.0f, 1.0f) ==
           crosshair::SoundTriggerKind::ArrowHitConfirm);
    assert(crosshair::classifyWorldSound("random.bowhit", 1.0f, 1.0f) ==
           crosshair::SoundTriggerKind::None);
    assert(crosshair::classifyWorldSound("item.shield.break", 1.0f, 1.0f) ==
           crosshair::SoundTriggerKind::ShieldBreakDirect);
    assert(crosshair::classifyWorldSound("random.break", 1.0f, 0.9f) ==
           crosshair::SoundTriggerKind::ItemBreakGeneric);
    assert(crosshair::classifyWorldSound("step.grass", 1.0f, 1.0f) ==
           crosshair::SoundTriggerKind::None);

    assert(crosshair::isAxeIdentifier("minecraft:netherite_axe"));
    assert(crosshair::isAxeIdentifier("minecraft:diamond_axe"));
    assert(!crosshair::isAxeIdentifier("minecraft:pickaxe"));
    assert(!crosshair::isAxeIdentifier("minecraft:diamond_pickaxe"));
    assert(!crosshair::isAxeIdentifier("minecraft:diamond_sword"));

    smoothhud::HotbarAnimator anim;
    const float x0 = anim.step(100.0f, 0x1234U, 50.0f, 180.0f, 0.016f, 25);
    assert(std::fabs(x0 - 100.0f) < 1e-4f);
    const float x1 = anim.step(120.0f, 0x1234U, 50.0f, 180.0f, 0.016f, 25);
    assert(x1 > 100.5f && x1 < 119.5f);
    float cur = x1;
    for (int i = 0; i < 60; ++i) {
        cur = anim.step(120.0f, 0x1234U, 50.0f, 180.0f, 0.016f, 25);
    }
    assert(std::fabs(cur - 120.0f) < 1e-4f);
    const float xGap = anim.step(200.0f, 0x1234U, 50.0f, 180.0f, 0.50f, 25);
    assert(std::fabs(xGap - 200.0f) < 1e-4f);

    assert(petowner::sanitizeOwnerName("  Alex\n\r ") == "Alex");
    assert(petowner::formatOwnerLine("Steve").find("Steve") != std::string::npos);
    assert(petowner::formatOwnerLine("").find("Unknown") != std::string::npos);
    const std::string ownerLine = petowner::formatOwnerLine("Steve");
    assert(petowner::composePetNameTag("", ownerLine) == ownerLine);
    const std::string named = petowner::composePetNameTag("Wolfie", ownerLine);
    assert(named.find("Wolfie\n") == 0);
    assert(petowner::composePetNameTag(named, ownerLine) == named);

    std::cout << "V140 INTEGRATED MODULES TEST PASS\n";
    return 0;
}
