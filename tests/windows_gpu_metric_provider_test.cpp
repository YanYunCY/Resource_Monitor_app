#include "win32/WindowsGpuMetricProvider.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace resource_monitor;
using namespace resource_monitor::win32;

constexpr GpuLuid kSelected{0x89ABCDEFu, 0x01234567u};
constexpr GpuLuid kOther{0x00000001u, 0x76543210u};
constexpr GpuPciIdentity kSelectedPci{0x10DEu, 0x1234u, 0x5678u, 1u};
constexpr std::uint64_t kGiB = 1024u * 1024u * 1024u;

NativeMetricStatus native(
    NativeMetricCategory category = NativeMetricCategory::Success,
    std::uint32_t code = 0u
)
{
    return {category, code};
}

GpuPdhArrayRow engineRow(
    std::wstring name,
    double value,
    std::uint32_t status = kGpuPdhCStatusValidData
)
{
    return {std::move(name), status, value};
}

std::wstring engineName(
    std::uint32_t pid,
    GpuLuid luid,
    std::uint32_t physicalAdapter,
    std::wstring engineType,
    std::wstring suffix = L""
)
{
    wchar_t buffer[128]{};
    swprintf_s(
        buffer,
        L"pid_%u_luid_0x%08X_0x%08X_phys_%u_engtype_%ls%ls",
        pid,
        luid.highPart,
        luid.lowPart,
        physicalAdapter,
        engineType.c_str(),
        suffix.c_str()
    );
    return buffer;
}

std::wstring memoryName(
    GpuLuid luid,
    std::uint32_t physicalAdapter,
    std::wstring suffix = L""
)
{
    wchar_t buffer[96]{};
    swprintf_s(
        buffer,
        L"luid_0x%08X_0x%08X_phys_%u%ls",
        luid.highPart,
        luid.lowPart,
        physicalAdapter,
        suffix.c_str()
    );
    return buffer;
}

GpuAdapterInventoryRow adapter(
    GpuLuid luid,
    GpuPciIdentity pci = kSelectedPci,
    std::uint64_t dedicatedBytes = 8u * kGiB,
    bool hardware = true,
    bool integrated = false,
    bool software = false
)
{
    return {luid, pci, hardware, integrated, software, dedicatedBytes};
}

class ScriptedAdapterGateway final : public IGpuAdapterGateway {
public:
    explicit ScriptedAdapterGateway(std::vector<GpuAdapterInventoryResult> results)
        : results_(std::move(results))
    {
    }

    GpuAdapterInventoryResult enumerateAdapters() override
    {
        test::require(!results_.empty(), "adapter inventory script must not be empty");
        const auto& result = results_[(std::min)(next_, results_.size() - 1u)];
        ++next_;
        return result;
    }

private:
    std::vector<GpuAdapterInventoryResult> results_;
    std::size_t next_ = 0;
};

class ScriptedPdhApi final : public IGpuPdhApi {
public:
    NativeMetricStatus openStatus = native();
    std::vector<NativeMetricStatus> addStatuses{native(), native()};
    std::deque<NativeMetricStatus> collectStatuses;
    std::deque<GpuPdhInstanceNameResult> instanceNameResults;
    std::deque<GpuPdhArrayResult> engineArrays;
    std::deque<GpuPdhArrayResult> memoryArrays;
    bool formattedArraysUnavailableOnFirstCollect = false;
    std::size_t openCount = 0;
    std::size_t collectCount = 0;
    std::size_t closeCount = 0;
    std::vector<std::wstring> addedPaths;
    std::vector<GpuPdhCounterHandle> instanceNameCounters;
    std::vector<GpuPdhCounterHandle> arrayCounters;

    NativeMetricStatus openQuery(GpuPdhQueryHandle& query) override
    {
        ++openCount;
        if (openStatus.category == NativeMetricCategory::Success) {
            query = 100u + openCount;
        }
        return openStatus;
    }

    NativeMetricStatus addEnglishCounter(
        GpuPdhQueryHandle,
        std::wstring_view path,
        GpuPdhCounterHandle& counter
    ) override
    {
        addedPaths.emplace_back(path);
        const std::size_t index = addedPaths.size() - 1u;
        const auto status = addStatuses[(std::min)(index, addStatuses.size() - 1u)];
        if (status.category == NativeMetricCategory::Success) {
            counter = (index % 2u == 0u) ? 201u : 202u;
        }
        return status;
    }

    NativeMetricStatus collect(GpuPdhQueryHandle) override
    {
        ++collectCount;
        if (collectStatuses.empty()) {
            return native();
        }
        auto result = collectStatuses.front();
        collectStatuses.pop_front();
        return result;
    }

    GpuPdhInstanceNameResult counterInstanceNames(
        GpuPdhCounterHandle counter
    ) override
    {
        instanceNameCounters.push_back(counter);
        if (!instanceNameResults.empty()) {
            auto result = std::move(instanceNameResults.front());
            instanceNameResults.pop_front();
            return result;
        }
        test::require(!engineArrays.empty(),
                      "instance-name script must contain a result");
        auto array = std::move(engineArrays.front());
        engineArrays.pop_front();
        if (array.status.category != NativeMetricCategory::Success) {
            return {array.status, {}};
        }
        std::vector<std::wstring> names;
        names.reserve(array.rows.size());
        for (auto& row : array.rows) {
            names.push_back(std::move(row.instanceName));
        }
        return {array.status, std::move(names)};
    }

    GpuPdhArrayResult formattedCounterArray(GpuPdhCounterHandle counter) override
    {
        arrayCounters.push_back(counter);
        if (formattedArraysUnavailableOnFirstCollect && collectCount == 1u) {
            return {native(NativeMetricCategory::TemporaryFailure,
                           kGpuPdhInvalidData), {}};
        }
        auto& queue = counter == 201u ? engineArrays : memoryArrays;
        test::require(!queue.empty(), "formatted array script must contain a result");
        auto result = std::move(queue.front());
        queue.pop_front();
        return result;
    }

