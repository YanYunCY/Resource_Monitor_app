#include "win32/WindowsGpuMetricProvider.h"

#include "domain/ByteTelemetryLimits.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>

namespace resource_monitor::win32 {
namespace {

constexpr std::uint32_t kInvalidData = 13u;
constexpr std::uint32_t kPdhInvalidData = 0xC0000BC6u;

NativeMetricStatus success() noexcept
{
    return {NativeMetricCategory::Success, 0u};
}

NativeMetricStatus temporary(std::uint32_t code = kPdhInvalidData) noexcept
{
    return {NativeMetricCategory::TemporaryFailure, code};
}

GpuMetricValue available(double value)
{
    return {success(), value};
}

GpuMetricValue unavailable(std::uint32_t code = kPdhInvalidData)
{
    return {temporary(code), std::nullopt};
}

std::optional<std::wstring_view> stripDuplicateSuffix(std::wstring_view name)
{
    const std::size_t hash = name.find(L'#');
    if (hash == std::wstring_view::npos) {
        return name;
    }
    if (hash + 1U == name.size()) {
        return std::nullopt;
    }
    for (std::size_t index = hash + 1U; index < name.size(); ++index) {
        if (name[index] < L'0' || name[index] > L'9') {
            return std::nullopt;
        }
    }
    return name.substr(0U, hash);
}

std::optional<std::uint32_t> parseDecimal(std::wstring_view token)
{
    if (token.empty()) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    for (const wchar_t character : token) {
        if (character < L'0' || character > L'9') {
            return std::nullopt;
        }
        const std::uint32_t digit = static_cast<std::uint32_t>(character - L'0');
        if (value > ((std::numeric_limits<std::uint32_t>::max)() - digit) / 10u) {
            return std::nullopt;
        }
        value = value * 10u + digit;
    }
    return value;
}

std::optional<std::uint32_t> parseHex(std::wstring_view token)
{
    if (token.size() < 3U || token.size() > 10U
        || token[0] != L'0' || (token[1] != L'x' && token[1] != L'X')) {
        return std::nullopt;
    }

    std::uint32_t value = 0;
    for (const wchar_t character : token.substr(2U)) {
        std::uint32_t digit = 0;
        if (character >= L'0' && character <= L'9') {
            digit = static_cast<std::uint32_t>(character - L'0');
        } else if (character >= L'a' && character <= L'f') {
            digit = static_cast<std::uint32_t>(character - L'a') + 10u;
        } else if (character >= L'A' && character <= L'F') {
            digit = static_cast<std::uint32_t>(character - L'A') + 10u;
        } else {
            return std::nullopt;
        }
        value = value * 16u + digit;
    }
    return value;
}

struct ParsedLuidToken final {
    GpuLuid luid;
    std::size_t afterLow = 0;
};

std::optional<ParsedLuidToken> parseLuidAt(
    std::wstring_view name,
    std::size_t luidStart
)
{
    constexpr std::wstring_view marker = L"luid_";
    if (name.substr(luidStart, marker.size()) != marker) {
        return std::nullopt;
    }
    const std::size_t highStart = luidStart + marker.size();
    const std::size_t highEnd = name.find(L'_', highStart);
    if (highEnd == std::wstring_view::npos) {
        return std::nullopt;
    }
    const std::size_t lowStart = highEnd + 1U;
    const std::size_t lowEnd = name.find(L'_', lowStart);
    const std::wstring_view lowToken = lowEnd == std::wstring_view::npos
        ? name.substr(lowStart)
        : name.substr(lowStart, lowEnd - lowStart);
    const auto high = parseHex(name.substr(highStart, highEnd - highStart));
    const auto low = parseHex(lowToken);
    if (!high || !low) {
        return std::nullopt;
    }
    return ParsedLuidToken{{*high, *low}, lowEnd};
}

std::optional<GpuLuid> extractLuid(std::wstring_view name)
{
    std::size_t start = name.find(L"luid_");
    while (start != std::wstring_view::npos) {
        if (start == 0U || name[start - 1U] == L'_') {
            if (const auto parsed = parseLuidAt(name, start)) {
                return parsed->luid;
            }
        }
        start = name.find(L"luid_", start + 1U);
    }
    return std::nullopt;
}

bool isValidCounterStatus(std::uint32_t status) noexcept
{
    return status == kGpuPdhCStatusValidData || status == kGpuPdhCStatusNewData;
}

} // namespace

std::optional<ParsedGpuEngineInstance> parseGpuEngineInstance(
    std::wstring_view instanceName
)
{
    const auto stripped = stripDuplicateSuffix(instanceName);
    if (!stripped || !stripped->starts_with(L"pid_")) {
        return std::nullopt;
    }
    const std::size_t luidMarker = stripped->find(L"_luid_");
    if (luidMarker == std::wstring_view::npos
        || !parseDecimal(stripped->substr(4U, luidMarker - 4U))) {
        return std::nullopt;
    }
    const auto luid = parseLuidAt(*stripped, luidMarker + 1U);
    if (!luid || luid->afterLow == std::wstring_view::npos) {
        return std::nullopt;
    }

    constexpr std::wstring_view physicalMarker = L"_phys_";
    if (stripped->substr(luid->afterLow, physicalMarker.size()) != physicalMarker) {
        return std::nullopt;
    }
    const std::size_t physicalStart = luid->afterLow + physicalMarker.size();
    constexpr std::wstring_view engineTypeMarker = L"_engtype_";
    const std::size_t engineTypePosition = stripped->find(
        engineTypeMarker,
        physicalStart
    );
    if (engineTypePosition == std::wstring_view::npos) {
        return std::nullopt;
    }

    std::wstring_view physicalToken = stripped->substr(
        physicalStart,
        engineTypePosition - physicalStart
    );
    constexpr std::wstring_view engineOrdinalMarker = L"_eng_";
    const std::size_t engineOrdinalPosition = physicalToken.find(engineOrdinalMarker);
    if (engineOrdinalPosition != std::wstring_view::npos) {
        const auto engineOrdinal = parseDecimal(physicalToken.substr(
            engineOrdinalPosition + engineOrdinalMarker.size()
        ));
        if (!engineOrdinal) {
            return std::nullopt;
        }
        physicalToken = physicalToken.substr(0U, engineOrdinalPosition);
    }
    const auto physicalAdapter = parseDecimal(physicalToken);
    if (!physicalAdapter) {
        return std::nullopt;
    }

    return ParsedGpuEngineInstance{
        luid->luid,
        *physicalAdapter,
        std::wstring(stripped->substr(engineTypePosition + engineTypeMarker.size()))
    };
}

std::optional<ParsedGpuAdapterMemoryInstance> parseGpuAdapterMemoryInstance(
    std::wstring_view instanceName
)
{
    const auto stripped = stripDuplicateSuffix(instanceName);
    if (!stripped || !stripped->starts_with(L"luid_")) {
        return std::nullopt;
    }
    const auto luid = parseLuidAt(*stripped, 0U);
    if (!luid || luid->afterLow == std::wstring_view::npos) {
        return std::nullopt;
    }
    constexpr std::wstring_view physicalMarker = L"_phys_";
    if (stripped->substr(luid->afterLow, physicalMarker.size()) != physicalMarker) {
        return std::nullopt;
    }
    const auto physicalAdapter = parseDecimal(stripped->substr(
        luid->afterLow + physicalMarker.size()
    ));
    if (!physicalAdapter) {
        return std::nullopt;
    }
    return ParsedGpuAdapterMemoryInstance{luid->luid, *physicalAdapter};
}

GpuMetricValue aggregateGpuUsage(
    const std::vector<GpuPdhArrayRow>& rows,
    GpuLuid selectedLuid
)
{
    using GroupKey = std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::wstring>;
    std::map<GroupKey, double> groupSums;

    for (const auto& row : rows) {
        const auto rowLuid = extractLuid(row.instanceName);
        if (!rowLuid || *rowLuid != selectedLuid) {
            continue;
        }
        const auto parsed = parseGpuEngineInstance(row.instanceName);
        if (!parsed
            || !isValidCounterStatus(row.counterStatus)
            || !std::isfinite(row.value)
            || row.value < 0.0
            || std::signbit(row.value)
            || row.value > 100.0) {
            return unavailable();
        }

        const GroupKey key{
            parsed->luid.highPart,
            parsed->luid.lowPart,
            parsed->physicalAdapter,
            parsed->engineType,
        };
        double& sum = groupSums[key];
        if (sum > (std::numeric_limits<double>::max)() - row.value) {
            return unavailable();
        }
        sum += row.value;
    }

    if (groupSums.empty()) {
        return unavailable();
    }
    double busiest = 0.0;
    for (const auto& [key, sum] : groupSums) {
        static_cast<void>(key);
        busiest = (std::max)(busiest, std::clamp(sum, 0.0, 100.0));
    }
    return available(busiest / 100.0);
}

GpuDedicatedMemoryAggregation aggregateGpuDedicatedMemory(
    const std::vector<GpuPdhArrayRow>& rows,
    GpuLuid selectedLuid,
    std::uint64_t totalBytes
)
{
    GpuDedicatedMemoryAggregation result{
        unavailable(),
        totalBytes == 0U
            ? unavailable(kInvalidData)
            : available(static_cast<double>(totalBytes)),
    };

    double usedBytes = 0.0;
    bool matched = false;
    for (const auto& row : rows) {
        const auto rowLuid = extractLuid(row.instanceName);
        if (!rowLuid || *rowLuid != selectedLuid) {
            continue;
        }
        matched = true;
        const auto parsed = parseGpuAdapterMemoryInstance(row.instanceName);
        if (!parsed
            || !isValidCounterStatus(row.counterStatus)
            || !std::isfinite(row.value)
            || row.value < 0.0
            || std::signbit(row.value)
            || row.value > kMaximumByteValue
            || usedBytes > kMaximumByteValue - row.value) {
            return result;
        }
        usedBytes += row.value;
    }

    if (!matched || totalBytes == 0U
        || usedBytes > static_cast<double>(totalBytes)) {
        return result;
    }
    result.usedBytes = available(usedBytes);
    return result;
}

} // namespace resource_monitor::win32
