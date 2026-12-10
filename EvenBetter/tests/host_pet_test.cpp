#include "PetModule.hpp"
#include "PetSprites.hpp"

#include <array>
#include <cassert>
#include <iostream>
#include <string_view>
#include <span>

/* Host stub: no launcher here, so image registration "fails" and the pet
   must fall back to rectangle rendering (asserted below). */
namespace pl::modmenu {
bool registerImage(std::string_view, std::span<const unsigned char>, int, int) {
    return false;
}
}

int main() {
    using namespace evenbetter::pet;
    const std::array<const PetFrame*, 12> frames{
        &PetIdle1, &PetIdle2, &PetWalkSide1, &PetWalkSide2,
        &PetWalkFront1, &PetWalkFront2, &PetWalkBack1, &PetWalkBack2,
        &PetSleep1, &PetSleep2, &PetRun1, &PetRun2};
    std::size_t filledCells = 0;
    for (const PetFrame* frame : frames) {
        for (const std::string_view row : frame->rows) {
            assert(row.size() == PetFrameSize);
            for (const char cell : row) {
                assert(cell == '.' || petPaletteColor(cell) != 0);
                if (cell != '.') ++filledCells;
            }
        }
    }
    assert(filledCells > 200);

    resetPet();
    std::vector<pl::modmenu::DrawCommand> commands;
    appendPetCommands(1280.0f, 720.0f, 1000000000LL, commands);
    assert(!commands.empty());
    for (const auto& command : commands) {
        assert(command.type == pl::modmenu::DrawCommandType::RectFilled);
        assert(command.w > 0.0f && command.h > 0.0f);
        assert(command.x >= 0.0f && command.x < 1280.0f);
        assert(command.y >= 0.0f && command.y < 720.0f);
    }
    const std::size_t firstCount = commands.size();
    commands.clear();
    appendPetCommands(1280.0f, 720.0f, 1000000000LL + 5000000000LL, commands);
    assert(!commands.empty());
    static_cast<void>(firstCount);

    std::cout << "PET TEST PASS\n";
    return 0;
}
