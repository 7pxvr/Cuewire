#pragma once
#include <core/enums/enums.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Soundux
{
    namespace Objects
    {
        struct AudioDevice;

        struct Sound
        {
            std::uint32_t id;
            std::string name;
            std::string path;
            bool isFavorite = false;

            std::vector<int> hotkeys;
            std::uint64_t modifiedDate = 0;

            std::optional<int> localVolume;
            std::optional<int> remoteVolume;

            std::optional<std::uint64_t> startMs;
            std::optional<std::uint64_t> endMs;
            std::optional<float> loudnessDb;
            std::optional<std::uint64_t> durationMs;
        };

        struct Tab
        {
            std::uint32_t id; //* Equal to index
            std::string name;
            std::string path;

            std::vector<Sound> sounds;
            Enums::SortMode sortMode = Enums::SortMode::ModifiedDate_Descending;
        };
    } // namespace Objects
} // namespace Soundux