    void closeQuery(GpuPdhQueryHandle) noexcept override
    {
        ++closeCount;
    }
};

GpuPdhArrayResult arrayResult(std::vector<GpuPdhArrayRow> rows)
{
    return {native(), std::move(rows)};
}

std::unique_ptr<WindowsGpuMetricProvider> scriptedProvider(
    std::vector<GpuAdapterInventoryResult> inventories,
    std::unique_ptr<ScriptedPdhApi> pdh,
    ScriptedPdhApi*& view
)
{
    view = pdh.get();
    return std::make_unique<WindowsGpuMetricProvider>(
        std::make_unique<ScriptedAdapterGateway>(std::move(inventories)),
        std::move(pdh));
}

void requireBatchSample(
    const MetricSample& sample,
    MetricKey key,
    Unit unit,
    Availability availability,
    Snapshot::Timestamp timestamp,
    std::optional<double> value = std::nullopt
)
{
    test::require(sample.key() == key && sample.unit() == unit,
                  "GPU provider sample key and unit must remain stable");
    test::require(sample.availability() == availability,
                  key == MetricKey::GpuUsage
                      ? "GPU usage availability must match the state machine"
                      : (key == MetricKey::GpuDedicatedMemoryUsedBytes
                             ? "GPU used-memory availability must match the state machine"
                             : "GPU total-memory availability must match the state machine"));
    test::require(sample.timestamp() == timestamp,
                  "GPU provider must preserve the supplied timestamp");
    test::require(sample.value().has_value() == value.has_value(),
                  "GPU provider value presence must match availability");
    if (value) {
        test::require(*sample.value() == *value,
                      "GPU provider must publish the selected adapter value");
    }
}

void requireBatchState(
    const GpuMetricBatch& batch,
    Snapshot::Timestamp timestamp,
    Availability usage,
    Availability used,
    Availability total,
    std::optional<double> usageValue = std::nullopt,
    std::optional<double> usedValue = std::nullopt,
    std::optional<double> totalValue = std::nullopt
)
{
    requireBatchSample(batch.usage, MetricKey::GpuUsage, Unit::Ratio,
                       usage, timestamp, usageValue);
    requireBatchSample(batch.dedicatedMemoryUsed,
                       MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                       used, timestamp, usedValue);
    requireBatchSample(batch.dedicatedMemoryTotal,
                       MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                       total, timestamp, totalValue);
}

void primeAndRead(
    WindowsGpuMetricProvider& provider,
    ScriptedPdhApi& pdh,
    GpuLuid selected,
    double enginePercent,
    double usedBytes,
    std::uint64_t totalBytes,
    Snapshot::Timestamp timestamp
)
{
    pdh.engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, selected, 0u, L"3D"), enginePercent),
    }));
    const auto warming = provider.collect(timestamp);
    requireBatchState(warming, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt,
                      static_cast<double>(totalBytes));

    pdh.engineArrays.push_back(arrayResult({
        engineRow(engineName(2u, selected, 0u, L"3D"), enginePercent),
    }));
    pdh.memoryArrays.push_back(arrayResult({
        engineRow(memoryName(selected, 0u), usedBytes),
    }));
    const auto availableBatch = provider.collect(timestamp);
    requireBatchState(availableBatch, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      enginePercent / 100.0, usedBytes,
                      static_cast<double>(totalBytes));
}

void requireAvailable(const GpuMetricValue& result, double expected, const char* message)
{
    test::require(result.status.category == NativeMetricCategory::Success, message);
    test::require(result.value.has_value(), message);
    test::require(*result.value == expected, message);
}

void requireTemporary(const GpuMetricValue& result, const char* message)
{
    test::require(
        result.status.category == NativeMetricCategory::TemporaryFailure,
        message
    );
    test::require(!result.value.has_value(), message);
}

void testSdkFreeContractsCompile()
{
    static_assert(std::is_abstract_v<IGpuAdapterGateway>);
    static_assert(std::is_abstract_v<IGpuPdhApi>);
    static_assert(std::is_abstract_v<IGpuMetricProvider>);
    static_assert(std::is_default_constructible_v<WindowsGpuMetricProvider>);
    static_assert(std::is_same_v<decltype(GpuPciIdentity::vendorId), std::uint32_t>);
    static_assert(std::is_same_v<decltype(GpuAdapterInventoryRow::dedicatedMemoryBytes),
                                 std::uint64_t>);

    const GpuPciIdentity pci{0x10DEu, 0x1234u, 0x5678u, 1u};
    const GpuAdapterInventoryRow adapter{
        kSelected, pci, true, false, false, 8u * 1024u * 1024u * 1024u};
    test::require(adapter.luid == kSelected && adapter.hardware && !adapter.integrated
                      && !adapter.software,
                  "SDK-free adapter inventory values must retain classification");
}

void testDuplicatePciRowsInheritVerifiedDxcoreClassification()
{
    constexpr GpuLuid first{0u, 0x127EDu};
    constexpr GpuLuid pdhMatched{0u, 0x204F1u};
    constexpr GpuLuid third{0u, 0x1C248u};
    std::vector<GpuAdapterInventoryRow> rows{
        adapter(first),
        adapter(pdhMatched),
        adapter(third),
    };
    for (auto& row : rows) {
        row.hardware = false;
        row.integrated = false;
    }
    const NativeMetricStatus missingDxcore = native(
        NativeMetricCategory::TemporaryFailure, 0x80070057u);
    const auto status = reconcileGpuAdapterClassifications(rows, {
        {native(), true, false},
        {missingDxcore, false, false},
        {missingDxcore, false, false},
    });
    test::require(status.category == NativeMetricCategory::Success,
                  "duplicate PCI rows must survive missing per-LUID DXCore records");
    test::require(std::ranges::all_of(rows, [](const auto& row) {
                      return row.hardware && !row.integrated;
                  }),
                  "duplicate PCI rows must inherit only verified peer classification");

    rows[1].pciIdentity.deviceId += 1u;
    const auto noPeer = reconcileGpuAdapterClassifications(rows, {
        {native(), true, false},
        {missingDxcore, false, false},
        {missingDxcore, false, false},
    });
    test::require(noPeer.category == missingDxcore.category
                      && noPeer.nativeCode == missingDxcore.nativeCode,
                  "an unverified adapter without an exact PCI peer must still fail");
}

