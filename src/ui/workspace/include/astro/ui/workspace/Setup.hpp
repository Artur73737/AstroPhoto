#pragma once
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
#include <vector>
namespace astro::ui {
class TelescopePanel;
struct SetupLibrary {
    std::vector<SetupProfile> profiles;
    std::optional<SetupProfile> active;
};
SetupLibrary readSetups(const std::filesystem::path&);
SetupLibrary saveSetup(const std::filesystem::path&, SetupProfile profile, bool remove = false);
struct SetupDialog {
    bool open{};
    void restore();
    void render(bool english, bool busy);
    std::string remote(std::string_view request, TelescopePanel&);
private:
    SetupLibrary library;
    SetupProfile draft;
    std::filesystem::path file;
    std::string error;
    bool editing{};
    void commit(SetupProfile profile, bool remove = false);
};
}
