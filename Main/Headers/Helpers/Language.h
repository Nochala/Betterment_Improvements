#pragma once

#include <string>

namespace Main::Language
{
    const char* GetCurrentLocale();
    void LoadCatalog(const std::wstring& iniPath);
    const char* Translate(const char* key, const char* fallback);
}
