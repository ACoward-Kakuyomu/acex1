#pragma once

#include "model.h"

#include <array>
#include <filesystem>
#include <optional>

namespace acex1::frontend {

struct Settings {
    Model model = Model::X1turboZ;
    std::filesystem::path ipl, font, font16, tape;
    std::filesystem::path kanjiDirectory, font1616;
    std::array<std::filesystem::path, 2> disks;
};

void applyRomDefaults(Settings& settings, const std::filesystem::path& romDirectory);
std::optional<Model> modelSwitch(const std::filesystem::path& option);

} // namespace acex1::frontend
