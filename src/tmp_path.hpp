#pragma once
#include <filesystem>
#include <string>

// Returns the platform temp directory joined with filename.
// Linux: /tmp/<filename>
// Windows: %TEMP%/<filename>, or %HOME%/<filename> if TEMP/TMP are unset
//          (common in MSYS2 SSH sessions where GetTempPath() falls back to C:\Windows\).
inline std::string ipcall_tmp_path(const char* filename) {
    namespace fs = std::filesystem;
#ifdef _WIN32
    for (const char* var : {"TEMP", "TMP", "HOME"}) {
        const char* v = std::getenv(var);
        if (v && v[0]) return (fs::path(v) / filename).string();
    }
#endif
    return (fs::temp_directory_path() / filename).string();
}