void testEngineInstanceParsing()
{
    struct ValidCase final {
        std::wstring name;
        GpuLuid luid;
        std::uint32_t physicalAdapter;
        std::wstring engineType;
    };
    const std::vector<ValidCase> validCases{
        {L"pid_1234_luid_0x89ABCDEF_0x01234567_phys_42_engtype_3D",
         kSelected, 42u, L"3D"},
        {L"pid_1_luid_0x00000000_0x0000000a_phys_0_engtype_VideoDecode",
         {0u, 10u}, 0u, L"VideoDecode"},
        {L"pid_2_luid_0x89ABCDEF_0x01234567_phys_7_engtype_",
         kSelected, 7u, L""},
        {L"pid_3_luid_0x89ABCDEF_0x01234567_phys_8_engtype_Copy#12",
         kSelected, 8u, L"Copy"},
        {L"pid_4_luid_0x89ABCDEF_0x01234567_phys_9_eng_77_engtype_3D",
         kSelected, 9u, L"3D"},
    };
    for (const auto& item : validCases) {
        const auto parsed = parseGpuEngineInstance(item.name);
        test::require(parsed.has_value(), "valid GPU Engine instance must parse");
        test::require(parsed->luid == item.luid
                          && parsed->physicalAdapter == item.physicalAdapter
                          && parsed->engineType == item.engineType,
                      "GPU Engine parsing must preserve LUID, phys, and engtype");
    }

    const auto engineOrdinal = parseGpuEngineInstance(
        L"pid_5_luid_0x89ABCDEF_0x01234567_phys_7_eng_99_engtype_3D");
    test::require(engineOrdinal && engineOrdinal->physicalAdapter == 7u,
                  "eng_N must never replace the decimal phys_N identity");

    const std::vector<std::wstring> malformed{
        L"pid_1_luid_89ABCDEF_0x01234567_phys_0_engtype_3D",
        L"pid_1_luid_0x89ABCDEF0_0x01234567_phys_0_engtype_3D",
        L"pid_1_luid_0x89ABCDEG_0x01234567_phys_0_engtype_3D",
        L"pid_1_luid_0x89ABCDEF_0x012345678_phys_0_engtype_3D",
        L"pid_1_luid_0x89ABCDEF_0x01234567_phys_-1_engtype_3D",
        L"pid_1_luid_0x89ABCDEF_0x01234567_phys_4294967296_engtype_3D",
        L"pid_4294967296_luid_0x89ABCDEF_0x01234567_phys_0_engtype_3D",
        L"pid_1_luid_0x89ABCDEF_0x01234567_phys_0",
        L"pid_1_luid_0x89ABCDEF_phys_0_engtype_3D",
        L"pid_1_luid_0x89ABCDEF_0x01234567_phys_0_engtype_3D#x",
        L"pid_1_luid_0x89ABCDEF_0x01234567_phys_0_engtype_3D#1_tail",
        L"luid_0x89ABCDEF_0x01234567_phys_0_engtype_3D",
    };
    for (const auto& name : malformed) {
        test::require(!parseGpuEngineInstance(name),
                      "malformed or overflow GPU Engine token must be rejected");
    }
}

void testMemoryInstanceParsing()
{
    const auto parsed = parseGpuAdapterMemoryInstance(
        L"luid_0x89ABCDEF_0x01234567_phys_17#3");
    test::require(parsed && parsed->luid == kSelected
                      && parsed->physicalAdapter == 17u,
                  "GPU memory instance must parse LUID, decimal phys, and #n");

    const std::vector<std::wstring> malformed{
        L"luid_0x89ABCDEF_0x01234567",
        L"luid_0x89ABCDEF_0x01234567_phys_",
        L"luid_0x89ABCDEF_0x01234567_phys_4294967296",
        L"luid_0x89ABCDEF_0x01234567_phys_0#bad",
        L"luid_0x89ABCDEF_0x012345678_phys_0",
    };
    for (const auto& name : malformed) {
        test::require(!parseGpuAdapterMemoryInstance(name),
                      "malformed GPU memory identity must be rejected");
    }
}

void testBusiestEngineAggregation()
{
    requireAvailable(
        aggregateGpuUsage({
            engineRow(engineName(1u, kSelected, 0u, L"3D"), 60.0),
            engineRow(engineName(2u, kSelected, 0u, L"3D", L"#1"), 50.0),
            engineRow(engineName(3u, kSelected, 1u, L"3D"), 80.0),
        }, kSelected),
        1.0,
        "same-engine processes must sum, clamp the group, then take the maximum"
    );
    requireAvailable(
        aggregateGpuUsage({
            engineRow(engineName(1u, kSelected, 0u, L"3D"), 40.0),
            engineRow(engineName(2u, kSelected, 1u, L"3D"), 50.0),
            engineRow(engineName(3u, kSelected, 1u, L"Copy"), 30.0),
            engineRow(engineName(4u, kOther, 1u, L"3D"), 100.0),
        }, kSelected),
        0.5,
        "physical engines, engine types, and LUIDs must never be summed together"
    );
    requireAvailable(
        aggregateGpuUsage({
            engineRow(engineName(1u, kSelected, 2u, L""), 25.0),
            engineRow(engineName(2u, kSelected, 2u, L"", L"#7"), 20.0),
            engineRow(engineName(3u, kSelected, 2u, L"3D"), 40.0),
        }, kSelected),
        0.45,
        "empty engtype must form its own group and terminal #n rows must participate"
    );
    requireAvailable(
        aggregateGpuUsage({engineRow(engineName(1u, kSelected, 0u, L"3D"), 0.0)},
                          kSelected),
        0.0,
        "a measured idle engine must remain real zero"
    );
    requireAvailable(
        aggregateGpuUsage({
            engineRow(engineName(1u, kSelected, 3u, L"3D"), 20.0,
                      kGpuPdhCStatusNewData),
            engineRow(engineName(2u, kOther, 0u, L"3D"),
                      std::numeric_limits<double>::infinity(), 99u),
            engineRow(L"not_a_gpu_instance", -1.0, 99u),
            engineRow(L"pid_1_luid_0x00000001_0x76543210_phys_bad_engtype_3D",
                      -1.0, 99u),
        }, kSelected),
        0.2,
        "unrelated LUIDs and structurally unparsable unrelated rows must not poison"
    );
}

