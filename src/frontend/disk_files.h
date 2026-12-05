#pragma once

#include "machine.h"

#include <filesystem>

namespace acex1::frontend {

void mountDiskFile(Machine& machine, const std::filesystem::path& path, unsigned member = 1,
                   unsigned drive = 0);
void saveDiskCopy(const Machine& machine, const std::filesystem::path& destination, unsigned drive = 0);
void mountTapeFile(Machine& machine, const std::filesystem::path& path);

} // namespace acex1::frontend
