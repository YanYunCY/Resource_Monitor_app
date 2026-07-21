#include "win32/WindowsGpuMetricProvider.h"

#include "domain/ByteTelemetryLimits.h"

#include <windows.h>
#include <dxcore.h>
#include <dxgi1_2.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace resource_monitor::win32 {
namespace {

constexpr std::uint32_t kInvalidData = 13u;
constexpr std::uint32_t kDxcoreAdapterNotFound = 0x80070057u;
constexpr const char* kGpuUsageSource = "windows.pdh.gpu_engine";
constexpr const char* kGpuMemorySource = "windows.pdh.gpu_adapter_memory";
constexpr const char* kGpuTotalSource = "windows.dxgi";

NativeMetricStatus success() noexcept
{
    return {NativeMetricCategory::Success, 0u};
}

NativeMetricStatus temporary(std::uint32_t code = kGpuPdhInvalidData) noexcept
{
    return {NativeMetricCategory::TemporaryFailure, code};
}

NativeMetricStatus pdhStatus(std::uint32_t code) noexcept
{
    if (code == ERROR_SUCCESS) {
        return success();
    }
    if (code == ERROR_ACCESS_DENIED || code == PDH_ACCESS_DENIED) {
        return {NativeMetricCategory::PermissionDenied, code};
    }
    if (code == PDH_CSTATUS_NO_OBJECT || code == PDH_CSTATUS_NO_COUNTER) {
        return {NativeMetricCategory::NotSupported, code};
    }
    if (code == PDH_CSTATUS_NO_INSTANCE) {
        return {NativeMetricCategory::NotPresent, code};
    }
    return temporary(code);
}

NativeMetricStatus hresultStatus(HRESULT result) noexcept
{
    const auto code = static_cast<std::uint32_t>(result);
    if (SUCCEEDED(result)) {
        return success();
    }
    if (result == E_ACCESSDENIED) {
        return {NativeMetricCategory::PermissionDenied, code};
    }
    return {NativeMetricCategory::TemporaryFailure, code};
}

Availability availabilityFor(NativeMetricCategory category) noexcept
{
    switch (category) {
    case NativeMetricCategory::Success:
        return Availability::Available;
    case NativeMetricCategory::WarmingUp:
        return Availability::WarmingUp;
    case NativeMetricCategory::NotPresent:
        return Availability::NotPresent;
    case NativeMetricCategory::NotSupported:
        return Availability::NotSupported;
    case NativeMetricCategory::PermissionDenied:
        return Availability::PermissionDenied;
    case NativeMetricCategory::TemporaryFailure:
        return Availability::TemporarilyUnavailable;
    }
    return Availability::TemporarilyUnavailable;
}

NativeMetricStatus normalizedArrayFailure(NativeMetricStatus status) noexcept
{
    if (status.category == NativeMetricCategory::PermissionDenied
        || status.category == NativeMetricCategory::NotSupported
        || status.category == NativeMetricCategory::NotPresent) {
        return status;
    }
    return temporary();
}

PDH_HQUERY nativeQuery(GpuPdhQueryHandle query) noexcept
{
    return reinterpret_cast<PDH_HQUERY>(static_cast<std::uintptr_t>(query));
}

PDH_HCOUNTER nativeCounter(GpuPdhCounterHandle counter) noexcept
{
    return reinterpret_cast<PDH_HCOUNTER>(static_cast<std::uintptr_t>(counter));
}

class NativeGpuPdhFormattedArrayGateway final
    : public IGpuPdhFormattedArrayGateway {
public:
    NativeMetricStatus querySize(
        GpuPdhCounterHandle counter,
        std::uint32_t& bufferBytes,
        std::uint32_t& itemCount
    ) override
    {
        DWORD bytes = 0;
        DWORD items = 0;
        const PDH_STATUS status = PdhGetFormattedCounterArrayW(
            nativeCounter(counter), PDH_FMT_DOUBLE, &bytes, &items, nullptr);
        bufferBytes = bytes;
        itemCount = items;
        return pdhStatus(static_cast<std::uint32_t>(status));
    }

    GpuPdhArrayResult fill(
        GpuPdhCounterHandle counter,
        std::uint32_t bufferBytes,
        std::uint32_t itemCount
    ) override
    {
        std::vector<std::byte> buffer(bufferBytes);
        DWORD bytes = bufferBytes;
        DWORD items = itemCount;
        auto* nativeItems = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(
            buffer.data());
        const PDH_STATUS status = PdhGetFormattedCounterArrayW(
            nativeCounter(counter), PDH_FMT_DOUBLE, &bytes, &items, nativeItems);
        const NativeMetricStatus mapped = pdhStatus(
            static_cast<std::uint32_t>(status));
        if (mapped.category != NativeMetricCategory::Success) {
            return {mapped, {}};
        }

        std::vector<GpuPdhArrayRow> rows;
        rows.reserve(items);
        for (DWORD index = 0; index < items; ++index) {
            if (nativeItems[index].szName == nullptr) {
                return {temporary(), {}};
            }
            rows.push_back({
                nativeItems[index].szName,
                nativeItems[index].FmtValue.CStatus,
                nativeItems[index].FmtValue.doubleValue,
            });
        }
        return {success(), std::move(rows)};
    }
};

GpuMetricValue available(double value)
{
    return {success(), value};
}

GpuMetricValue unavailable(std::uint32_t code = kGpuPdhInvalidData)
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

NativeMetricStatus reconcileGpuAdapterClassifications(
    std::vector<GpuAdapterInventoryRow>& adapters,
    const std::vector<GpuAdapterClassificationResult>& classifications
)
{
    if (adapters.size() != classifications.size()) {
        return temporary(kInvalidData);
    }

    for (std::size_t index = 0; index < adapters.size(); ++index) {
        auto& adapter = adapters[index];
        const auto& classification = classifications[index];
        if (adapter.software) {
            adapter.hardware = false;
            adapter.integrated = false;
            continue;
        }
        if (classification.status.category == NativeMetricCategory::Success) {
            adapter.hardware = classification.hardware;
            adapter.integrated = classification.integrated;
            continue;
        }
        if (classification.status.nativeCode != kDxcoreAdapterNotFound) {
            return classification.status;
        }

        std::optional<std::size_t> verifiedPeer;
        for (std::size_t peerIndex = 0; peerIndex < adapters.size(); ++peerIndex) {
            if (peerIndex != index
                && !adapters[peerIndex].software
                && adapters[peerIndex].pciIdentity == adapter.pciIdentity
                && classifications[peerIndex].status.category
                    == NativeMetricCategory::Success) {
                verifiedPeer = peerIndex;
                break;
            }
        }
        if (!verifiedPeer) {
            return classification.status;
        }
        adapter.hardware = classifications[*verifiedPeer].hardware;
        adapter.integrated = classifications[*verifiedPeer].integrated;
    }
    return success();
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

Win32GpuPdhApi::Win32GpuPdhApi()
    : Win32GpuPdhApi(std::make_unique<NativeGpuPdhFormattedArrayGateway>())
{
}

Win32GpuPdhApi::Win32GpuPdhApi(
    std::unique_ptr<IGpuPdhFormattedArrayGateway> formattedArrayGateway
)
    : formattedArrayGateway_(std::move(formattedArrayGateway))
{
    if (!formattedArrayGateway_) {
        throw std::invalid_argument("GPU PDH API requires an array gateway");
    }
}

NativeMetricStatus Win32GpuPdhApi::openQuery(GpuPdhQueryHandle& query)
{
    PDH_HQUERY opened = nullptr;
    const PDH_STATUS status = PdhOpenQueryW(nullptr, 0, &opened);
    if (status == ERROR_SUCCESS) {
        query = static_cast<GpuPdhQueryHandle>(
            reinterpret_cast<std::uintptr_t>(opened));
    }
    return pdhStatus(static_cast<std::uint32_t>(status));
}

NativeMetricStatus Win32GpuPdhApi::addEnglishCounter(
    GpuPdhQueryHandle query,
    std::wstring_view path,
    GpuPdhCounterHandle& counter
)
{
    const std::wstring terminatedPath(path);
    PDH_HCOUNTER added = nullptr;
    const PDH_STATUS status = PdhAddEnglishCounterW(
        nativeQuery(query), terminatedPath.c_str(), 0, &added);
    if (status == ERROR_SUCCESS) {
        counter = static_cast<GpuPdhCounterHandle>(
            reinterpret_cast<std::uintptr_t>(added));
    }
    return pdhStatus(static_cast<std::uint32_t>(status));
}

NativeMetricStatus Win32GpuPdhApi::collect(GpuPdhQueryHandle query)
{
    return pdhStatus(static_cast<std::uint32_t>(
        PdhCollectQueryData(nativeQuery(query))));
}

GpuPdhInstanceNameResult Win32GpuPdhApi::counterInstanceNames(
    GpuPdhCounterHandle counter
)
{
    DWORD bufferBytes = 0;
    DWORD itemCount = 0;
    PDH_STATUS status = PdhGetRawCounterArrayW(
        nativeCounter(counter), &bufferBytes, &itemCount, nullptr);
    if (static_cast<std::uint32_t>(status) != kGpuPdhMoreData
        || bufferBytes == 0u) {
        return {normalizedArrayFailure(
            pdhStatus(static_cast<std::uint32_t>(status))), {}};
    }

    std::vector<std::byte> buffer(bufferBytes);
    auto* items = reinterpret_cast<PDH_RAW_COUNTER_ITEM_W*>(buffer.data());
    status = PdhGetRawCounterArrayW(
        nativeCounter(counter), &bufferBytes, &itemCount, items);
    const NativeMetricStatus mapped = pdhStatus(static_cast<std::uint32_t>(status));
    if (mapped.category != NativeMetricCategory::Success) {
        return {normalizedArrayFailure(mapped), {}};
    }

    std::vector<std::wstring> names;
    names.reserve(itemCount);
    for (DWORD index = 0; index < itemCount; ++index) {
        if (items[index].szName == nullptr) {
            return {temporary(), {}};
        }
        names.emplace_back(items[index].szName);
    }
    return {success(), std::move(names)};
}

GpuPdhArrayResult Win32GpuPdhApi::formattedCounterArray(
    GpuPdhCounterHandle counter
)
{
    std::uint32_t bufferBytes = 0;
    std::uint32_t itemCount = 0;
    const NativeMetricStatus sizeStatus = formattedArrayGateway_->querySize(
        counter, bufferBytes, itemCount);
    if (sizeStatus.nativeCode != kGpuPdhMoreData
        || bufferBytes == 0u) {
        return {normalizedArrayFailure(sizeStatus), {}};
    }

    GpuPdhArrayResult result = formattedArrayGateway_->fill(
        counter, bufferBytes, itemCount);
    if (result.status.category != NativeMetricCategory::Success) {
        result.status = normalizedArrayFailure(result.status);
        result.rows.clear();
        return result;
    }
    if (result.rows.size() != itemCount) {
        return {temporary(), {}};
    }
    return result;
}

void Win32GpuPdhApi::closeQuery(GpuPdhQueryHandle query) noexcept
{
    if (query != 0u) {
        static_cast<void>(PdhCloseQuery(nativeQuery(query)));
    }
}

GpuAdapterInventoryResult Win32GpuAdapterGateway::enumerateAdapters()
{
    using Microsoft::WRL::ComPtr;

    ComPtr<IDXGIFactory1> dxgiFactory;
    HRESULT result = CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory));
    if (FAILED(result)) {
        return {hresultStatus(result), {}};
    }
    ComPtr<IDXCoreAdapterFactory> dxcoreFactory;
    result = DXCoreCreateAdapterFactory(IID_PPV_ARGS(&dxcoreFactory));
    if (FAILED(result)) {
        return {hresultStatus(result), {}};
    }

