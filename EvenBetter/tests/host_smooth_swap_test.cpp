#include "SmoothSwap.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>

namespace {

using namespace evenbetter::smoothswap;

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::cerr << "FAIL " << what << "\n";
        ++failures;
    }
}

std::array<unsigned char, StackKeyBytes> makeStack(std::uint64_t table, std::uint64_t counter,
                                                   unsigned char count) {
    std::array<unsigned char, StackKeyBytes> bytes{};
    std::memcpy(bytes.data(), &table, sizeof(table));
    std::memcpy(bytes.data() + 8, &counter, sizeof(counter));
    bytes[0x22] = count;
    bytes[0x23] = count ? 1 : 0;
    return bytes;
}

}

int main() {
    expect(clampDurationMs(10) == MinDurationMs, "duration lower clamp");
    expect(clampDurationMs(100000) == MaxDurationMs, "duration upper clamp");
    expect(clampDurationMs(300) == 300, "duration passthrough");
    expect(curveFromInt(0) == Curve::Linear, "linear curve");
    expect(curveFromInt(1) == Curve::Smooth, "smooth curve");
    expect(curveFromInt(2) == Curve::EaseOutCubic, "ease out curve");
    expect(curveFromInt(99) == Curve::Smooth, "unknown curve falls back to smooth");

    expect(std::fabs(curveFactor(Curve::Linear, 0.5f) - 0.5f) < 1e-6f, "linear midpoint");
    expect(std::fabs(curveFactor(Curve::Smooth, 0.0f)) < 1e-6f, "smooth start");
    expect(std::fabs(curveFactor(Curve::Smooth, 1.0f) - 1.0f) < 1e-6f, "smooth end");
    expect(std::fabs(curveFactor(Curve::Smooth, 0.5f) - 0.5f) < 1e-6f, "smooth midpoint");
    expect(curveFactor(Curve::EaseOutCubic, 0.5f) > 0.5f, "ease out leads the linear curve");
    expect(std::fabs(curveFactor(Curve::Smooth, -1.0f)) < 1e-6f, "negative time clamps");
    expect(std::fabs(curveFactor(Curve::Smooth, 2.0f) - 1.0f) < 1e-6f, "overflow time clamps");

    const auto valid = makeStack(0x13d96b88, 0x7000, 3);
    const auto key = slotKeyFromStack(valid.data());
    expect(key.occupied && key.item == 0x7000 && key.count == 3, "stack key decode");
    const auto empty = makeStack(0x13d96b88, 0x7000, 0);
    expect(!slotKeyFromStack(empty.data()).occupied, "empty stack is not occupied");
    const auto nullTable = makeStack(0, 0x7000, 3);
    expect(!slotKeyFromStack(nullTable.data()).occupied, "missing table rejects the stack");
    auto clearedFlag = makeStack(0x13d96b88, 0x7000, 3);
    clearedFlag[0x23] = 0;
    expect(!slotKeyFromStack(clearedFlag.data()).occupied, "invalid flag rejects the stack");
    auto clearedCount = makeStack(0x13d96b88, 0x7000, 3);
    clearedCount[0x22] = 0;
    clearedCount[0x23] = 1;
    expect(!slotKeyFromStack(clearedCount.data()).occupied, "zero count rejects the stack");
    expect(!slotKeyFromStack(nullptr).occupied, "null stack rejects");
    expect(!(key == slotKeyFromStack(empty.data())), "count changes the key");
    expect(key == slotKeyFromStack(valid.data()), "identical stacks share a key");

    Animator animator;
    animator.configure(300, Curve::Smooth);
    expect(animator.durationMs() == 300, "configured duration");
    animator.configure(1, Curve::Linear);
    expect(animator.durationMs() == MinDurationMs, "configured duration clamps low");
    animator.configure(200, Curve::EaseOutCubic);

    const std::uintptr_t base = 0x7000000000ull;
    animator.setInventoryRange(base);
    expect(animator.slotsBase() == base, "inventory base stored");
    expect(animator.inInventoryRange(base + 5 * StackStride), "slot inside range");
    expect(!animator.inInventoryRange(base + MaxInventorySlots * StackStride),
           "slot past the inventory range");
    expect(!animator.inInventoryRange(base - 8), "slot before the inventory range");
    expect(!animator.inInventoryRange(0), "null stack outside range");

    animator.beginFrame();
    animator.recordDraw(base + 2 * StackStride, 100.0f, 400.0f);
    animator.recordDraw(base + 7 * StackStride, 250.0f, 400.0f);
    float foundX{};
    float foundY{};
    expect(animator.lookupDraw(base + 2 * StackStride, foundX, foundY), "cached source draw");
    expect(std::fabs(foundX - 100.0f) < 1e-3f && std::fabs(foundY - 400.0f) < 1e-3f,
           "cached source position");
    expect(animator.lookupDraw(base + 7 * StackStride, foundX, foundY), "cached target draw");
    expect(!animator.lookupDraw(base + 3 * StackStride, foundX, foundY), "uncached slot");
    expect(!animator.lookupDraw(base - StackStride, foundX, foundY), "out of range slot");

    const std::uint64_t start = 1000000000ull;
    expect(animator.startMove(2, 7, start), "move started from cached positions");
    expect(animator.anyActive(start), "animation active after start");
    expect(animator.activeCount(start) == 1, "one active animation");

    float outX{};
    float outY{};
    expect(animator.adjust(base + 7 * StackStride, 250.0f, 400.0f, outX, outY, start),
           "destination draw is offset at the animation start");
    expect(std::fabs(outX - 100.0f) < 1e-3f, "destination starts at the source position");
    expect(animator.adjust(base + 7 * StackStride, 250.0f, 400.0f, outX, outY,
                           start + 100000000ull),
           "destination draw is offset mid animation");
    expect(outX > 100.0f && outX < 250.0f, "destination is between source and target");
    expect(!animator.adjust(base + 2 * StackStride, 100.0f, 400.0f, outX, outY, start),
           "unrelated draw is untouched");
    expect(std::fabs(outX - 100.0f) < 1e-3f, "unrelated draw keeps its position");
    expect(!animator.adjust(0, 10.0f, 10.0f, outX, outY, start), "null stack untouched");

    expect(!animator.anyActive(start + 200000000ull), "animation expired");
    expect(!animator.adjust(base + 7 * StackStride, 250.0f, 400.0f, outX, outY,
                            start + 200000000ull),
           "expired animation stops offsetting");
    expect(std::fabs(outX - 250.0f) < 1e-3f, "expired animation restores the real position");

    expect(!animator.startMove(0, 0, start), "same slot move rejected");
    expect(!animator.startMove(40, 7, start), "out of range slot rejected");

    animator.clear();
    expect(!animator.anyActive(start), "clear stops animations");
    expect(!animator.haveSlots(), "clear drops the slot snapshot");

    Animator detector;
    detector.configure(200, Curve::Smooth);
    detector.setInventoryRange(base);
    detector.beginFrame();
    detector.recordDraw(base + 1 * StackStride, 120.0f, 300.0f);
    detector.recordDraw(base + 6 * StackStride, 260.0f, 300.0f);

    std::array<SlotKey, MaxInventorySlots> before{};
    before[1] = slotKeyFromStack(makeStack(0x13d96b88, 0x9000, 5).data());
    before[6] = SlotKey{};
    MoveEvent event{};
    expect(!detector.updateSlots(before, start, event), "first snapshot emits no move");
    expect(detector.haveSlots(), "snapshot recorded");

    std::array<SlotKey, MaxInventorySlots> after = before;
    after[1] = SlotKey{};
    after[6] = before[1];
    expect(detector.updateSlots(after, start + 16000000ull, event), "swap emits a move");
    expect(event.fromSlot == 1 && event.toSlot == 6, "swap slots reported");
    expect(detector.anyActive(start + 16000000ull), "swap started an animation");
    float movedX{};
    float movedY{};
    expect(detector.adjust(base + 6 * StackStride, 260.0f, 300.0f, movedX, movedY,
                           start + 16000000ull),
           "swapped slot draws from its old position");
    expect(std::fabs(movedX - 120.0f) < 1e-3f, "swapped slot starts at the source slot");

    expect(!detector.updateSlots(after, start + 32000000ull, event), "no change emits no move");

    /* A real two-slot swap changes both slots at once; it must still animate. */
    Animator swapper;
    swapper.configure(200, Curve::Smooth);
    swapper.setInventoryRange(base);
    swapper.beginFrame();
    swapper.recordDraw(base + 0 * StackStride, 100.0f, 300.0f);
    swapper.recordDraw(base + 4 * StackStride, 220.0f, 300.0f);
    std::array<SlotKey, MaxInventorySlots> swapBefore{};
    swapBefore[0] = slotKeyFromStack(makeStack(0x13d96b88, 0xa000, 2).data());
    swapBefore[4] = slotKeyFromStack(makeStack(0x13d96b88, 0xb000, 7).data());
    MoveEvent swapEvent{};
    expect(!swapper.updateSlots(swapBefore, start, swapEvent), "swap snapshot emits no move");
    std::array<SlotKey, MaxInventorySlots> swapAfter = swapBefore;
    swapAfter[0] = swapBefore[4];
    swapAfter[4] = swapBefore[0];
    expect(swapper.updateSlots(swapAfter, start + 16000000ull, swapEvent),
           "two-slot swap emits a move");
    expect(swapper.anyActive(start + 16000000ull), "two-slot swap animates");

    /* Draw positions stay usable across the 200 ms scan interval (many frames). */
    Animator stale;
    stale.configure(200, Curve::Linear);
    stale.setInventoryRange(base);
    stale.beginFrame();
    stale.recordDraw(base + 3 * StackStride, 111.0f, 222.0f);
    for (int i = 0; i < 12; ++i) stale.beginFrame();
    float staleX{};
    float staleY{};
    expect(stale.lookupDraw(base + 3 * StackStride, staleX, staleY),
           "cached draw survives a scan interval");

    /* Identity-keyed animation: works when the GUI draws a stack copy. */
    Animator keyed;
    keyed.configure(200, Curve::Linear);
    keyed.setInventoryRange(base);
    keyed.beginFrame();
    const auto hotKey = slotKeyFromStack(makeStack(0x13d96b88, 0xc000, 4).data());
    keyed.recordKeyDraw(hotKey, 300.0f, 500.0f);
    expect(keyed.startKeyMove(hotKey, start), "key move started");
    expect(keyed.anyKeyActive(start), "key animation active");
    float keyX{};
    float keyY{};
    expect(keyed.adjustKey(hotKey, 380.0f, 500.0f, keyX, keyY, start),
           "key draw offset at animation start");
    expect(std::fabs(keyX - 300.0f) < 1e-3f, "key draw starts at the old position");
    expect(keyed.adjustKey(hotKey, 380.0f, 500.0f, keyX, keyY, start + 100000000ull),
           "key draw offset mid animation");
    expect(keyX > 300.0f && keyX < 380.0f, "key draw is between positions");
    expect(!keyed.anyKeyActive(start + 200000000ull), "key animation expired");

    /* Render-side detection: a stack suddenly drawn at a new position    */
    /* slides in from the previous one, with no inventory scan involved.  */
    Animator observed;
    observed.configure(200, Curve::Linear);
    observed.beginFrame();
    const auto obsKey = slotKeyFromStack(makeStack(0x13d96b88, 0xd000, 9).data());
    expect(!observed.observeKeyDraw(obsKey, 100.0f, 200.0f, start),
           "first sighting does not animate");
    observed.beginFrame();
    expect(!observed.observeKeyDraw(obsKey, 100.0f, 200.0f, start + 8000000ull),
           "same position does not animate");
    observed.beginFrame();
    expect(observed.observeKeyDraw(obsKey, 240.0f, 200.0f, start + 16000000ull),
           "position jump starts a slide");
    float obsX{};
    float obsY{};
    expect(observed.adjustKey(obsKey, 240.0f, 200.0f, obsX, obsY, start + 16000000ull),
           "observed slide offsets the draw");
    expect(std::fabs(obsX - 100.0f) < 1e-3f, "observed slide starts at the old slot");
    observed.beginFrame();
    expect(!observed.observeKeyDraw(obsKey, 240.0f, 200.0f, start + 24000000ull),
           "settled position does not retrigger");

    /* Two stacks with exactly the same item and count cannot be told    */
    /* apart by identity. The safe, simple rule: identical stacks are    */
    /* never animated, so neither can inherit or steal the other's       */
    /* slide. They draw exactly where the game puts them.                */
    Animator twins;
    twins.configure(200, Curve::Linear);
    twins.beginFrame();
    const auto twinKey = slotKeyFromStack(makeStack(0x13d96b88, 0xe000, 7).data());
    expect(!twins.observeKeyDraw(twinKey, 100.0f, 200.0f, start),
           "first identical stack sighting does not animate");
    expect(!twins.observeKeyDraw(twinKey, 200.0f, 200.0f, start),
           "second identical stack sighting does not animate");
    twins.beginFrame();
    expect(!twins.observeKeyDraw(twinKey, 300.0f, 200.0f, start + 8000000ull),
           "identical stack jump does not start an ambiguous slide");
    float twinX{};
    float twinY{};
    expect(!twins.adjustKey(twinKey, 300.0f, 200.0f, twinX, twinY,
                            start + 8000000ull),
           "moved identical stack is not offset");
    expect(std::fabs(twinX - 300.0f) < 1e-3f,
           "moved identical stack keeps its real position");
    expect(!twins.adjustKey(twinKey, 200.0f, 200.0f, twinX, twinY,
                            start + 8000000ull),
           "unmoved identical stack is not offset");
    expect(std::fabs(twinX - 200.0f) < 1e-3f,
           "unmoved identical stack remains at its real position");
    expect(!twins.anyKeyActive(start + 8000000ull),
           "no animation exists for ambiguous identical stacks");

    /* A single (unique) stack still slides smoothly in a straight line. */
    Animator single;
    single.configure(200, Curve::Smooth);
    single.beginFrame();
    const auto singleKey = slotKeyFromStack(makeStack(0x13d96b88, 0xf000, 2).data());
    expect(!single.observeKeyDraw(singleKey, 100.0f, 200.0f, start),
           "unique stack first sighting does not animate");
    single.beginFrame();
    expect(single.observeKeyDraw(singleKey, 300.0f, 200.0f, start + 8000000ull),
           "unique stack jump starts one slide");
    float singleX{};
    float singleY{};
    expect(single.adjustKey(singleKey, 300.0f, 200.0f, singleX, singleY,
                            start + 8000000ull),
           "unique slide applies at its destination");
    expect(std::fabs(singleX - 100.0f) < 1e-3f, "unique slide starts at source");
    expect(single.adjustKey(singleKey, 300.0f, 200.0f, singleX, singleY,
                            start + 108000000ull),
           "unique slide applies mid-way");
    expect(singleX > 100.0f && singleX < 300.0f, "unique slide is between slots");
    expect(std::fabs(singleY - 200.0f) < 1e-3f, "unique slide stays on a straight line");

    expect(curveFromInt(3) == Curve::EaseInOutCubic, "ease in out cubic curve");
    expect(std::fabs(curveFactor(Curve::EaseInOutCubic, 0.5f) - 0.5f) < 1e-6f,
           "ease in out midpoint");
    expect(curveFactor(Curve::EaseOutCubic, 0.5f) > 0.8f, "ease out cubic is strong");

    if (failures) {
        std::cerr << "SMOOTH SWAP TEST FAIL " << failures << "\n";
        return 1;
    }
    std::cout << "SMOOTH SWAP TEST PASS\n";
    return 0;
}
