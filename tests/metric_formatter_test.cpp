#include "presentation/MetricFormatter.h"
#include "TestSupport.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <locale>
#include <string>
#include <string_view>

namespace resource_monitor {

struct MetricSampleTestAccess final {
    static MetricSample availableWithoutValue(MetricKey key, Unit unit)
    {
        return MetricSample(
            key,
            std::nullopt,
            unit,
            Availability::Available,
            "test",
            MetricSample::Timestamp{}
        );
    }
};

} // namespace resource_monitor

namespace {

using resource_monitor::Availability;
using resource_monitor::MetricKey;
using resource_monitor::MetricSample;
using resource_monitor::Unit;

MetricSample available(double value, Unit unit)
{
    MetricKey key = MetricKey::CpuPackageTemperature;
    if (unit == Unit::Ratio) {
        key = MetricKey::CpuUsage;
    } else if (unit == Unit::Bytes) {
        key = MetricKey::DiskUsedBytes;
    } else if (unit == Unit::BytesPerSecond) {
        key = MetricKey::DiskReadBytesPerSecond;
    }
    return MetricSample::available(key, value, unit, "test", MetricSample::Timestamp{});
}

MetricSample unavailable(Availability availability, Unit unit)
{
    MetricKey key = MetricKey::CpuPackageTemperature;
    if (unit == Unit::Ratio) {
        key = MetricKey::CpuUsage;
    } else if (unit == Unit::Bytes) {
        key = MetricKey::DiskUsedBytes;
    } else if (unit == Unit::BytesPerSecond) {
        key = MetricKey::DiskReadBytesPerSecond;
    }
    return MetricSample::unavailable(
        key,
        unit,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample sample(MetricKey key, double value, Unit unit)
{
    return MetricSample::available(key, value, unit, "test", MetricSample::Timestamp{});
}

MetricSample missing(MetricKey key, Unit unit, Availability availability)
{
    return MetricSample::unavailable(
        key,
        unit,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

void requireFormatted(
    const resource_monitor::FormattedMetric& actual,
    std::wstring_view value,
    std::wstring_view status,
    std::string_view message
)
{
    test::require(actual.valueText == value, message);
    test::require(actual.statusText == status, message);
}

void requireTemporary(const resource_monitor::FormattedMetric& actual)
{
    requireFormatted(
        actual,
        L"—",
        resource_monitor::MetricFormatter::availabilityText(
            Availability::TemporarilyUnavailable
        ),
        "malformed available telemetry must be temporarily unavailable"
    );
}

void testCapacityFormatting()
{
    using resource_monitor::MetricFormatter;

    const auto capacity = [](double used, double total) {
        return MetricFormatter::formatDiskCapacity(
            sample(MetricKey::DiskUsedBytes, used, Unit::Bytes),
            sample(MetricKey::DiskTotalBytes, total, Unit::Bytes)
        );
    };

    requireFormatted(capacity(0.0, 1023.0), L"0 / 1023 B", L"",
                     "capacity below one KiB must remain bytes");
    requireFormatted(capacity(512.0, 1024.0), L"0.5 / 1 KiB", L"",
                     "capacity must share the total-selected IEC unit");
    requireFormatted(capacity(1280.0, 1536.0), L"1.3 / 1.5 KiB", L"",
                     "capacity tenths must round halfway away from zero");
    requireFormatted(capacity(1.24 * 1024.0, 2.0 * 1024.0), L"1.2 / 2 KiB", L"",
                     "capacity below a halfway point must round down");
    requireFormatted(capacity(1.26 * 1024.0, 2.0 * 1024.0), L"1.3 / 2 KiB", L"",
                     "capacity above a halfway point must round up");

    struct Transition final {
        double bytes;
        std::wstring_view unit;
    };
    constexpr double kib = 1024.0;
    constexpr double mib = kib * 1024.0;
    constexpr double gib = mib * 1024.0;
    constexpr double tib = gib * 1024.0;
    constexpr double pib = tib * 1024.0;
    constexpr double eib = pib * 1024.0;
    constexpr std::array transitions{
        Transition{1.0, L"B"},
        Transition{kib, L"KiB"},
        Transition{mib, L"MiB"},
        Transition{gib, L"GiB"},
        Transition{tib, L"TiB"},
        Transition{pib, L"PiB"},
        Transition{eib, L"EiB"},
    };
    for (const auto& transition : transitions) {
        const std::wstring expected = L"1 / 1 " + std::wstring(transition.unit);
        requireFormatted(capacity(transition.bytes, transition.bytes), expected, L"",
                         "every inclusive IEC capacity transition must be stable");
    }
    for (std::size_t index = 1; index < transitions.size(); ++index) {
        const double below = std::nextafter(transitions[index].bytes, 0.0);
        const std::wstring expected = L"1024 / 1024 "
            + std::wstring(transitions[index - 1U].unit);
        requireFormatted(capacity(below, below), expected, L"",
                         "the value below each IEC threshold must keep the lower unit");
    }

    const double maximumBytes = static_cast<double>(
        (std::numeric_limits<std::uint64_t>::max)()
    );
    requireFormatted(capacity(maximumBytes, maximumBytes), L"16 / 16 EiB", L"",
                     "maximum uint64 byte input must not overflow formatting");
    requireFormatted(
        capacity(1023.9 * gib, 1023.9 * gib),
        L"1023.9 / 1023.9 GiB",
        L"",
        "the longest capacity string must remain available"
    );
}

void testGpuUsageFormatting()
{
    using resource_monitor::MetricFormatter;

    requireFormatted(
        MetricFormatter::formatGpuUsage(sample(MetricKey::GpuUsage, 0.0, Unit::Ratio)),
        L"0%", L"", "real zero GPU usage must remain available"
    );
    requireFormatted(
        MetricFormatter::formatGpuUsage(sample(MetricKey::GpuUsage, 0.625, Unit::Ratio)),
        L"63%", L"", "GPU usage must use existing whole-percent rounding"
    );
    requireFormatted(
        MetricFormatter::formatGpuUsage(sample(MetricKey::GpuUsage, 1.0, Unit::Ratio)),
        L"100%", L"", "full GPU usage must render as one hundred percent"
    );

    constexpr std::array unavailableStates{
        Availability::WarmingUp,
        Availability::NotSupported,
        Availability::NotPresent,
        Availability::PermissionDenied,
        Availability::TemporarilyUnavailable,
        Availability::TimedOut,
        Availability::Stale,
        Availability::SamplingStopped,
    };
    for (const Availability state : unavailableStates) {
        const std::wstring expectedStatus = state == Availability::NotPresent
            ? L"未检测到独立显卡"
            : MetricFormatter::availabilityText(state);
        requireFormatted(
            MetricFormatter::formatGpuUsage(missing(
                MetricKey::GpuUsage, Unit::Ratio, state)),
            L"—", expectedStatus,
            "GPU usage must preserve every explicit unavailable state"
        );
    }

    requireTemporary(MetricFormatter::formatGpuUsage(sample(
        MetricKey::CpuUsage, 0.5, Unit::Ratio)));
    requireTemporary(MetricFormatter::formatGpuUsage(sample(
        MetricKey::GpuUsage, 0.5, Unit::Bytes)));
    requireTemporary(MetricFormatter::formatGpuUsage(missing(
        MetricKey::CpuUsage, Unit::Ratio, Availability::NotPresent)));
    requireTemporary(MetricFormatter::formatGpuUsage(missing(
        MetricKey::GpuUsage, Unit::Bytes, Availability::NotPresent)));
    requireTemporary(MetricFormatter::formatGpuUsage(
        resource_monitor::MetricSampleTestAccess::availableWithoutValue(
            MetricKey::GpuUsage, Unit::Ratio)));
    for (const double malformed : {
             -0.0,
             -0.01,
             std::numeric_limits<double>::quiet_NaN(),
             std::numeric_limits<double>::infinity(),
             std::nextafter(1.0, std::numeric_limits<double>::infinity()),
         }) {
        requireTemporary(MetricFormatter::formatGpuUsage(sample(
            MetricKey::GpuUsage, malformed, Unit::Ratio)));
    }
}

void testGpuDedicatedMemoryFormatting()
{
    using resource_monitor::MetricFormatter;

    const auto capacity = [](double used, double total) {
        return MetricFormatter::formatGpuDedicatedMemory(
            sample(MetricKey::GpuDedicatedMemoryUsedBytes, used, Unit::Bytes),
            sample(MetricKey::GpuDedicatedMemoryTotalBytes, total, Unit::Bytes)
        );
    };

    requireFormatted(capacity(0.0, 1023.0), L"0 / 1023 B", L"",
                     "real zero dedicated usage must remain available");
    requireFormatted(capacity(512.0, 1024.0), L"0.5 / 1 KiB", L"",
                     "GPU capacity must share the total-selected IEC unit");
    requireFormatted(capacity(1280.0, 1536.0), L"1.3 / 1.5 KiB", L"",
                     "GPU capacity must reuse disk capacity grammar");

    struct Transition final {
        double bytes;
        std::wstring_view unit;
    };
    constexpr double kib = 1024.0;
    constexpr double mib = kib * 1024.0;
    constexpr double gib = mib * 1024.0;
    constexpr double tib = gib * 1024.0;
    constexpr double pib = tib * 1024.0;
    constexpr double eib = pib * 1024.0;
    constexpr std::array transitions{
        Transition{1.0, L"B"},
        Transition{kib, L"KiB"},
        Transition{mib, L"MiB"},
        Transition{gib, L"GiB"},
        Transition{tib, L"TiB"},
        Transition{pib, L"PiB"},
        Transition{eib, L"EiB"},
    };
    for (const auto& transition : transitions) {
        requireFormatted(
            capacity(transition.bytes, transition.bytes),
            L"1 / 1 " + std::wstring(transition.unit), L"",
            "GPU capacity must preserve every inclusive IEC transition"
        );
    }
    for (std::size_t index = 1; index < transitions.size(); ++index) {
        const double below = std::nextafter(transitions[index].bytes, 0.0);
        requireFormatted(
            capacity(below, below),
            L"1024 / 1024 " + std::wstring(transitions[index - 1U].unit), L"",
            "GPU capacity below an IEC threshold must retain the lower unit"
        );
    }

    const double maximumBytes = static_cast<double>(
        (std::numeric_limits<std::uint64_t>::max)()
    );
    requireFormatted(capacity(maximumBytes, maximumBytes), L"16 / 16 EiB", L"",
                     "maximum byte-domain GPU capacity must remain available");
    requireFormatted(capacity(1023.9 * gib, 1023.9 * gib),
                     L"1023.9 / 1023.9 GiB", L"",
                     "longest GPU capacity string must remain available");

    constexpr std::array unavailableStates{
        Availability::WarmingUp,
        Availability::NotSupported,
        Availability::NotPresent,
        Availability::PermissionDenied,
        Availability::TemporarilyUnavailable,
        Availability::TimedOut,
        Availability::Stale,
        Availability::SamplingStopped,
    };
    for (const Availability state : unavailableStates) {
        const std::wstring expectedStatus = state == Availability::NotPresent
            ? L"未检测到独立显卡"
            : MetricFormatter::availabilityText(state);
        requireFormatted(
            MetricFormatter::formatGpuDedicatedMemory(
                missing(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes, state),
                missing(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes, state)
            ),
            L"—", expectedStatus,
            "matching unavailable GPU capacity samples must preserve their state"
        );
    }

    const auto validUsed = sample(
        MetricKey::GpuDedicatedMemoryUsedBytes, 1.0, Unit::Bytes);
    const auto validTotal = sample(
        MetricKey::GpuDedicatedMemoryTotalBytes, 2.0, Unit::Bytes);
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        sample(MetricKey::DiskUsedBytes, 1.0, Unit::Bytes), validTotal));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        validUsed, sample(MetricKey::DiskTotalBytes, 2.0, Unit::Bytes)));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        missing(MetricKey::DiskUsedBytes, Unit::Bytes, Availability::NotPresent),
        missing(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                Availability::NotPresent)));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        missing(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Ratio,
                Availability::NotPresent),
        missing(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                Availability::NotPresent)));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        sample(MetricKey::GpuDedicatedMemoryUsedBytes, 1.0, Unit::Ratio), validTotal));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        validUsed,
        sample(MetricKey::GpuDedicatedMemoryTotalBytes, 2.0, Unit::Ratio)));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        validUsed,
        resource_monitor::MetricSampleTestAccess::availableWithoutValue(
            MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes)));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        missing(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                Availability::WarmingUp),
        missing(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                Availability::PermissionDenied)));
    requireTemporary(MetricFormatter::formatGpuDedicatedMemory(
        validUsed,
        missing(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                Availability::NotPresent)));
    requireTemporary(capacity(3.0, 2.0));
    requireTemporary(capacity(-0.0, 2.0));
    requireTemporary(capacity(-1.0, 2.0));
    requireTemporary(capacity(0.0, 0.0));
    requireTemporary(capacity(std::numeric_limits<double>::quiet_NaN(), 2.0));
    requireTemporary(capacity(0.0, std::numeric_limits<double>::infinity()));
    const double aboveMaximum = std::nextafter(
        maximumBytes, std::numeric_limits<double>::infinity());
    requireTemporary(capacity(aboveMaximum, aboveMaximum));
}

