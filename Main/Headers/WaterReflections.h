#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Main::WaterReflections
{
    enum class DetailShader : unsigned int
    {
        None = 0,
        Resolve = 1,
        HorizontalFilter = 2,
        VerticalFilter = 4,
        Combine = 8
    };

    DetailShader BuildDetailShader(const std::uint32_t* words, std::size_t sizeBytes,
        bool improveDetail, bool disableHeightField, bool extendCubemapFallback, std::vector<std::uint32_t>& replacement);
    void InitializeHighResolution(bool enabled);
    void InitializeDetailedCubemapTrees(bool enabled);
    void UpdateScreenSpaceReflections(bool disabled);
}