void testInvalidSelectedEngineRowsAreRejected()
{
    const std::vector<GpuPdhArrayRow> invalidRows{
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 1.0, 99u),
        engineRow(engineName(1u, kSelected, 0u, L"3D"), -0.0),
        engineRow(engineName(1u, kSelected, 0u, L"3D"), -1.0),
        engineRow(engineName(1u, kSelected, 0u, L"3D"),
                  std::numeric_limits<double>::quiet_NaN()),
        engineRow(engineName(1u, kSelected, 0u, L"3D"),
                  std::numeric_limits<double>::infinity()),
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 100.01),
        engineRow(L"pid_1_luid_0x89ABCDEF_0x01234567_phys_bad_engtype_3D", 1.0),
    };
    for (const auto& invalid : invalidRows) {
        requireTemporary(
            aggregateGpuUsage({
                engineRow(engineName(2u, kSelected, 0u, L"3D"), 100.0),
                invalid,
            }, kSelected),
            "every matching item must be legal before group clamping"
        );
    }
    requireTemporary(aggregateGpuUsage({}, kSelected),
                     "missing selected-LUID engine data must be unavailable");
    requireTemporary(
        aggregateGpuUsage({engineRow(engineName(1u, kOther, 0u, L"3D"), 1.0)},
                          kSelected),
        "an unrelated engine must not count as a selected-LUID match"
    );
}

void testDedicatedUsageAggregation()
{
    constexpr std::uint64_t total = 1024u;
    auto memory = aggregateGpuDedicatedMemory({
        engineRow(memoryName(kSelected, 0u), 0.0),
        engineRow(memoryName(kOther, 0u), 900.0, 99u),
    }, kSelected, total);
    requireAvailable(memory.usedBytes, 0.0,
                     "real zero selected dedicated usage must remain available");
    requireAvailable(memory.totalBytes, static_cast<double>(total),
                     "valid DXGI total must remain independently available");

    memory = aggregateGpuDedicatedMemory({
        engineRow(memoryName(kSelected, 0u), 256.0),
        engineRow(memoryName(kSelected, 1u, L"#2"), 128.0,
                  kGpuPdhCStatusNewData),
        engineRow(L"garbage", -1.0, 99u),
    }, kSelected, total);
    requireAvailable(memory.usedBytes, 384.0,
                     "matching dedicated usage instances must sum with #n participation");
    requireAvailable(memory.totalBytes, static_cast<double>(total),
                     "successful used aggregation must retain total");
}

void testInvalidDedicatedUsageKeepsTotal()
{
    constexpr std::uint64_t total = 1024u;
    const std::vector<std::vector<GpuPdhArrayRow>> invalidCases{
        {},
        {engineRow(memoryName(kOther, 0u), 1.0)},
        {engineRow(memoryName(kSelected, 0u), 1.0, 99u)},
        {engineRow(L"luid_0x89ABCDEF_0x01234567_phys_bad", 1.0)},
        {engineRow(memoryName(kSelected, 0u), -0.0)},
        {engineRow(memoryName(kSelected, 0u), -1.0)},
        {engineRow(memoryName(kSelected, 0u),
                   std::numeric_limits<double>::quiet_NaN())},
        {engineRow(memoryName(kSelected, 0u),
                   std::numeric_limits<double>::infinity())},
        {engineRow(memoryName(kSelected, 0u), 1025.0)},
        {
            engineRow(memoryName(kSelected, 0u), 700.0),
            engineRow(memoryName(kSelected, 1u), 400.0),
        },
        {
            engineRow(memoryName(kSelected, 0u),
                      (std::numeric_limits<double>::max)()),
            engineRow(memoryName(kSelected, 1u),
                      (std::numeric_limits<double>::max)()),
        },
    };
    for (const auto& rows : invalidCases) {
        const auto memory = aggregateGpuDedicatedMemory(rows, kSelected, total);
        requireTemporary(memory.usedBytes,
                         "invalid or missing selected dedicated usage must fail");
        requireAvailable(memory.totalBytes, static_cast<double>(total),
                         "used failure must never change a valid DXGI total");
    }
}

