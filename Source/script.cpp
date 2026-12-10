#include "script.h"
#include "main.h"
#include "GameplayFixes.h"
#include "Logger.h"
#include "../Headers/Version.h"
#include "../Main/Headers/CrashFixes.h"
#include "../Main/Headers/NotifStats.h"
#include "../Main/Headers/GeneralSettings.h"
#include "../Main/Headers/Helpers/Language.h"
#include <string>

void ScriptMain()
{
    Version::LogStartup();
    GameplayFixes::InitializeEarly();
    Logger::LogScriptEntry();
    if (Logger::IsDebugEnabled())
        Logger::Debug((std::string("Language: game locale=") + Main::Language::GetCurrentLocale()).c_str());
    GameplayFixes::Initialize();
    Main::GeneralSettings::VerifyLoadedGame();
    Logger::Log("[SUCCESS] ScriptMain: initialization complete.");

    bool firstUpdate = true;
    while (true)
    {
        GameplayFixes::Update();
        Main::NotifStats::Update();
        Main::CrashFixes::RecordCrashDiagnosticsHeartbeat();
        if (firstUpdate)
        {
            Logger::Log("[INFO] ScriptMain: first update complete.");
            firstUpdate = false;
        }
        WAIT(GameplayFixes::GetUpdateDelay());
    }
}
