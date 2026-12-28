#pragma once

#include <string_view>

namespace rex::gpu {
class GraphicsSettings;
}

namespace hp5 {
void SetFramerateSettings(const rex::gpu::GraphicsSettings& settings);
void SetFrameratePage(std::string_view page);
}