void testRateFormatting()
{
    using resource_monitor::MetricFormatter;
    constexpr double mib = 1024.0 * 1024.0;
    constexpr double gib = 1024.0 * 1024.0 * 1024.0;
    const auto rate = [](double value) {
        return MetricFormatter::formatByteRate(sample(
            MetricKey::DiskReadBytesPerSecond,
            value,
            Unit::BytesPerSecond
        ));
    };

    requireFormatted(rate(0.0), L"0 B/s", L"", "real idle rate must remain zero");
    requireFormatted(rate(1023.0), L"1023 B/s", L"", "sub-KiB rate must remain bytes");
    requireFormatted(rate(1024.0), L"1 KiB/s", L"", "KiB threshold must be inclusive");
    requireFormatted(rate(mib), L"1 MiB/s", L"", "MiB threshold must be inclusive");
    requireFormatted(rate(gib), L"1 GiB/s", L"", "GiB threshold must be inclusive");
    requireFormatted(rate(1536.0), L"1.5 KiB/s", L"", "scaled rate must keep tenths");
    requireFormatted(rate(1280.0), L"1.3 KiB/s", L"",
                     "rate tenths must round halfway away from zero");
    requireFormatted(rate(1.24 * 1024.0), L"1.2 KiB/s", L"",
                     "rate below a halfway point must round down");
    requireFormatted(rate(1.26 * 1024.0), L"1.3 KiB/s", L"",
                     "rate above a halfway point must round up");
    requireFormatted(rate(0.5), L"1 B/s", L"",
                     "unscaled byte rate must round halfway away from zero");
    requireFormatted(rate(1024.0 * gib), L"1024 GiB/s", L"",
                     "rates beyond GiB must keep the GiB grammar");
    requireFormatted(rate(9999.9 * gib), L"9999.9 GiB/s", L"",
                     "the longest available rate must fit the frozen ceiling");
    requireTemporary(rate(std::nextafter(
        9999.9 * gib,
        std::numeric_limits<double>::infinity()
    )));

    struct RateTransition final {
        double bytes;
        std::wstring_view lowerUnit;
    };
    constexpr std::array rateTransitions{
        RateTransition{1024.0, L"B/s"},
        RateTransition{mib, L"KiB/s"},
        RateTransition{gib, L"MiB/s"},
    };
    for (const auto& transition : rateTransitions) {
        requireFormatted(
            rate(std::nextafter(transition.bytes, 0.0)),
            L"1024 " + std::wstring(transition.lowerUnit),
            L"",
            "the value below each rate threshold must keep the lower unit"
        );
    }
}

