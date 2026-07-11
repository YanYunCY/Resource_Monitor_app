#include "presentation/VisibilityPolicy.h"
#include "TestSupport.h"

#include <cstdlib>

int main()
{
    using resource_monitor::PanelVisibility;
    using resource_monitor::usesForegroundSampling;

    static_assert(usesForegroundSampling(PanelVisibility::Visible));
    static_assert(!usesForegroundSampling(PanelVisibility::Hidden));

    test::require(usesForegroundSampling(PanelVisibility::Visible),
                  "visible panel must use foreground sampling");
    test::require(!usesForegroundSampling(PanelVisibility::Hidden),
                  "hidden panel must use background sampling");

    return EXIT_SUCCESS;
}
