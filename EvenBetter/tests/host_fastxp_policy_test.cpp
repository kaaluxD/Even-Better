// Host tests for FastXP button-filter and deadline helpers.
#include "BurstPolicy.hpp"

#include <cstdio>

namespace {
int failures = 0;
void expect(bool cond, const char* what) {
    if (!cond) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}
}  // namespace

int main() {
    using namespace fastxpbottle;

    // Use-family button filter (FNV-1a-32 action-name hashes)
    expect(isUseFamilyButton(kButtonBuildOrInteract), "build_or_interact");
    expect(isUseFamilyButton(kButtonDestroyOrInteract), "destroy_or_interact");
    expect(isUseFamilyButton(kButtonBuildOrAttack), "build_or_attack");
    expect(isUseFamilyButton(kButtonBuildOrAttackOrBlockSelect),
           "build_or_attack_or_block_select");
    expect(isUseFamilyButton(kButtonTurnInteract), "turn_interact");
    expect(isUseFamilyButton(kButtonInteract), "interact");
    expect(!isUseFamilyButton(0xf2d28308u),
           "destroy_or_attack deliberately excluded");
    expect(!isUseFamilyButton(0), "zero button excluded");

    const std::int64_t now = 10000000000LL;  // 10s
    expect(deadlineWasVanillaStamped(0, now + 200000000LL, now),
           "fresh +200ms stamp detected");
    expect(!deadlineWasVanillaStamped(0, now + 50000000LL, now),
           "+50ms deadline is not a vanilla stamp");
    expect(!deadlineWasVanillaStamped(now + 200000000LL, now + 200000000LL, now),
           "unchanged deadline is not a new stamp");
    expect(!deadlineWasVanillaStamped(now + 200000000LL, 0, now),
           "cleared deadline is not a stamp");

    expect(kBuildBackdateNs > 900000000LL,
           "build back-date exceeds max vanilla delay (900ms)");
    expect(kBuildBackdateNs == 1000000000LL,
           "build back-date is one second");

    if (failures == 0) std::printf("all fastxp policy tests passed\n");
    return failures == 0 ? 0 : 1;
}
