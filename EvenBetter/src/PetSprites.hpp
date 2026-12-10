#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

/* Pet sprite set. To change the pet, replace these frames and the palette;
   the module logic does not care which pet is drawn. Each frame is a 16x16
   grid; every character maps through PetPalette ('.' is transparent).
   Frame order mirrors the launcher chick set: idle, blink, walk side,
   walk front, walk back, sleep, run (two frames each). */

namespace evenbetter::pet {

inline constexpr std::size_t PetFrameSize = 16;

struct PetFrame {
    std::array<std::string_view, PetFrameSize> rows;
};

struct PetPaletteEntry {
    char key;
    std::uint32_t color;
};

inline constexpr std::array<PetPaletteEntry, 8> PetPalette{{
    {'K', 0xff26221fu},
    {'O', 0xfff09a3eu},
    {'L', 0xffffc98au},
    {'W', 0xffffffffu},
    {'P', 0xffff9fb2u},
    {'G', 0xff46b96au},
    {'D', 0xffc96a1eu},
    {'B', 0xff7ec8f7u},
}};

inline std::uint32_t petPaletteColor(char key) noexcept {
    for (const auto& entry : PetPalette)
        if (entry.key == key) return entry.color;
    return 0;
}

/* Cat (test pet). Faces right in side frames; flip is applied by the
   module when walking left. */

inline constexpr PetFrame PetIdle1{{
    "................",
    ".KK..........KK.",
    ".KPPK......KPPK.",
    ".KOOOOOOOOOOOOK.",
    "KOOOOOOOOOOOOOOK",
    "KOOGKOOOOOKGOOOK",
    "KOOOOKKPPKOOOOOK",
    ".KOOOOKKKOOOOOK.",
    ".KOLOOOOOOOOLOK.",
    "..KOLLLLLLLLOK..",
    "..KOLLLLLLLLOK..",
    "...KOO....OOK...",
    "...KOK....KOK...",
    "..KPPK....KPPK..",
    "................",
    "................",
}};

inline constexpr PetFrame PetIdle2{{
    "................",
    ".KK..........KK.",
    ".KPPK......KPPK.",
    ".KOOOOOOOOOOOOK.",
    "KOOOOOOOOOOOOOOK",
    "KOOKKOOOOOKKOOK.",
    "KOOOOKKPPKOOOOOK",
    ".KOOOOKKKOOOOOK.",
    ".KOLOOOOOOOOLOK.",
    "..KOLLLLLLLLOK..",
    "..KOLLLLLLLLOK..",
    "...KOO....OOK...",
    "...KOK....KOK...",
    "..KPPK....KPPK..",
    "................",
    "................",
}};

inline constexpr PetFrame PetWalkSide1{{
    "................",
    ".........KK.....",
    "........KPPK....",
    "........KOOOK...",
    "..K.....KOOGOKP.",
    ".KOK...KOOOOOK..",
    ".KOOOKKOOOOOK...",
    "..KOOOOOOODOK...",
    "...OOOOOOOOO....",
    "...OOO...OOO....",
    "...OK.....OK....",
    "...OK.....OK....",
    "..KPPK...KPPK...",
    "................",
    "................",
    "................",
}};

inline constexpr PetFrame PetWalkSide2{{
    "................",
    ".........KK.....",
    "........KPPK....",
    "........KOOOK...",
    "..K.....KOOGOKP.",
    ".KOK...KOOOOOK..",
    ".KOOOKKOOOOOK...",
    "..KOOOOOOODOK...",
    "...OOOOOOOOO....",
    "....OOO.OOO.....",
    ".....OK.OK......",
    "....OK...OK.....",
    "...KPPK...KPPK..",
    "................",
    "................",
    "................",
}};

inline constexpr PetFrame PetWalkFront1{{
    "................",
    ".KK..........KK.",
    ".KPPK......KPPK.",
    ".KOOOOOOOOOOOOK.",
    "KOOOOOOOOOOOOOOK",
    "KOOGKOOOOOKGOOOK",
    "KOOOOKKPPKOOOOOK",
    ".KOOOOOOOOOOOOK.",
    "..KOOOOOOOOOK...",
    "..KOLLLLLLLOK...",
    "..KOLLLLLLLOK...",
    "...KO.....OK....",
    "...OK.....KO....",
    "..KPPK...KPPK...",
    "................",
    "................",
}};

inline constexpr PetFrame PetWalkFront2{{
    "................",
    ".KK..........KK.",
    ".KPPK......KPPK.",
    ".KOOOOOOOOOOOOK.",
    "KOOOOOOOOOOOOOOK",
    "KOOGKOOOOOKGOOOK",
    "KOOOOKKPPKOOOOOK",
    ".KOOOOOOOOOOOOK.",
    "..KOOOOOOOOOK...",
    "..KOLLLLLLLOK...",
    "..KOLLLLLLLOK...",
    "....OK...KO.....",
    "....KO...OK.....",
    "...KPPK.KPPK....",
    "................",
    "................",
}};

inline constexpr PetFrame PetWalkBack1{{
    "................",
    ".KK..........KK.",
    ".KPPK......KPPK.",
    ".KOOOOOOOOOOOOK.",
    "KOOOOOOOOOOOOOOK",
    "KOOOOOOOOOOOOOOK",
    "KOOOODDDDDOOOOK.",
    ".KOOOOOOOOOOOK..",
    "..KOOOOOOOOOK...",
    "..KOLLLLLLLOK...",
    "..KOLLLLLLLOK...",
    "...KO.....OK....",
    "...OK.....KO....",
    "..KPPK...KPPK...",
    "................",
    "................",
}};

inline constexpr PetFrame PetWalkBack2{{
    "................",
    ".KK..........KK.",
    ".KPPK......KPPK.",
    ".KOOOOOOOOOOOOK.",
    "KOOOOOOOOOOOOOOK",
    "KOOOOOOOOOOOOOOK",
    "KOOOODDDDDOOOOK.",
    ".KOOOOOOOOOOOK..",
    "..KOOOOOOOOOK...",
    "..KOLLLLLLLOK...",
    "..KOLLLLLLLOK...",
    "....OK...KO.....",
    "....KO...OK.....",
    "...KPPK.KPPK....",
    "................",
    "................",
}};

inline constexpr PetFrame PetSleep1{{
    "................",
    "................",
    "................",
    "................",
    "................",
    "......KK........",
    ".....KPPK.......",
    "....KOOOOK......",
    "..KOOOOOOOKKK...",
    ".KOLLLLLLLLOOK..",
    "KOLLLLLLLLLLOOK.",
    "KOLLLLLLLLLLOOK.",
    ".KKOOOOOOOOKK...",
    "...KPPK..KPPK...",
    "................",
    "................",
}};

inline constexpr PetFrame PetSleep2{{
    "................",
    "................",
    "................",
    "................",
    "..........B.B...",
    "......KK...B....",
    ".....KPPK.......",
    "....KOOOOK......",
    "..KOOOOOOOKKK...",
    ".KOLLLLLLLLOOK..",
    "KOLLLLLLLLLLOOK.",
    "KOLLLLLLLLLLOOK.",
    ".KKOOOOOOOOKK...",
    "...KPPK..KPPK...",
    "................",
    "................",
}};

inline constexpr PetFrame PetRun1{{
    "................",
    "................",
    ".........KK.....",
    "........KPPK....",
    "........KOOOK...",
    "..K.....KOOGOKP.",
    ".KOKKKKOOOOOK...",
    "..KOOOOOOODOK...",
    "...OOOOOOOOO....",
    "..OOO.....OOO...",
    ".OK.........OK..",
    "KPPK........KPPK",
    "................",
    "................",
    "................",
    "................",
}};

inline constexpr PetFrame PetRun2{{
    "................",
    "................",
    ".........KK.....",
    "........KPPK....",
    "........KOOOK...",
    "..K.....KOOGOKP.",
    ".KOKKKKOOOOOK...",
    "..KOOOOOOODOK...",
    "...OOOOOOOOO....",
    "....OOOOOOO.....",
    ".....OK.OK......",
    "....KPPK.KPPK...",
    "................",
    "................",
    "................",
    "................",
}};

} // namespace evenbetter::pet
