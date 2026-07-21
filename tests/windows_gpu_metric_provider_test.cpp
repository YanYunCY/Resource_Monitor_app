#include "win32/WindowsGpuMetricProvider.h"
#include "TestSupport.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace {

using namespace resource_monitor;
using namespace resource_monitor::win32;

constexpr GpuLuid kSelected{0x89ABCDEFu, 0x01234567u};
constexpr GpuLuid kOther{0x00000001u, 0x76543210u};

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

} // namespace

int main()
{
    testSdkFreeContractsCompile();
    testEngineInstanceParsing();
    testMemoryInstanceParsing();
    testBusiestEngineAggregation();
    testInvalidSelectedEngineRowsAreRejected();
    testDedicatedUsageAggregation();
    testInvalidDedicatedUsageKeepsTotal();
    return EXIT_SUCCESS;
}
