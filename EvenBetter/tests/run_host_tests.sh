#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${TMPDIR:-/tmp}/evenbetter-host-tests"
mkdir -p "$OUT"

CXX="${CXX:-g++}"
JSON_INCLUDE="/home/user/reference/deps/json/single_include"
PRELOADER_INCLUDE="/home/user/preloader/include"

"$CXX" -std=c++20 -Wall -Wextra -Werror -pthread \
    -I"$ROOT/src" -I"$PRELOADER_INCLUDE" -I"$JSON_INCLUDE" \
    "$ROOT/tests/host_settings_schema_test.cpp" \
    "$ROOT/src/Settings.cpp" \
    "$ROOT/src/FeatureSchemas.cpp" \
    -o "$OUT/host_settings_schema_test"
"$OUT/host_settings_schema_test"

"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/src" \
    "$ROOT/tests/host_exact_sites_test.cpp" \
    -o "$OUT/host_exact_sites_test"
"$OUT/host_exact_sites_test"

"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/src" \
    "$ROOT/tests/host_item_rarity_test.cpp" \
    -o "$OUT/host_item_rarity_test"
"$OUT/host_item_rarity_test"

"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/src" \
    "$ROOT/tests/host_smooth_swap_test.cpp" \
    -o "$OUT/host_smooth_swap_test"
"$OUT/host_smooth_swap_test"



"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/src" \
    "$ROOT/tests/host_fastxp_policy_test.cpp" \
    -o "$OUT/host_fastxp_policy_test"
"$OUT/host_fastxp_policy_test"

"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/src" -I"$PRELOADER_INCLUDE" \
    "$ROOT/tests/host_pet_test.cpp" \
    "$ROOT/src/PetModule.cpp" \
    -o "$OUT/host_pet_test"
"$OUT/host_pet_test"

"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/src" \
    "$ROOT/tests/host_pet_png_test.cpp" \
    -o "$OUT/host_pet_png_test"
"$OUT/host_pet_png_test"

"$CXX" -std=c++20 -Wall -Wextra -Werror -pthread \
    -I"$ROOT/src" -I"$PRELOADER_INCLUDE" -I"$JSON_INCLUDE" \
    "$ROOT/tests/host_v140_modules_test.cpp" \
    "$ROOT/src/CrosshairModule.cpp" \
    "$ROOT/src/SmoothHudModule.cpp" \
    "$ROOT/src/PetOwnerModule.cpp" \
    "$ROOT/src/Diagnostics.cpp" \
    -o "$OUT/host_v140_modules_test"
"$OUT/host_v140_modules_test"
