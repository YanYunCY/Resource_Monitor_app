#include "presentation/MetricFormatter.h"
#include "TestSupport.h"

#include <array>
#include <cstdlib>
#include <string_view>

namespace {

using resource_monitor::Availability;
using resource_monitor::MetricKey;
using resource_monitor::MetricSample;
using resource_monitor::Unit;

MetricSample available(double value, Unit unit)
{
    const auto key = unit == Unit::Ratio
        ? MetricKey::CpuUsage
        : MetricKey::CpuPackageTemperature;
    return MetricSample::available(key, value, unit, "test", MetricSample::Timestamp{});
}

MetricSample unavailable(Availability availability, Unit unit)
{
    const auto key = unit == Unit::Ratio
        ? MetricKey::CpuUsage
        : MetricKey::CpuPackageTemperature;
    return MetricSample::unavailable(
        key,
        unit,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

} // namespace

int main()
{
    using resource_monitor::MetricFormatter;

    test::require(MetricFormatter::formatCpuUsage(available(0.0, Unit::Ratio)).valueText == L"0%",
                  "real zero must render as zero percent");
    test::require(MetricFormatter::formatCpuUsage(available(0.42, Unit::Ratio)).valueText == L"42%",
                  "ratio must render as percent");
    test::require(MetricFormatter::formatCpuUsage(available(1.0, Unit::Ratio)).valueText == L"100%",
                  "full ratio must render as one hundred percent");
    test::require(MetricFormatter::formatCpuUsage(available(0.42, Unit::Ratio)).statusText.empty(),
                  "available metrics must have no status text");

    const auto availableMemory = MetricSample::available(
        MetricKey::MemoryUsage,
        0.625,
        Unit::Ratio,
        "test",
        MetricSample::Timestamp{}
    );
    test::require(MetricFormatter::formatMemoryUsage(availableMemory).valueText == L"63%",
                  "memory ratio must render as percent");
    test::require(MetricFormatter::formatMemoryUsage(availableMemory).statusText.empty(),
                  "available memory must have no status text");
    const auto unavailableMemory = MetricSample::unavailable(
        MetricKey::MemoryUsage,
        Unit::Ratio,
        Availability::TemporarilyUnavailable,
        "test",
        MetricSample::Timestamp{}
    );
    test::require(MetricFormatter::formatMemoryUsage(unavailableMemory).valueText == L"—",
                  "unavailable memory must not fabricate zero");
    test::require(MetricFormatter::formatMemoryUsage(unavailableMemory).statusText
                      == L"暂时不可用",
                  "memory failure reason must be preserved");

    test::require(MetricFormatter::formatCpuTemperature(available(67.6, Unit::Celsius)).valueText
                      == L"68 °C",
                  "available temperature must render as an integer Celsius value");

    const auto unsupported = unavailable(Availability::NotSupported, Unit::Celsius);
    test::require(MetricFormatter::formatCpuTemperature(unsupported).valueText == L"—",
                  "unsupported temperature must render as unavailable");
    test::require(MetricFormatter::formatCpuTemperature(unsupported).statusText
                      == L"不支持",
                  "unavailable reason must be preserved");

    struct AvailabilityCase final {
        Availability availability;
        std::wstring_view expected;
    };

    constexpr std::array cases{
        AvailabilityCase{Availability::Available, L""},
        AvailabilityCase{Availability::WarmingUp, L"正在准备"},
        AvailabilityCase{Availability::NotSupported, L"不支持"},
        AvailabilityCase{Availability::NotPresent, L"未检测到"},
        AvailabilityCase{Availability::PermissionDenied, L"权限不足"},
        AvailabilityCase{Availability::TemporarilyUnavailable, L"暂时不可用"},
        AvailabilityCase{Availability::TimedOut, L"超时"},
        AvailabilityCase{Availability::Stale, L"数据已过期"},
    };

    for (const auto& availabilityCase : cases) {
        test::require(MetricFormatter::availabilityText(availabilityCase.availability)
                          == availabilityCase.expected,
                      "every availability value must have fixed status text");

        const auto formatted = MetricFormatter::formatCpuUsage(
            availabilityCase.availability == Availability::Available
                ? available(0.0, Unit::Ratio)
                : unavailable(availabilityCase.availability, Unit::Ratio)
        );
        test::require(formatted.valueText
                          == (availabilityCase.availability == Availability::Available
                                  ? L"0%"
                                  : L"—"),
                      "availability must distinguish real zero from unavailable");
        test::require(formatted.statusText == availabilityCase.expected,
                      "formatted status must match fixed availability text");
    }

    return EXIT_SUCCESS;
}
