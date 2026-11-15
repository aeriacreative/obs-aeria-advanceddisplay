#pragma once

#include "display-types.hpp"
#include <obs-data.h>
#include <string>

namespace AeriaDisplay {

class DisplaySerializer {
public:
    static obs_data_t* SaveToObsData(const DisplayConfig& config);
    static bool LoadFromObsData(DisplayConfig& config, obs_data_t* data);

    static std::string SaveToJsonString(const DisplayConfig& config);
    static bool LoadFromJsonString(DisplayConfig& config, const std::string& jsonStr);

    static bool ExportToFile(const DisplayConfig& config, const std::string& filePath);
    static bool ImportFromFile(DisplayConfig& config, const std::string& filePath);

    // Default configuration factory
    static DisplayConfig CreateDefaultConfig(uint32_t defaultWidth = 1920, uint32_t defaultHeight = 1080);
};

} // namespace AeriaDisplay
