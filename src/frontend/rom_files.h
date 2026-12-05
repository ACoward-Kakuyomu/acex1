#pragma once

#include "machine.h"

#include <filesystem>

namespace acex1::frontend {

std::filesystem::path executableDirectory(const std::filesystem::path& invocation);
TurboIplRom loadIpl(const std::filesystem::path& path);
FontRom loadFont(const std::filesystem::path& path);
FontRom16 loadFont16(const std::filesystem::path& path);
std::shared_ptr<const KanjiRom> loadKanji(const std::filesystem::path& directory,
                                         const std::filesystem::path& font1616);

} // namespace acex1::frontend