void testInventoryFilteringSelectionAndNoDgpu()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(3);
    auto noDgpuPdh = std::make_unique<ScriptedPdhApi>();
    auto* noDgpuView = noDgpuPdh.get();
    WindowsGpuMetricProvider noDgpu(
        std::make_unique<ScriptedAdapterGateway>(
            std::vector<GpuAdapterInventoryResult>{{native(), {
                adapter({0u, 1u}, kSelectedPci, 16u * kGiB, false, false, false),
                adapter({0u, 2u}, kSelectedPci, 16u * kGiB, true, false, true),
                adapter({0u, 3u}, kSelectedPci, 16u * kGiB, true, true, false),
            }}}),
        std::move(noDgpuPdh));
    const auto absent = noDgpu.collect(timestamp);
    requireBatchState(absent, timestamp, Availability::NotPresent,
                      Availability::NotPresent, Availability::NotPresent);
    test::require(noDgpuView->openCount == 0u,
                  "structural no-dGPU inventory must not open a PDH query");

    const GpuLuid small{0u, 10u};
    const GpuLuid large{0u, 20u};
    const GpuLuid tieOther{0u, 30u};
    const GpuPciIdentity laterPci{0x10DEu, 0x9999u, 1u, 1u};
    const GpuPciIdentity earlierPci{0x1002u, 0x1111u, 1u, 1u};
    auto pdh = std::make_unique<ScriptedPdhApi>();
    auto* view = pdh.get();
    const std::vector<GpuPdhArrayRow> engines{
        engineRow(engineName(1u, small, 0u, L"3D"), 11.0),
        engineRow(engineName(2u, large, 0u, L"3D"), 22.0),
        engineRow(engineName(3u, tieOther, 0u, L"3D"), 33.0),
    };
    pdh->engineArrays.push_back(arrayResult(engines));
    pdh->engineArrays.push_back(arrayResult(engines));
    pdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(small, 0u), 101.0),
        engineRow(memoryName(large, 0u), 202.0),
        engineRow(memoryName(tieOther, 0u), 303.0),
    }));
    WindowsGpuMetricProvider selected(
        std::make_unique<ScriptedAdapterGateway>(
            std::vector<GpuAdapterInventoryResult>{{native(), {
                adapter({0u, 40u}, kSelectedPci, 64u * kGiB, false, false, false),
                adapter({0u, 41u}, kSelectedPci, 64u * kGiB, true, false, true),
                adapter({0u, 42u}, kSelectedPci, 64u * kGiB, true, true, false),
                adapter(small, kSelectedPci, 4u * kGiB),
                adapter(large, laterPci, 12u * kGiB),
                adapter(tieOther, earlierPci, 12u * kGiB),
            }}}),
        std::move(pdh));
    const auto warming = selected.collect(timestamp);
    requireBatchState(warming, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt, static_cast<double>(12u * kGiB));
    const auto availableBatch = selected.collect(timestamp);
    requireBatchState(availableBatch, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.33, 303.0, static_cast<double>(12u * kGiB));
    test::require(view->openCount == 1u && view->addedPaths.size() == 2u,
                  "one persistent query must serve the selected physical dGPU");
}

void testDuplicatePciRowsPreferPdhMatchedLuidDeterministically()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(4);
    const GpuLuid logicalA{0u, 100u};
    const GpuLuid observed{0u, 200u};
    const GpuLuid logicalC{0u, 300u};
    const std::vector<GpuAdapterInventoryRow> rows{
        adapter(logicalA, kSelectedPci, 12u * kGiB),
        adapter(observed, kSelectedPci, 8u * kGiB),
        adapter(logicalC, kSelectedPci, 16u * kGiB),
    };
    for (const auto order : {std::vector<std::size_t>{0u, 1u, 2u},
                             std::vector<std::size_t>{2u, 0u, 1u},
                             std::vector<std::size_t>{1u, 2u, 0u}}) {
        std::vector<GpuAdapterInventoryRow> inventory;
        for (const auto index : order) {
            inventory.push_back(rows[index]);
        }
        auto pdh = std::make_unique<ScriptedPdhApi>();
        auto* view = pdh.get();
        primeAndRead(*scriptedProvider({{native(), inventory}}, std::move(pdh), view),
                     *view, observed, 37.0, 4096.0, 8u * kGiB, timestamp);
    }

    const GpuLuid matchHighMemory{1u, 10u};
    const GpuLuid matchLowLuid{0u, 20u};
    auto pdh = std::make_unique<ScriptedPdhApi>();
    auto* view = pdh.get();
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, matchHighMemory, 0u, L"3D"), 80.0),
        engineRow(engineName(2u, matchLowLuid, 0u, L"3D"), 25.0),
    }));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(3u, matchHighMemory, 0u, L"3D"), 80.0),
        engineRow(engineName(4u, matchLowLuid, 0u, L"3D"), 25.0),
    }));
    pdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(matchHighMemory, 0u), 800.0),
        engineRow(memoryName(matchLowLuid, 0u), 250.0),
    }));
    auto provider = scriptedProvider({{native(), {
        adapter(matchLowLuid, kSelectedPci, 8u * kGiB),
        adapter(matchHighMemory, kSelectedPci, 12u * kGiB),
    }}}, std::move(pdh), view);
    (void)provider->collect(timestamp);
    const auto batch = provider->collect(timestamp);
    requireBatchState(batch, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.8, 800.0, static_cast<double>(12u * kGiB));

    auto tiedPdh = std::make_unique<ScriptedPdhApi>();
    auto* tiedView = tiedPdh.get();
    tiedPdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, matchHighMemory, 0u, L"3D"), 80.0),
        engineRow(engineName(2u, matchLowLuid, 0u, L"3D"), 25.0),
    }));
    tiedPdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(3u, matchHighMemory, 0u, L"3D"), 80.0),
        engineRow(engineName(4u, matchLowLuid, 0u, L"3D"), 25.0),
    }));
    tiedPdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(matchHighMemory, 0u), 800.0),
        engineRow(memoryName(matchLowLuid, 0u), 250.0),
    }));
    auto tiedProvider = scriptedProvider({{native(), {
        adapter(matchHighMemory, kSelectedPci, 12u * kGiB),
        adapter(matchLowLuid, kSelectedPci, 12u * kGiB),
    }}}, std::move(tiedPdh), tiedView);
    (void)tiedProvider->collect(timestamp);
    const auto tied = tiedProvider->collect(timestamp);
    requireBatchState(tied, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.25, 250.0, static_cast<double>(12u * kGiB));
}

class ScriptedFormattedArrayGateway final : public IGpuPdhFormattedArrayGateway {
public:
    NativeMetricStatus sizeStatus = native(NativeMetricCategory::TemporaryFailure,
                                           kGpuPdhMoreData);
    GpuPdhArrayResult fillResult{native(), {}};
    std::uint32_t requiredBytes = 256u;
    std::uint32_t requiredItems = 2u;
    std::size_t sizeCalls = 0;
    std::size_t fillCalls = 0;
    std::uint32_t observedBytes = 0;
    std::uint32_t observedItems = 0;