    std::vector<GpuAdapterInventoryRow> adapters;
    std::vector<GpuAdapterClassificationResult> classifications;
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> dxgiAdapter;
        result = dxgiFactory->EnumAdapters1(index, &dxgiAdapter);
        if (result == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(result)) {
            return {hresultStatus(result), {}};
        }

        DXGI_ADAPTER_DESC1 description{};
        result = dxgiAdapter->GetDesc1(&description);
        if (FAILED(result)) {
            return {hresultStatus(result), {}};
        }
        const bool software = (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u;
        GpuAdapterClassificationResult classification{success(), false, false};
        if (!software) {
            ComPtr<IDXCoreAdapter> dxcoreAdapter;
            result = dxcoreFactory->GetAdapterByLuid(
                description.AdapterLuid, IID_PPV_ARGS(&dxcoreAdapter));
            if (FAILED(result)) {
                classification.status = hresultStatus(result);
                if (static_cast<std::uint32_t>(result)
                    != kDxcoreAdapterNotFound) {
                    return {classification.status, {}};
                }
            } else {
                result = dxcoreAdapter->GetProperty(
                    DXCoreAdapterProperty::IsHardware,
                    &classification.hardware);
                if (FAILED(result)) {
                    return {hresultStatus(result), {}};
                }
                result = dxcoreAdapter->GetProperty(
                    DXCoreAdapterProperty::IsIntegrated,
                    &classification.integrated);
                if (FAILED(result)) {
                    return {hresultStatus(result), {}};
                }
            }
        }

        adapters.push_back({
            {
                static_cast<std::uint32_t>(description.AdapterLuid.HighPart),
                description.AdapterLuid.LowPart,
            },
            {
                description.VendorId,
                description.DeviceId,
                description.SubSysId,
                description.Revision,
            },
            false,
            false,
            software,
            static_cast<std::uint64_t>(description.DedicatedVideoMemory),
        });
        classifications.push_back(classification);
    }
    const NativeMetricStatus classificationStatus =
        reconcileGpuAdapterClassifications(adapters, classifications);
    if (classificationStatus.category != NativeMetricCategory::Success) {
        return {classificationStatus, {}};
    }
    return {success(), std::move(adapters)};
}

