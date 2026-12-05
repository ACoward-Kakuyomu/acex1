#include "settings.h"

#include <initializer_list>

namespace acex1::frontend {

void applyRomDefaults(Settings& settings, const std::filesystem::path& romDirectory)
{
    const auto setIfPresent = [&](std::filesystem::path& path, std::initializer_list<const char*> names) {
        if (!path.empty()) return;
        for (const auto name : names) {
            const auto candidate = romDirectory / name;
            if (std::filesystem::exists(candidate)) {
                path = candidate;
                return;
            }
        }
    };
    if (settings.ipl.empty()) settings.ipl = romDirectory / "ipl.x1";
    setIfPresent(settings.font, {"fnt0808.x1", "font0808.x1", "FNT0808.X1", "FONT0808.X1"});
    setIfPresent(settings.font16, {"fnt0816.x1", "font0816.x1", "FNT0816.X1", "FONT0816.X1"});
    setIfPresent(settings.font1616, {"fnt1616.x1", "font1616.x1", "FNT1616.X1", "FONT1616.X1"});
    if (settings.kanjiDirectory.empty() && std::filesystem::exists(romDirectory / "kanji1.rom")) {
        settings.kanjiDirectory = romDirectory;
    }
}

std::optional<Model> modelSwitch(const std::filesystem::path& option)
{
    if (option == "--x1") return Model::X1;
    if (option == "--turbo") return Model::X1turbo;
    if (option == "--turbo-z") return Model::X1turboZ;
    return {};
}

} // namespace acex1::frontend
