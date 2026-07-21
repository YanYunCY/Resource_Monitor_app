#pragma once

#include "domain/MetricSample.h"
#include "domain/Snapshot.h"
#include "win32/NativeMetricStatus.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace resource_monitor::win32 {

inline constexpr std::uint32_t kGpuPdhCStatusValidData = 0x00000000u;
inline constexpr std::uint32_t kGpuPdhCStatusNewData = 0x00000001u;
inline constexpr std::uint32_t kGpuPdhMoreData = 0x800007D2u;
inline constexpr std::uint32_t kGpuPdhInvalidData = 0xC0000BC6u;

struct GpuLuid final {
    std::uint32_t highPart = 0;
    std::uint32_t lowPart = 0;

    bool operator==(const GpuLuid&) const = default;
};

struct GpuPciIdentity final {
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t subSystemId = 0;
    std::uint32_t revision = 0;

    bool operator==(const GpuPciIdentity&) const = default;
};

struct GpuAdapterInventoryRow final {
    GpuLuid luid;
    GpuPciIdentity pciIdentity;
    bool hardware = false;
    bool integrated = false;
    bool software = false;
    std::uint64_t dedicatedMemoryBytes = 0;
};

struct GpuAdapterInventoryResult final {
    NativeMetricStatus status;
    std::vector<GpuAdapterInventoryRow> adapters;
};

struct GpuAdapterClassificationResult final {
    NativeMetricStatus status;
    bool hardware = false;
    bool integrated = false;
};

struct GpuPdhArrayRow final {
    std::wstring instanceName;
    std::uint32_t counterStatus = 0;
    double value = 0.0;
};

struct GpuPdhArrayResult final {
    NativeMetricStatus status;
    std::vector<GpuPdhArrayRow> rows;
};

struct GpuPdhInstanceNameResult final {
    NativeMetricStatus status;
    std::vector<std::wstring> names;
};

struct GpuMetricValue final {
    NativeMetricStatus status;
    std::optional<double> value;
};

struct GpuDedicatedMemoryAggregation final {
    GpuMetricValue usedBytes;
    GpuMetricValue totalBytes;
};

struct GpuMetricBatch final {
    MetricSample usage;
    MetricSample dedicatedMemoryUsed;
    MetricSample dedicatedMemoryTotal;
    NativeMetricStatus inventoryDiagnostic;
    NativeMetricStatus usageDiagnostic;
    NativeMetricStatus memoryDiagnostic;
};

struct ParsedGpuEngineInstance final {
    GpuLuid luid;
    std::uint32_t physicalAdapter = 0;
    std::wstring engineType;
};

struct ParsedGpuAdapterMemoryInstance final {
    GpuLuid luid;
    std::uint32_t physicalAdapter = 0;
};

[[nodiscard]] std::optional<ParsedGpuEngineInstance> parseGpuEngineInstance(
    std::wstring_view instanceName
);
[[nodiscard]] std::optional<ParsedGpuAdapterMemoryInstance>
parseGpuAdapterMemoryInstance(std::wstring_view instanceName);
[[nodiscard]] NativeMetricStatus reconcileGpuAdapterClassifications(
    std::vector<GpuAdapterInventoryRow>& adapters,
    const std::vector<GpuAdapterClassificationResult>& classifications
);
[[nodiscard]] GpuMetricValue aggregateGpuUsage(
    const std::vector<GpuPdhArrayRow>& rows,
    GpuLuid selectedLuid
);
[[nodiscard]] GpuDedicatedMemoryAggregation aggregateGpuDedicatedMemory(
    const std::vector<GpuPdhArrayRow>& rows,
    GpuLuid selectedLuid,
    std::uint64_t totalBytes
);

class IGpuAdapterGateway {
public:
    virtual ~IGpuAdapterGateway() = default;
    [[nodiscard]] virtual GpuAdapterInventoryResult enumerateAdapters() = 0;
};

using GpuPdhQueryHandle = std::uint64_t;
using GpuPdhCounterHandle = std::uint64_t;

class IGpuPdhApi {
public:
    virtual ~IGpuPdhApi() = default;
    [[nodiscard]] virtual NativeMetricStatus openQuery(GpuPdhQueryHandle& query) = 0;
    [[nodiscard]] virtual NativeMetricStatus addEnglishCounter(
        GpuPdhQueryHandle query,
        std::wstring_view path,
        GpuPdhCounterHandle& counter
    ) = 0;
    [[nodiscard]] virtual NativeMetricStatus collect(GpuPdhQueryHandle query) = 0;
    [[nodiscard]] virtual GpuPdhInstanceNameResult counterInstanceNames(
        GpuPdhCounterHandle counter
    ) = 0;
    [[nodiscard]] virtual GpuPdhArrayResult formattedCounterArray(
        GpuPdhCounterHandle counter
    ) = 0;
    virtual void closeQuery(GpuPdhQueryHandle query) noexcept = 0;
};

class IGpuPdhFormattedArrayGateway {
public:
    virtual ~IGpuPdhFormattedArrayGateway() = default;
    [[nodiscard]] virtual NativeMetricStatus querySize(
        GpuPdhCounterHandle counter,
        std::uint32_t& bufferBytes,
        std::uint32_t& itemCount
    ) = 0;
    [[nodiscard]] virtual GpuPdhArrayResult fill(
        GpuPdhCounterHandle counter,
        std::uint32_t bufferBytes,
        std::uint32_t itemCount
    ) = 0;
};

class Win32GpuPdhApi final : public IGpuPdhApi {
public:
    Win32GpuPdhApi();
    explicit Win32GpuPdhApi(
        std::unique_ptr<IGpuPdhFormattedArrayGateway> formattedArrayGateway
    );

    [[nodiscard]] NativeMetricStatus openQuery(
        GpuPdhQueryHandle& query
    ) override;
    [[nodiscard]] NativeMetricStatus addEnglishCounter(
        GpuPdhQueryHandle query,
        std::wstring_view path,
        GpuPdhCounterHandle& counter
    ) override;
    [[nodiscard]] NativeMetricStatus collect(
        GpuPdhQueryHandle query
    ) override;
    [[nodiscard]] GpuPdhInstanceNameResult counterInstanceNames(
        GpuPdhCounterHandle counter
    ) override;
    [[nodiscard]] GpuPdhArrayResult formattedCounterArray(
        GpuPdhCounterHandle counter
    ) override;
    void closeQuery(GpuPdhQueryHandle query) noexcept override;

private:
    std::unique_ptr<IGpuPdhFormattedArrayGateway> formattedArrayGateway_;
};

class Win32GpuAdapterGateway final : public IGpuAdapterGateway {
public:
    [[nodiscard]] GpuAdapterInventoryResult enumerateAdapters() override;
};

class IGpuMetricProvider {
public:
    virtual ~IGpuMetricProvider() = default;
    [[nodiscard]] virtual GpuMetricBatch collect(Snapshot::Timestamp timestamp) = 0;
};

class WindowsGpuMetricProvider final : public IGpuMetricProvider {
public:
    WindowsGpuMetricProvider();
    WindowsGpuMetricProvider(
        std::unique_ptr<IGpuAdapterGateway> adapterGateway,
        std::unique_ptr<IGpuPdhApi> pdhApi
    );
    ~WindowsGpuMetricProvider() override;

    WindowsGpuMetricProvider(const WindowsGpuMetricProvider&) = delete;
    WindowsGpuMetricProvider& operator=(const WindowsGpuMetricProvider&) = delete;

    [[nodiscard]] GpuMetricBatch collect(Snapshot::Timestamp timestamp) override;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace resource_monitor::win32
