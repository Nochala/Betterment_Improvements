#include "../Headers/Engine.h"
#include "../../Headers/Logger.h"
#include "natives.h"

namespace Main::Engine
{
    void UpdatePopulationStreaming(bool enabled)
    {
        static bool applied = false;
        if (!enabled || applied)
            return;

        if (NETWORK::NETWORK_IS_IN_SESSION() || NETWORK::NETWORK_IS_GAME_IN_PROGRESS() ||
            !PLAYER::IS_PLAYER_PLAYING(PLAYER::PLAYER_ID()))
            return;

        const Ped playerPed = PLAYER::PLAYER_PED_ID();
        if (!playerPed || !ENTITY::DOES_ENTITY_EXIST(playerPed))
            return;

        constexpr float populationBudgetMultiplier = 1.10f;
        STREAMING::_0x2F9AC754FE179D58(populationBudgetMultiplier);
        applied = true;
        Logger::Log("[SUCCESS] ImprovePopulationStreaming: submitted the 1.10x native population budget request in Story Mode.");
    }
}