namespace {

struct SelectedGpu final {
    GpuLuid luid;
    GpuPciIdentity pci;
    std::uint64_t totalBytes = 0;
};

bool sameIdentity(const SelectedGpu& left, const SelectedGpu& right) noexcept
{
    return left.luid == right.luid && left.pci == right.pci;
}

auto luidOrder(GpuLuid luid) noexcept
{
    return std::tuple{luid.highPart, luid.lowPart};
}

auto pciOrder(const GpuPciIdentity& pci) noexcept
{
    return std::tuple{pci.vendorId, pci.deviceId, pci.subSystemId, pci.revision};
}

std::vector<GpuAdapterInventoryRow> structuralDgpus(
    const std::vector<GpuAdapterInventoryRow>& inventory
)
{
    std::vector<GpuAdapterInventoryRow> result;
    for (const auto& row : inventory) {
        if (row.hardware && !row.integrated && !row.software) {
            result.push_back(row);
        }
    }
    return result;
}

std::optional<SelectedGpu> selectPrimary(
    const std::vector<GpuAdapterInventoryRow>& candidates,
    const std::vector<GpuPdhArrayRow>& engineRows
)
{
    std::set<std::tuple<std::uint32_t, std::uint32_t>> observedLuids;
    for (const auto& row : engineRows) {
        if (const auto parsed = parseGpuEngineInstance(row.instanceName)) {
            observedLuids.insert(luidOrder(parsed->luid));
        }
    }

    std::optional<GpuAdapterInventoryRow> selected;
    const auto better = [](const GpuAdapterInventoryRow& left,
                           const GpuAdapterInventoryRow& right) {
        if (left.dedicatedMemoryBytes != right.dedicatedMemoryBytes) {
            return left.dedicatedMemoryBytes > right.dedicatedMemoryBytes;
        }
        if (left.pciIdentity != right.pciIdentity) {
            return pciOrder(left.pciIdentity) < pciOrder(right.pciIdentity);
        }
        return luidOrder(left.luid) < luidOrder(right.luid);
    };
    for (const auto& candidate : candidates) {
        if (!observedLuids.contains(luidOrder(candidate.luid))) {
            continue;
        }
        if (!selected || better(candidate, *selected)) {
            selected = candidate;
        }
    }
    if (!selected) {
        return std::nullopt;
    }
    return SelectedGpu{
        selected->luid, selected->pciIdentity, selected->dedicatedMemoryBytes};
}

std::optional<SelectedGpu> refreshSelected(
    const std::vector<GpuAdapterInventoryRow>& candidates,
    const SelectedGpu& identity
)
{
    for (const auto& candidate : candidates) {
        const SelectedGpu current{
            candidate.luid, candidate.pciIdentity, candidate.dedicatedMemoryBytes};
        if (sameIdentity(current, identity)) {
            return current;
        }
    }
    return std::nullopt;
}

NativeMetricStatus inventoryStatusFor(
    NativeMetricStatus status,
    const SelectedGpu& selected
) noexcept
{
    return selected.totalBytes == 0u ? temporary(kInvalidData) : status;
}

MetricSample unavailableSample(
    MetricKey key,
    Unit unit,
    NativeMetricStatus status,
    const char* source,
    Snapshot::Timestamp timestamp
)
{
    return MetricSample::unavailable(
        key, unit, availabilityFor(status.category), source, timestamp);
}

MetricSample valueSample(
    MetricKey key,
    Unit unit,
    const GpuMetricValue& value,
    const char* source,
    Snapshot::Timestamp timestamp
)
{
    if (value.status.category == NativeMetricCategory::Success && value.value) {
        return MetricSample::available(
            key, *value.value, unit, source, timestamp);
    }
    return unavailableSample(key, unit, value.status, source, timestamp);
}

class QueryGuard final {
public:
    QueryGuard(IGpuPdhApi& api, GpuPdhQueryHandle query) noexcept
        : api_(&api), query_(query)
    {
    }
    ~QueryGuard()
    {
        if (query_ != 0u) {
            api_->closeQuery(query_);
        }
    }
    void release() noexcept { query_ = 0u; }

private:
    IGpuPdhApi* api_;
    GpuPdhQueryHandle query_;
};

} // namespace

