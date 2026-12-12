#include "Manager/AppLaunch.h"
#include <fstream>

namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv)
{
    wchar_t path[32768]{};
    if (!GetModuleFileNameW(nullptr, path, ARRAYSIZE(path))) return 1;
    const fs::path self(path);
    if (self.filename() == L"personalAPO.exe")
    {
        if (self.parent_path() != fs::current_path()) return 2;
        const bool background = argc == 2 && !wcscmp(argv[1], L"--background");
        if (!background && argc != 1) return 3;
        std::ofstream(background ? "background.ok" : "foreground.ok") << "ok";
        return 0;
    }
    const auto dir = self.parent_path() / (L"launch test " + std::to_wstring(GetCurrentProcessId()) +
        L" " + std::to_wstring(GetTickCount64()));
    const auto root = dir / L"x64" / L"Release";
    const auto module = root / L"personalAPO.exe";
    const auto app = root / L"personalAPO-app";
    if (!fs::create_directory(dir) || !fs::create_directories(root)) return 4;
    if (manager::launchPackage(module, false).has_value()) return 5;
    fs::create_directory(app);
    fs::copy_file(self, app / L"personalAPO.exe");
    if (manager::launchPackage(module, false) != ERROR_FILE_NOT_FOUND) return 6;
    fs::copy_file(self, app / L"PersonalApoUI.exe");
    if (manager::launchPackage(app / L"personalAPO.exe", false).has_value()) return 7;
    for (const bool background : {false, true})
    {
        if (manager::launchPackage(module, background) != ERROR_SUCCESS) return 8;
        const auto marker = app / (background ? "background.ok" : "foreground.ok");
        for (int n = 0; n < 200 && !fs::exists(marker); ++n) Sleep(20);
        if (!fs::exists(marker)) return 9;
        fs::remove(marker);
    }
    std::error_code error;
    for (int n = 0; n < 100 && !fs::remove(app / L"personalAPO.exe", error); ++n) Sleep(20);
    if (error) return 10;
    fs::remove(app / L"PersonalApoUI.exe");
    fs::remove(app);
    fs::remove(root);
    fs::remove(root.parent_path());
    fs::remove(dir);
    return 0;
}
