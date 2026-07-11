#pragma once

namespace resource_monitor {

enum class PanelVisibility {
    Hidden,
    Visible
};

[[nodiscard]] constexpr bool usesForegroundSampling(PanelVisibility visibility) noexcept
{
    return visibility == PanelVisibility::Visible;
}

} // namespace resource_monitor