    NativeMetricStatus querySize(
        GpuPdhCounterHandle,
        std::uint32_t& bytes,
        std::uint32_t& items
    ) override
    {
        ++sizeCalls;
        bytes = requiredBytes;
        items = requiredItems;
        return sizeStatus;
    }

    GpuPdhArrayResult fill(
        GpuPdhCounterHandle,
        std::uint32_t bytes,
        std::uint32_t items
    ) override
    {
        ++fillCalls;
        observedBytes = bytes;
        observedItems = items;
        return fillResult;
    }
};

void testFormattedArrayTwoCallNegotiation()
{
    auto gateway = std::make_unique<ScriptedFormattedArrayGateway>();
    auto* view = gateway.get();
    gateway->requiredBytes = 777u;
    gateway->requiredItems = 1u;
    gateway->fillResult = arrayResult({engineRow(L"instance", 5.0)});
    Win32GpuPdhApi api(std::move(gateway));
    const auto result = api.formattedCounterArray(99u);
    test::require(result.status.category == NativeMetricCategory::Success
                      && result.rows.size() == 1u,
                  "PDH array normal MORE_DATA negotiation must succeed");
    test::require(view->sizeCalls == 1u && view->fillCalls == 1u
                      && view->observedBytes == 777u && view->observedItems == 1u,
                  "formatted arrays must use the exact negotiated buffer and item counts");

    const auto runInvalid = [](NativeMetricStatus sizeStatus,
                               std::uint32_t bytes,
                               std::uint32_t items,
                               GpuPdhArrayResult fill,
                               bool expectFill) {
        auto scripted = std::make_unique<ScriptedFormattedArrayGateway>();
        auto* scriptedView = scripted.get();
        scripted->sizeStatus = sizeStatus;
        scripted->requiredBytes = bytes;
        scripted->requiredItems = items;
        scripted->fillResult = std::move(fill);
        Win32GpuPdhApi scriptedApi(std::move(scripted));
        const auto actual = scriptedApi.formattedCounterArray(1u);
        test::require(actual.status.category == NativeMetricCategory::TemporaryFailure
                          && actual.status.nativeCode == kGpuPdhInvalidData,
                      "malformed PDH array negotiation must use deterministic invalid-data diagnostics");
        test::require(scriptedView->fillCalls == (expectFill ? 1u : 0u),
                      "PDH fill call count must follow valid size negotiation only");
    };
    runInvalid(native(), 100u, 1u, arrayResult({}), false);
    runInvalid(native(NativeMetricCategory::TemporaryFailure, kGpuPdhMoreData),
               0u, 1u, arrayResult({}), false);
    runInvalid(native(NativeMetricCategory::TemporaryFailure, kGpuPdhMoreData),
               100u, 2u, arrayResult({engineRow(L"only_one", 1.0)}), true);
    runInvalid(native(NativeMetricCategory::TemporaryFailure, kGpuPdhMoreData),
               100u, 1u,
               {native(NativeMetricCategory::TemporaryFailure, 0xDEADu), {}}, true);

    auto emptyGateway = std::make_unique<ScriptedFormattedArrayGateway>();
    emptyGateway->requiredItems = 0u;
    emptyGateway->fillResult = arrayResult({});
    Win32GpuPdhApi emptyApi(std::move(emptyGateway));
    const auto empty = emptyApi.formattedCounterArray(1u);
    test::require(empty.status.category == NativeMetricCategory::Success
                      && empty.rows.empty(),
                  "a consistently empty current array must remain an empty success result");
}

void testPersistentQuerySetupWarmingAndRealZero()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(5);
    auto pdh = std::make_unique<ScriptedPdhApi>();
    auto* view = pdh.get();
    auto provider = scriptedProvider({{native(), {adapter(kSelected)}}},
                                     std::move(pdh), view);
    primeAndRead(*provider, *view, kSelected, 0.0, 0.0, 8u * kGiB, timestamp);
    test::require(view->openCount == 1u && view->collectCount == 2u
                      && view->closeCount == 0u,
                  "same-primary collection must retain one persistent query");
    test::require(view->addedPaths == std::vector<std::wstring>{
                      L"\\GPU Engine(*)\\Utilization Percentage",
                      L"\\GPU Adapter Memory(*)\\Dedicated Usage"},
                  "query setup must add both exact English wildcard counters once");
    test::require(view->instanceNameCounters
                      == std::vector<GpuPdhCounterHandle>{201u}
                      && view->arrayCounters
                      == std::vector<GpuPdhCounterHandle>{201u, 202u},
                  "first collection must inspect raw names without reading formatted values");

    for (std::size_t failingAdd = 0; failingAdd < 2u; ++failingAdd) {
        auto failedPdh = std::make_unique<ScriptedPdhApi>();
        auto* failedView = failedPdh.get();
        failedPdh->addStatuses = {native(), native()};
        failedPdh->addStatuses[failingAdd] = native(
            NativeMetricCategory::PermissionDenied, 5u);
        auto failedProvider = scriptedProvider(
            {{native(), {adapter(kSelected)}}}, std::move(failedPdh), failedView);
        const auto failure = failedProvider->collect(timestamp);
        requireBatchState(failure, timestamp, Availability::PermissionDenied,
                          Availability::PermissionDenied,
                          Availability::PermissionDenied);
        test::require(failedView->openCount == 1u && failedView->closeCount == 1u,
                      "partial counter addition must close the all-or-nothing query");
    }
}

