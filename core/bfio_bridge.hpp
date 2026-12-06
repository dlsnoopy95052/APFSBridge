// Adapter that lets libfsapfs read through a BlockSource (via a custom libbfio handle).
// libbfio is compiled into libfsapfs.a (libyal "local" library); its prototypes are declared minimally
// in bfio_bridge.cpp because the installed libfsapfs.h hides them. Pinned to libfsapfs 20261030.
#pragma once
#include "blocksource.hpp"
#include <cstdint>
#include <memory>

namespace apfsbridge {
// Returns a libbfio handle (opaque, intptr_t*) reading from `src`. Writes are always refused.
intptr_t *bfioCreate(std::shared_ptr<BlockSource> src);
void bfioFree(intptr_t *&handle);
}