class WindowsGpuMetricProvider::Impl final {
public:
    Impl(
        std::unique_ptr<IGpuAdapterGateway> adapterGateway,
        std::unique_ptr<IGpuPdhApi> pdhApi
    )
        : adapterGateway_(std::move(adapterGateway)), pdhApi_(std::move(pdhApi))
    {
        if (!adapterGateway_ || !pdhApi_) {
            throw std::invalid_argument("GPU metric provider requires all gateways");
        }
    }

    ~Impl() { resetQuery(); }

    GpuMetricBatch collect(Snapshot::Timestamp timestamp)
    {
        auto inventory = adapterGateway_->enumerateAdapters();
        if (inventory.status.category != NativeMetricCategory::Success) {
            resetAll();
            return uniformBatch(inventory.status, inventory.status, timestamp);
        }
        auto candidates = structuralDgpus(inventory.adapters);
        if (candidates.empty()) {
            resetAll();
            const NativeMetricStatus absent{
                NativeMetricCategory::NotPresent, ERROR_SUCCESS};
            return uniformBatch(absent, absent, timestamp);
        }

        NativeMetricStatus setup = ensureQuery();
        if (setup.category != NativeMetricCategory::Success) {
            const auto current = selected_ ? refreshSelected(candidates, *selected_)
                                           : std::nullopt;
            if (current) {
                selected_ = current;
                return pdhFailureWithTotal(
                    inventoryStatusFor(inventory.status, *current),
                    setup, *current, timestamp);
            }
            selected_.reset();
            return uniformBatch(inventory.status, setup, timestamp);
        }

        const NativeMetricStatus collected = pdhApi_->collect(query_);
        if (collected.category != NativeMetricCategory::Success) {
            const auto current = selected_ ? refreshSelected(candidates, *selected_)
                                           : std::nullopt;
            resetQuery();
            if (!current) {
                selected_.reset();
                return uniformBatch(inventory.status, collected, timestamp);
            }
            selected_ = current;
            return pdhFailureWithTotal(
                inventoryStatusFor(inventory.status, *current),
                collected, *current, timestamp);
        }

        if (!hasBaseline_) {
            GpuPdhInstanceNameResult engineNames =
                pdhApi_->counterInstanceNames(engineCounter_);
            if (engineNames.status.category != NativeMetricCategory::Success) {
                resetQuery();
                const auto current = selected_
                    ? refreshSelected(candidates, *selected_)
                    : std::nullopt;
                if (!current) {
                    selected_.reset();
                    return uniformBatch(
                        inventory.status, engineNames.status, timestamp);
                }
                selected_ = current;
                return pdhFailureWithTotal(
                    inventoryStatusFor(inventory.status, *current),
                    engineNames.status, *current, timestamp);
            }

            std::vector<GpuPdhArrayRow> identityRows;
            identityRows.reserve(engineNames.names.size());
            for (auto& name : engineNames.names) {
                identityRows.push_back({std::move(name), 0u, 0.0});
            }
            auto primary = selectPrimary(candidates, identityRows);
            if (!primary) {
                resetAll();
                const NativeMetricStatus identityFailure = temporary(kInvalidData);
                return uniformBatch(identityFailure, identityFailure, timestamp);
            }

            selected_ = primary;
            hasBaseline_ = true;
            return warmingBatch(
                inventoryStatusFor(inventory.status, *primary), *primary, timestamp);
        }

        GpuPdhArrayResult engines = pdhApi_->formattedCounterArray(engineCounter_);
        if (engines.status.category != NativeMetricCategory::Success) {
            return engineArrayFailure(
                inventory.status, candidates, std::move(engines), timestamp);
        }

        auto primary = selectPrimary(candidates, engines.rows);
        if (!primary) {
            const bool malformedCurrent = selected_ && std::ranges::any_of(
                engines.rows, [&](const GpuPdhArrayRow& row) {
                    const auto luid = extractLuid(row.instanceName);
                    return luid && *luid == selected_->luid;
                });
            if (malformedCurrent) {
                return invalidEngineWithMemory(
                    inventory.status, candidates, timestamp);
            }
            resetAll();
            const NativeMetricStatus identityFailure = temporary(kInvalidData);
            return uniformBatch(identityFailure, identityFailure, timestamp);
        }

        if (!selected_) {
            resetAll();
            const NativeMetricStatus identityFailure = temporary(kInvalidData);
            return uniformBatch(identityFailure, identityFailure, timestamp);
        }
        if (!sameIdentity(*selected_, *primary)) {
            resetQuery();
            selected_ = primary;
            setup = ensureQuery();
            if (setup.category != NativeMetricCategory::Success) {
                return pdhFailureWithTotal(
                    inventoryStatusFor(inventory.status, *primary),
                    setup, *primary, timestamp);
            }
            const auto newBaseline = pdhApi_->collect(query_);
            if (newBaseline.category != NativeMetricCategory::Success) {
                resetQuery();
                return pdhFailureWithTotal(
                    inventoryStatusFor(inventory.status, *primary),
                    newBaseline, *primary, timestamp);
            }
            hasBaseline_ = true;
            return warmingBatch(
                inventoryStatusFor(inventory.status, *primary), *primary, timestamp);
        }

        selected_ = primary;
        const GpuMetricValue usage = aggregateGpuUsage(engines.rows, primary->luid);
        GpuPdhArrayResult memory = pdhApi_->formattedCounterArray(memoryCounter_);
        GpuDedicatedMemoryAggregation memoryValues{
            unavailable(),
            primary->totalBytes == 0u
                ? unavailable(kInvalidData)
                : available(static_cast<double>(primary->totalBytes)),
        };
        NativeMetricStatus memoryStatus = memory.status;
        if (memory.status.category == NativeMetricCategory::Success) {
            memoryValues = aggregateGpuDedicatedMemory(
                memory.rows,
                primary->luid,
                primary->totalBytes == 0u
                    ? (std::numeric_limits<std::uint64_t>::max)()
                    : primary->totalBytes);
            if (primary->totalBytes == 0u) {
                memoryValues.totalBytes = unavailable(kInvalidData);
            }
            memoryStatus = memoryValues.usedBytes.status;
        }

        const bool failed = usage.status.category != NativeMetricCategory::Success
            || memoryStatus.category != NativeMetricCategory::Success;
        GpuMetricBatch batch{
            valueSample(MetricKey::GpuUsage, Unit::Ratio, usage,
                        kGpuUsageSource, timestamp),
            valueSample(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                        memoryValues.usedBytes, kGpuMemorySource, timestamp),
            valueSample(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                        memoryValues.totalBytes, kGpuTotalSource, timestamp),
            inventoryStatusFor(inventory.status, *primary),
            usage.status,
            memoryStatus,
        };
        if (failed) {
            resetQuery();
        }
        return batch;
    }

private:
    NativeMetricStatus ensureQuery()
    {
        if (query_ != 0u) {
            return success();
        }
        GpuPdhQueryHandle query = 0;
        GpuPdhCounterHandle engine = 0;
        GpuPdhCounterHandle memory = 0;
        NativeMetricStatus status = pdhApi_->openQuery(query);
        if (status.category != NativeMetricCategory::Success || query == 0u) {
            return status.category == NativeMetricCategory::Success
                ? temporary() : status;
        }
        QueryGuard guard(*pdhApi_, query);
        status = pdhApi_->addEnglishCounter(
            query, L"\\GPU Engine(*)\\Utilization Percentage", engine);
        if (status.category == NativeMetricCategory::Success && engine == 0u) {
            status = temporary();
        }
        if (status.category == NativeMetricCategory::Success) {
            status = pdhApi_->addEnglishCounter(
                query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", memory);
            if (status.category == NativeMetricCategory::Success && memory == 0u) {
                status = temporary();
            }
        }
        if (status.category != NativeMetricCategory::Success) {
            return status;
        }
        query_ = query;
        engineCounter_ = engine;
        memoryCounter_ = memory;
        hasBaseline_ = false;
        guard.release();
        return success();
    }

    void resetQuery() noexcept
    {
        if (query_ != 0u) {
            pdhApi_->closeQuery(query_);
        }
        query_ = 0u;
        engineCounter_ = 0u;
        memoryCounter_ = 0u;
        hasBaseline_ = false;
    }

    void resetAll() noexcept
    {
        resetQuery();
        selected_.reset();
    }

    GpuMetricBatch uniformBatch(
        NativeMetricStatus inventoryStatus,
        NativeMetricStatus metricStatus,
        Snapshot::Timestamp timestamp
    ) const
    {
        return {
            unavailableSample(MetricKey::GpuUsage, Unit::Ratio, metricStatus,
                              kGpuUsageSource, timestamp),
            unavailableSample(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                              metricStatus, kGpuMemorySource, timestamp),
            unavailableSample(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                              metricStatus, kGpuTotalSource, timestamp),
            inventoryStatus,
            metricStatus,
            metricStatus,
        };
    }

    GpuMetricBatch warmingBatch(
        NativeMetricStatus inventoryStatus,
        const SelectedGpu& selected,
        Snapshot::Timestamp timestamp
    ) const
    {
        const NativeMetricStatus warming{NativeMetricCategory::WarmingUp, 0u};
        const GpuMetricValue total = selected.totalBytes == 0u
            ? unavailable(kInvalidData)
            : available(static_cast<double>(selected.totalBytes));
        return {
            unavailableSample(MetricKey::GpuUsage, Unit::Ratio, warming,
                              kGpuUsageSource, timestamp),
            unavailableSample(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                              warming, kGpuMemorySource, timestamp),
            valueSample(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes, total,
                        kGpuTotalSource, timestamp),
            inventoryStatus,
            warming,
            warming,
        };
    }

    GpuMetricBatch pdhFailureWithTotal(
        NativeMetricStatus inventoryStatus,
        NativeMetricStatus failure,
        const SelectedGpu& selected,
        Snapshot::Timestamp timestamp
    ) const
    {
        const GpuMetricValue total = selected.totalBytes == 0u
            ? unavailable(kInvalidData)
            : available(static_cast<double>(selected.totalBytes));
        return {
            unavailableSample(MetricKey::GpuUsage, Unit::Ratio, failure,
                              kGpuUsageSource, timestamp),
            unavailableSample(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                              failure, kGpuMemorySource, timestamp),
            valueSample(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes, total,
                        kGpuTotalSource, timestamp),
            inventoryStatus,
            failure,
            failure,
        };
    }

    GpuMetricBatch engineArrayFailure(
        NativeMetricStatus inventoryStatus,
        const std::vector<GpuAdapterInventoryRow>& candidates,
        GpuPdhArrayResult engines,
        Snapshot::Timestamp timestamp
    )
    {
        const auto current = selected_ ? refreshSelected(candidates, *selected_)
                                       : std::nullopt;
        if (!current || !hasBaseline_) {
            resetAll();
            return uniformBatch(inventoryStatus, engines.status, timestamp);
        }
        selected_ = current;
        GpuPdhArrayResult memory = pdhApi_->formattedCounterArray(memoryCounter_);
        GpuDedicatedMemoryAggregation values{
            unavailable(),
            current->totalBytes == 0u
                ? unavailable(kInvalidData)
                : available(static_cast<double>(current->totalBytes)),
        };
        NativeMetricStatus memoryStatus = memory.status;
        if (memory.status.category == NativeMetricCategory::Success) {
            values = aggregateGpuDedicatedMemory(
                memory.rows,
                current->luid,
                current->totalBytes == 0u
                    ? (std::numeric_limits<std::uint64_t>::max)()
                    : current->totalBytes);
            if (current->totalBytes == 0u) {
                values.totalBytes = unavailable(kInvalidData);
            }
            memoryStatus = values.usedBytes.status;
        }
        GpuMetricBatch batch{
            unavailableSample(MetricKey::GpuUsage, Unit::Ratio, engines.status,
                              kGpuUsageSource, timestamp),
            valueSample(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                        values.usedBytes, kGpuMemorySource, timestamp),
            valueSample(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                        values.totalBytes, kGpuTotalSource, timestamp),
            inventoryStatusFor(inventoryStatus, *current),
            engines.status,
            memoryStatus,
        };
        resetQuery();
        return batch;
    }

    GpuMetricBatch invalidEngineWithMemory(
        NativeMetricStatus inventoryStatus,
        const std::vector<GpuAdapterInventoryRow>& candidates,
        Snapshot::Timestamp timestamp
    )
    {
        GpuPdhArrayResult invalid{temporary(), {}};
        return engineArrayFailure(
            inventoryStatus, candidates, std::move(invalid), timestamp);
    }

    std::unique_ptr<IGpuAdapterGateway> adapterGateway_;
    std::unique_ptr<IGpuPdhApi> pdhApi_;
    GpuPdhQueryHandle query_ = 0;
    GpuPdhCounterHandle engineCounter_ = 0;
    GpuPdhCounterHandle memoryCounter_ = 0;
    std::optional<SelectedGpu> selected_;
    bool hasBaseline_ = false;
};

WindowsGpuMetricProvider::WindowsGpuMetricProvider()
    : WindowsGpuMetricProvider(
        std::make_unique<Win32GpuAdapterGateway>(),
        std::make_unique<Win32GpuPdhApi>())
{
}

WindowsGpuMetricProvider::WindowsGpuMetricProvider(
    std::unique_ptr<IGpuAdapterGateway> adapterGateway,
    std::unique_ptr<IGpuPdhApi> pdhApi
)
    : impl_(std::make_unique<Impl>(
        std::move(adapterGateway), std::move(pdhApi)))
{
}

WindowsGpuMetricProvider::~WindowsGpuMetricProvider() = default;

GpuMetricBatch WindowsGpuMetricProvider::collect(Snapshot::Timestamp timestamp)
{
    return impl_->collect(timestamp);
}

} // namespace resource_monitor::win32