void testFirstCollectIgnoresUnavailableFormattedArrays()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(10);
    auto pdh = std::make_unique<ScriptedPdhApi>();
    auto* view = pdh.get();
    pdh->formattedArraysUnavailableOnFirstCollect = true;
    pdh->instanceNameResults.push_back({
        native(), {engineName(1u, kSelected, 0u, L"3D")}});
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(2u, kSelected, 0u, L"3D"), 35.0)}));
    pdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(kSelected, 0u), 1024.0)}));
    auto provider = scriptedProvider(
        {{native(), {adapter(kSelected)}}}, std::move(pdh), view);

    const auto warming = provider->collect(timestamp);
    requireBatchState(warming, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt,
                      static_cast<double>(8u * kGiB));
    test::require(view->arrayCounters.empty() && view->closeCount == 0u,
                  "baseline collection must not attempt or reset on formatted PDH data");

    const auto available = provider->collect(timestamp);
    requireBatchState(available, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.35, 1024.0, static_cast<double>(8u * kGiB));
}

void testRuntimeFailureIsolationCleanupAndRecovery()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(6);
    const auto inventory = GpuAdapterInventoryResult{
        native(), {adapter(kSelected, kSelectedPci, 8u * kGiB)}};

    auto engineFailurePdh = std::make_unique<ScriptedPdhApi>();
    auto* engineView = engineFailurePdh.get();
    engineFailurePdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 10.0)}));
    engineFailurePdh->engineArrays.push_back({
        native(NativeMetricCategory::PermissionDenied, 5u), {}});
    engineFailurePdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(kSelected, 0u), 512.0)}));
    engineFailurePdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(2u, kSelected, 0u, L"3D"), 20.0)}));
    auto engineProvider = scriptedProvider({inventory}, std::move(engineFailurePdh),
                                           engineView);
    (void)engineProvider->collect(timestamp);
    const auto engineFailure = engineProvider->collect(timestamp);
    requireBatchState(engineFailure, timestamp, Availability::PermissionDenied,
                      Availability::Available, Availability::Available,
                      std::nullopt, 512.0, static_cast<double>(8u * kGiB));
    test::require(engineView->closeCount == 1u,
                  "either PDH array failure must close the shared query");
    const auto engineRecovery = engineProvider->collect(timestamp);
    requireBatchState(engineRecovery, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt, static_cast<double>(8u * kGiB));

    auto memoryFailurePdh = std::make_unique<ScriptedPdhApi>();
    auto* memoryView = memoryFailurePdh.get();
    memoryFailurePdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 10.0)}));
    memoryFailurePdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(2u, kSelected, 0u, L"3D"), 40.0)}));
    memoryFailurePdh->memoryArrays.push_back({
        native(NativeMetricCategory::TemporaryFailure, 0x1234u), {}});
    auto memoryProvider = scriptedProvider({inventory}, std::move(memoryFailurePdh),
                                           memoryView);
    (void)memoryProvider->collect(timestamp);
    const auto memoryFailure = memoryProvider->collect(timestamp);
    requireBatchState(memoryFailure, timestamp, Availability::Available,
                      Availability::TemporarilyUnavailable, Availability::Available,
                      0.4, std::nullopt, static_cast<double>(8u * kGiB));
    test::require(memoryView->closeCount == 1u,
                  "memory array failure must retain usage for that Snapshot then reset");

    auto collectFailurePdh = std::make_unique<ScriptedPdhApi>();
    auto* collectView = collectFailurePdh.get();
    collectFailurePdh->collectStatuses.push_back(native());
    collectFailurePdh->collectStatuses.push_back(
        native(NativeMetricCategory::PermissionDenied, 5u));
    collectFailurePdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 10.0)}));
    auto collectProvider = scriptedProvider({inventory}, std::move(collectFailurePdh),
                                            collectView);
    (void)collectProvider->collect(timestamp);
    const auto collectFailure = collectProvider->collect(timestamp);
    requireBatchState(collectFailure, timestamp, Availability::PermissionDenied,
                      Availability::PermissionDenied, Availability::Available,
                      std::nullopt, std::nullopt, static_cast<double>(8u * kGiB));
    test::require(collectView->closeCount == 1u,
                  "collect failure must close the complete query");
}

void testInventoryAndDxgiTotalFailuresRemainIndependent()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(8);
    auto inventoryPdh = std::make_unique<ScriptedPdhApi>();
    auto* inventoryView = inventoryPdh.get();
    auto inventoryProvider = scriptedProvider({{
        native(NativeMetricCategory::PermissionDenied, 5u), {}}},
        std::move(inventoryPdh), inventoryView);
    const auto denied = inventoryProvider->collect(timestamp);
    requireBatchState(denied, timestamp, Availability::PermissionDenied,
                      Availability::PermissionDenied, Availability::PermissionDenied);
    test::require(inventoryView->openCount == 0u,
                  "inventory failure must not fabricate a primary or open PDH");

    auto totalPdh = std::make_unique<ScriptedPdhApi>();
    auto* totalView = totalPdh.get();
    totalPdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 10.0)}));
    totalPdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(2u, kSelected, 0u, L"3D"), 25.0)}));
    totalPdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(kSelected, 0u), 512.0)}));
    auto totalProvider = scriptedProvider(
        {{native(), {adapter(kSelected, kSelectedPci, 0u)}}},
        std::move(totalPdh), totalView);
    const auto warming = totalProvider->collect(timestamp);
    requireBatchState(warming, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp,
                      Availability::TemporarilyUnavailable);
    test::require(
        warming.inventoryDiagnostic.category == NativeMetricCategory::TemporaryFailure
            && warming.inventoryDiagnostic.nativeCode == 13u,
        "invalid DXGI total must retain ERROR_INVALID_DATA inventory diagnostics");
    const auto totalFailure = totalProvider->collect(timestamp);
    requireBatchState(totalFailure, timestamp, Availability::Available,
                      Availability::Available,
                      Availability::TemporarilyUnavailable,
                      0.25, 512.0);
    test::require(
        totalFailure.inventoryDiagnostic.category
                == NativeMetricCategory::TemporaryFailure
            && totalFailure.usageDiagnostic.category
                == NativeMetricCategory::Success
            && totalFailure.memoryDiagnostic.category
                == NativeMetricCategory::Success,
        "DXGI total diagnostics must remain independent of valid PDH diagnostics");
    test::require(totalView->closeCount == 0u,
                  "DXGI total failure alone must not reset valid PDH baselines");
}

