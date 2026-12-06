# Writes a header with the current build time. Run on every build (see add_custom_target(buildinfo) in CMakeLists.txt)
# so the About box never shows a stale time.
string(TIMESTAMP APFSBRIDGE_BUILD_TIME "%Y-%m-%d %H:%M:%S")
file(WRITE "${OUT}.tmp" "#pragma once\n#define APFSBRIDGE_BUILD_TIME \"${APFSBRIDGE_BUILD_TIME}\"\n")
file(RENAME "${OUT}.tmp" "${OUT}")