void testMalformedByteTelemetry()
{
    using resource_monitor::MetricFormatter;
    const auto validUsed = sample(MetricKey::DiskUsedBytes, 1.0, Unit::Bytes);
    const auto validTotal = sample(MetricKey::DiskTotalBytes, 2.0, Unit::Bytes);

    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes, 3.0, Unit::Bytes), validTotal));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        validUsed, sample(MetricKey::DiskTotalBytes, 0.0, Unit::Bytes)));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes, -1.0, Unit::Bytes), validTotal));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes,
               std::numeric_limits<double>::quiet_NaN(), Unit::Bytes), validTotal));
    const double maximumBytes = static_cast<double>(
        (std::numeric_limits<std::uint64_t>::max)()
    );
    const double aboveMaximumBytes = std::nextafter(
        maximumBytes,
        std::numeric_limits<double>::infinity()
    );
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes, aboveMaximumBytes, Unit::Bytes),
        sample(MetricKey::DiskTotalBytes, aboveMaximumBytes, Unit::Bytes)));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes,
               (std::numeric_limits<double>::max)(), Unit::Bytes),
        sample(MetricKey::DiskTotalBytes,
               (std::numeric_limits<double>::max)(), Unit::Bytes)));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes, -0.0, Unit::Bytes), validTotal));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::MemoryUsage, 1.0, Unit::Bytes), validTotal));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        sample(MetricKey::DiskUsedBytes, 1.0, Unit::Ratio), validTotal));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        validUsed,
        missing(MetricKey::DiskTotalBytes, Unit::Bytes, Availability::NotPresent)));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        missing(MetricKey::DiskUsedBytes, Unit::Bytes, Availability::NotPresent),
        missing(MetricKey::DiskTotalBytes, Unit::Bytes, Availability::PermissionDenied)));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        missing(MetricKey::MemoryUsage, Unit::Bytes, Availability::NotPresent),
        missing(MetricKey::DiskTotalBytes, Unit::Bytes, Availability::NotPresent)));
    requireTemporary(MetricFormatter::formatDiskCapacity(
        missing(MetricKey::DiskUsedBytes, Unit::Ratio, Availability::NotPresent),
        missing(MetricKey::DiskTotalBytes, Unit::Bytes, Availability::NotPresent)));

    requireFormatted(
        MetricFormatter::formatDiskCapacity(
            missing(MetricKey::DiskUsedBytes, Unit::Bytes, Availability::NotPresent),
            missing(MetricKey::DiskTotalBytes, Unit::Bytes, Availability::NotPresent)
        ),
        L"—",
        MetricFormatter::availabilityText(Availability::NotPresent),
        "matching unavailable capacity samples must preserve their status"
    );

    const auto warmingRate = missing(
        MetricKey::NetworkReceiveBytesPerSecond,
        Unit::BytesPerSecond,
        Availability::WarmingUp
    );
    requireFormatted(
        MetricFormatter::formatByteRate(warmingRate),
        L"—",
        MetricFormatter::availabilityText(Availability::WarmingUp),
        "an unavailable rate must preserve its status"
    );
    requireFormatted(
        MetricFormatter::formatByteRate(missing(
            MetricKey::CpuUsage,
            Unit::Ratio,
            Availability::PermissionDenied
        )),
        L"—",
        MetricFormatter::availabilityText(Availability::PermissionDenied),
        "unavailable rate status must take precedence over malformed key and unit"
    );
    requireTemporary(MetricFormatter::formatByteRate(sample(
        MetricKey::CpuUsage, 1.0, Unit::BytesPerSecond)));
    requireTemporary(MetricFormatter::formatByteRate(sample(
        MetricKey::DiskReadBytesPerSecond, 1.0, Unit::Bytes)));
    requireTemporary(MetricFormatter::formatByteRate(sample(
        MetricKey::DiskReadBytesPerSecond, -1.0, Unit::BytesPerSecond)));
    requireTemporary(MetricFormatter::formatByteRate(sample(
        MetricKey::DiskReadBytesPerSecond, -0.0, Unit::BytesPerSecond)));
    requireTemporary(MetricFormatter::formatByteRate(sample(
        MetricKey::DiskReadBytesPerSecond,
        std::numeric_limits<double>::infinity(),
        Unit::BytesPerSecond)));
}

class CommaDecimalPoint final : public std::numpunct<wchar_t> {
protected:
    [[nodiscard]] wchar_t do_decimal_point() const override
    {
        return L',';
    }
};

void testFormattingIgnoresGlobalLocale()
{
    const std::locale original = std::locale();
    struct LocaleGuard final {
        explicit LocaleGuard(const std::locale& previous) : previous_(previous) {}
        ~LocaleGuard() { std::locale::global(previous_); }
        std::locale previous_;
    } guard(original);

    std::locale::global(std::locale(original, new CommaDecimalPoint));
    requireFormatted(
        resource_monitor::MetricFormatter::formatByteRate(sample(
            MetricKey::DiskReadBytesPerSecond,
            1536.0,
            Unit::BytesPerSecond
        )),
        L"1.5 KiB/s",
        L"",
        "byte formatting must use a locale-independent decimal point"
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
        AvailabilityCase{Availability::SamplingStopped, L"采样已停止"},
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

    testCapacityFormatting();
    testGpuUsageFormatting();
    testGpuDedicatedMemoryFormatting();
    testRateFormatting();
    testMalformedByteTelemetry();
    testFormattingIgnoresGlobalLocale();

    return EXIT_SUCCESS;
}