void testDisappearanceClosesAndReturnWarms()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(9);
    auto pdh = std::make_unique<ScriptedPdhApi>();
    auto* view = pdh.get();
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(1u, kSelected, 0u, L"3D"), 10.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(2u, kSelected, 0u, L"3D"), 20.0)}));
    pdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(kSelected, 0u), 100.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(3u, kSelected, 0u, L"3D"), 30.0)}));
    auto provider = scriptedProvider({
        {native(), {adapter(kSelected)}},
        {native(), {adapter(kSelected)}},
        {native(), {adapter({0u, 9u}, kSelectedPci, 1u, true, true, false)}},
        {native(), {adapter(kSelected)}},
    }, std::move(pdh), view);
    (void)provider->collect(timestamp);
    (void)provider->collect(timestamp);
    const auto disappeared = provider->collect(timestamp);
    requireBatchState(disappeared, timestamp, Availability::NotPresent,
                      Availability::NotPresent, Availability::NotPresent);
    test::require(view->closeCount == 1u,
                  "adapter disappearance must close the old query immediately");
    const auto returned = provider->collect(timestamp);
    requireBatchState(returned, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt, static_cast<double>(8u * kGiB));
}

void testIdentityTransitionsNoMatchAndCurrentArrayChurn()
{
    const auto timestamp = Snapshot::Timestamp{} + std::chrono::seconds(7);
    const GpuLuid replacement{0u, 0xBBBBu};
    const GpuPciIdentity replacementPci{0x1002u, 0x7777u, 1u, 2u};
    auto pdh = std::make_unique<ScriptedPdhApi>();
    auto* view = pdh.get();
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(10u, kSelected, 0u, L"3D"), 10.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(11u, kSelected, 0u, L"3D"), 20.0)}));
    pdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(kSelected, 0u), 100.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(20u, replacement, 0u, L"3D"), 30.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(21u, replacement, 0u, L"3D"), 40.0)}));
    pdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(replacement, 0u), 200.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(30u, kOther, 0u, L"3D"), 50.0)}));
    pdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(31u, kSelected, 0u, L"3D"), 60.0)}));
    auto provider = scriptedProvider({
        {native(), {adapter(kSelected)}},
        {native(), {adapter(kSelected)}},
        {native(), {adapter(replacement, replacementPci, 12u * kGiB)}},
        {native(), {adapter(replacement, replacementPci, 12u * kGiB)}},
        {native(), {adapter(replacement, replacementPci, 12u * kGiB)}},
        {native(), {adapter(kSelected)}},
    }, std::move(pdh), view);
    (void)provider->collect(timestamp);
    const auto original = provider->collect(timestamp);
    requireBatchState(original, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.2, 100.0, static_cast<double>(8u * kGiB));
    const auto changed = provider->collect(timestamp);
    requireBatchState(changed, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt, static_cast<double>(12u * kGiB));
    const auto replacementAvailable = provider->collect(timestamp);
    requireBatchState(replacementAvailable, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.4, 200.0, static_cast<double>(12u * kGiB));
    const auto noMatch = provider->collect(timestamp);
    requireBatchState(noMatch, timestamp, Availability::TemporarilyUnavailable,
                      Availability::TemporarilyUnavailable,
                      Availability::TemporarilyUnavailable);
    test::require(
        noMatch.inventoryDiagnostic.category
                == NativeMetricCategory::TemporaryFailure
            && noMatch.inventoryDiagnostic.nativeCode == 13u,
        "no engine-matched dGPU must be an ERROR_INVALID_DATA identity failure");
    const auto returned = provider->collect(timestamp);
    requireBatchState(returned, timestamp, Availability::WarmingUp,
                      Availability::WarmingUp, Availability::Available,
                      std::nullopt, std::nullopt, static_cast<double>(8u * kGiB));

    auto churnPdh = std::make_unique<ScriptedPdhApi>();
    auto* churnView = churnPdh.get();
    churnPdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(100u, kSelected, 3u, L"3D"), 10.0)}));
    churnPdh->engineArrays.push_back(arrayResult({
        engineRow(engineName(200u, kSelected, 3u, L"3D"), 65.0)}));
    churnPdh->memoryArrays.push_back(arrayResult({
        engineRow(memoryName(kSelected, 0u), 0.0)}));
    auto churnProvider = scriptedProvider({{native(), {adapter(kSelected)}}},
                                          std::move(churnPdh), churnView);
    (void)churnProvider->collect(timestamp);
    const auto churn = churnProvider->collect(timestamp);
    requireBatchState(churn, timestamp, Availability::Available,
                      Availability::Available, Availability::Available,
                      0.65, 0.0, static_cast<double>(8u * kGiB));
    test::require(churnView->openCount == 1u && churnView->closeCount == 0u,
                  "pid instance churn in the same engine group must not reset identity");
}

} // namespace

int main()
{
    testSdkFreeContractsCompile();
    testDuplicatePciRowsInheritVerifiedDxcoreClassification();
    testEngineInstanceParsing();
    testMemoryInstanceParsing();
    testBusiestEngineAggregation();
    testInvalidSelectedEngineRowsAreRejected();
    testDedicatedUsageAggregation();
    testInvalidDedicatedUsageKeepsTotal();
    testInventoryFilteringSelectionAndNoDgpu();
    testDuplicatePciRowsPreferPdhMatchedLuidDeterministically();
    testFormattedArrayTwoCallNegotiation();
    testPersistentQuerySetupWarmingAndRealZero();
    testFirstCollectIgnoresUnavailableFormattedArrays();
    testRuntimeFailureIsolationCleanupAndRecovery();
    testInventoryAndDxgiTotalFailuresRemainIndependent();
    testDisappearanceClosesAndReturnWarms();
    testIdentityTransitionsNoMatchAndCurrentArrayChurn();
    return EXIT_SUCCESS;
}
