#include "presentation/MonitorDisplayState.h"
#include "domain/ByteTelemetryLimits.h"
#include "TestSupport.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace resource_monitor;

MetricSample availableUsage(double value)
{
    return MetricSample::available(
        MetricKey::CpuUsage,
        value,
        Unit::Ratio,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample unavailableTemperature(Availability availability)
{
    return MetricSample::unavailable(
        MetricKey::CpuPackageTemperature,
        Unit::Celsius,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample availableMemory(double value)
{
    return MetricSample::available(
        MetricKey::MemoryUsage,
        value,
        Unit::Ratio,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample availableGpuUsage(double value, Unit unit = Unit::Ratio)
{
    return MetricSample::available(
        MetricKey::GpuUsage,
        value,
        unit,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample gpuByteMetric(
    MetricKey key,
    double value,
    Unit unit = Unit::Bytes
)
{
    return MetricSample::available(
        key,
        value,
        unit,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample unavailableGpuMetric(
    MetricKey key,
    Availability availability,
    Unit unit
)
{
    return MetricSample::unavailable(
        key,
        unit,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

std::vector<MetricSample> gpuMetrics(
    Availability availability,
    double usage = 0.625,
    double used = 6.0 * kGibibyte,
    double total = 8.0 * kGibibyte
)
{
    if (availability == Availability::Available) {
        return {
            availableGpuUsage(usage),
            gpuByteMetric(MetricKey::GpuDedicatedMemoryUsedBytes, used),
            gpuByteMetric(MetricKey::GpuDedicatedMemoryTotalBytes, total),
        };
    }
    return {
        unavailableGpuMetric(MetricKey::GpuUsage, availability, Unit::Ratio),
        unavailableGpuMetric(
            MetricKey::GpuDedicatedMemoryUsedBytes, availability, Unit::Bytes),
        unavailableGpuMetric(
            MetricKey::GpuDedicatedMemoryTotalBytes, availability, Unit::Bytes),
    };
}

MetricSample byteMetric(
    MetricKey key,
    double value,
    Unit unit = Unit::BytesPerSecond
)
{
    return MetricSample::available(
        key,
        value,
        unit,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample unavailableByteMetric(
    MetricKey key,
    Availability availability,
    Unit unit
)
{
    return MetricSample::unavailable(
        key,
        unit,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample duplicateMetric(MetricKey key)
{
    switch (key) {
    case MetricKey::CpuUsage:
        return availableUsage(0.99);
    case MetricKey::MemoryUsage:
        return availableMemory(0.01);
    case MetricKey::CpuPackageTemperature:
        return MetricSample::available(
            key, 42.0, Unit::Celsius, "duplicate", MetricSample::Timestamp{});
    case MetricKey::DiskUsedBytes:
    case MetricKey::DiskTotalBytes:
        return byteMetric(key, 500.0, Unit::Bytes);
    case MetricKey::DiskReadBytesPerSecond:
    case MetricKey::DiskWriteBytesPerSecond:
    case MetricKey::NetworkReceiveBytesPerSecond:
    case MetricKey::NetworkSendBytesPerSecond:
        return byteMetric(key, 500.0);
    }
    return availableUsage(0.99);
}

std::vector<MetricSample> byteMetrics(
    Availability availability,
    double used = 600.0,
    double total = 1000.0,
    double read = 10.0,
    double write = 20.0,
    double receive = 30.0,
    double send = 40.0
)
{
    if (availability == Availability::Available) {
        return {
            byteMetric(MetricKey::DiskUsedBytes, used, Unit::Bytes),
            byteMetric(MetricKey::DiskTotalBytes, total, Unit::Bytes),
            byteMetric(MetricKey::DiskReadBytesPerSecond, read),
            byteMetric(MetricKey::DiskWriteBytesPerSecond, write),
            byteMetric(MetricKey::NetworkReceiveBytesPerSecond, receive),
            byteMetric(MetricKey::NetworkSendBytesPerSecond, send),
        };
    }
    return {
        unavailableByteMetric(MetricKey::DiskUsedBytes, availability, Unit::Bytes),
        unavailableByteMetric(MetricKey::DiskTotalBytes, availability, Unit::Bytes),
        unavailableByteMetric(
            MetricKey::DiskReadBytesPerSecond, availability, Unit::BytesPerSecond),
        unavailableByteMetric(
            MetricKey::DiskWriteBytesPerSecond, availability, Unit::BytesPerSecond),
        unavailableByteMetric(
            MetricKey::NetworkReceiveBytesPerSecond, availability, Unit::BytesPerSecond),
        unavailableByteMetric(
            MetricKey::NetworkSendBytesPerSecond, availability, Unit::BytesPerSecond),
    };
}

void appendBaseMetrics(std::vector<MetricSample>& metrics, Availability temperature)
{
    metrics.push_back(availableUsage(0.42));
    metrics.push_back(availableMemory(0.625));
    metrics.push_back(unavailableTemperature(temperature));
}

bool sameMetric(const FormattedMetric& left, const FormattedMetric& right)
{
    return left.valueText == right.valueText && left.statusText == right.statusText;
}

bool sameState(const MonitorDisplayState& left, const MonitorDisplayState& right)
{
    return left.sequence == right.sequence
        && sameMetric(left.cpuUsage, right.cpuUsage)
        && sameMetric(left.memoryUsage, right.memoryUsage)
        && sameMetric(left.cpuTemperature, right.cpuTemperature)
        && sameMetric(left.gpuUsage, right.gpuUsage)
        && sameMetric(left.gpuDedicatedMemory, right.gpuDedicatedMemory)
        && sameMetric(left.gpuTemperature, right.gpuTemperature)
        && sameMetric(left.systemDiskCapacity, right.systemDiskCapacity)
        && sameMetric(left.diskReadRate, right.diskReadRate)
        && sameMetric(left.diskWriteRate, right.diskWriteRate)
        && sameMetric(left.networkReceiveRate, right.networkReceiveRate)
        && sameMetric(left.networkSendRate, right.networkSendRate);
}

void requireStopped(const FormattedMetric& metric, const char* message)
{
    test::require(metric.valueText == L"—" && metric.statusText == L"采样已停止",
                  message);
}

Snapshot makeSnapshot(std::uint64_t sequence, std::vector<MetricSample> metrics)
{
    return Snapshot(sequence, Snapshot::Timestamp{}, std::move(metrics));
}

} // namespace

int main()
{
    using resource_monitor::MonitorDisplayState;

    const auto reversed = makeSnapshot(
        42,
        {
            byteMetric(MetricKey::NetworkSendBytesPerSecond, 40.0),
            unavailableTemperature(Availability::NotSupported),
            byteMetric(MetricKey::DiskWriteBytesPerSecond, 20.0),
            availableMemory(0.625),
            byteMetric(MetricKey::DiskTotalBytes, 1000.0, Unit::Bytes),
            byteMetric(MetricKey::NetworkReceiveBytesPerSecond, 30.0),
            availableUsage(0.42),
            byteMetric(MetricKey::DiskUsedBytes, 600.0, Unit::Bytes),
            byteMetric(MetricKey::DiskReadBytesPerSecond, 10.0),
        }
    );
    auto state = MonitorDisplayState::fromSnapshot(reversed);

    test::require(state.sequence == 42, "display state must preserve snapshot sequence");
    test::require(state.cpuUsage.valueText == L"42%",
                  "CPU usage must be found by MetricKey instead of vector position");
    test::require(state.memoryUsage.valueText == L"63%",
                  "memory usage must be found by MetricKey instead of vector position");
    test::require(state.cpuTemperature.valueText == L"—",
                  "CPU temperature must be found by MetricKey instead of vector position");
    test::require(state.cpuTemperature.statusText == L"不支持",
                  "temperature unavailability reason must be preserved");
    test::require(state.systemDiskCapacity.valueText == L"600 / 1000 B"
                      && state.diskReadRate.valueText == L"10 B/s"
                      && state.diskWriteRate.valueText == L"20 B/s"
                      && state.networkReceiveRate.valueText == L"30 B/s"
                      && state.networkSendRate.valueText == L"40 B/s",
                  "all byte metrics must be found by key instead of vector position");

    auto validMetrics = byteMetrics(
        Availability::Available,
        238.0 * kGibibyte,
        477.0 * kGibibyte,
        1.5 * kKibibyte,
        2.0 * kMebibyte,
        3.0 * kGibibyte,
        1023.0
    );
    appendBaseMetrics(validMetrics, Availability::NotSupported);
    const auto validBytes = MonitorDisplayState::fromSnapshot(
        makeSnapshot(50, std::move(validMetrics))
    );
    test::require(validBytes.systemDiskCapacity.valueText == L"238 / 477 GiB"
                      && validBytes.diskReadRate.valueText == L"1.5 KiB/s"
                      && validBytes.diskWriteRate.valueText == L"2 MiB/s"
                      && validBytes.networkReceiveRate.valueText == L"3 GiB/s"
                      && validBytes.networkSendRate.valueText == L"1023 B/s",
                  "valid capacity and all four rates must map by key and format exactly");

    auto validGpuMetrics = gpuMetrics(
        Availability::Available,
        0.625,
        6.0 * kGibibyte,
        8.0 * kGibibyte
    );
    auto validGpuBase = byteMetrics(Availability::Available);
    appendBaseMetrics(validGpuBase, Availability::PermissionDenied);
    validGpuBase.insert(
        validGpuBase.end(), validGpuMetrics.begin(), validGpuMetrics.end());
    const auto validGpu = MonitorDisplayState::fromSnapshot(
        makeSnapshot(501, std::move(validGpuBase))
    );
    test::require(validGpu.gpuUsage.valueText == L"63%"
                      && validGpu.gpuUsage.statusText.empty()
                      && validGpu.gpuDedicatedMemory.valueText == L"6 / 8 GiB"
                      && validGpu.gpuDedicatedMemory.statusText.empty(),
                  "valid GPU usage and dedicated VRAM must map and format exactly");
    test::require(validGpu.gpuTemperature.valueText == L"—"
                      && validGpu.gpuTemperature.statusText == L"不支持",
                  "GPU temperature must always be the fixed unsupported capability");
    test::require(validGpu.cpuTemperature.statusText == L"权限不足"
                      && validGpu.systemDiskCapacity.valueText == L"600 / 1000 B"
                      && validGpu.networkSendRate.valueText == L"40 B/s",
                  "GPU mapping must not suppress existing display fields");

    const auto availableZero = MonitorDisplayState::fromSnapshot(makeSnapshot(
        51,
        byteMetrics(Availability::Available, 0.0, 1024.0, 0.0, 0.0, 0.0, 0.0)
    ));
    test::require(availableZero.systemDiskCapacity.valueText == L"0 / 1 KiB",
                  "zero used bytes must remain an available capacity value");
    test::require(availableZero.diskReadRate.valueText == L"0 B/s"
                      && availableZero.diskWriteRate.valueText == L"0 B/s"
                      && availableZero.networkReceiveRate.valueText == L"0 B/s"
                      && availableZero.networkSendRate.valueText == L"0 B/s",
                  "truthful idle rates must remain available zero values");

    const auto availableGpuZero = MonitorDisplayState::fromSnapshot(makeSnapshot(
        511,
        gpuMetrics(Availability::Available, 0.0, 0.0, 1024.0)
    ));
    test::require(availableGpuZero.gpuUsage.valueText == L"0%"
                      && availableGpuZero.gpuDedicatedMemory.valueText == L"0 / 1 KiB",
                  "real zero GPU usage and used VRAM must remain available values");

    const auto longest = MonitorDisplayState::fromSnapshot(makeSnapshot(
        52,
        byteMetrics(
            Availability::Available,
            1023.9 * kGibibyte,
            1023.9 * kGibibyte,
            kMaximumByteRate,
            kMaximumByteRate,
            kMaximumByteRate,
            kMaximumByteRate)
    ));
    test::require(longest.systemDiskCapacity.valueText == L"1023.9 / 1023.9 GiB",
                  "display state must retain the longest accepted capacity text");
    test::require(longest.diskReadRate.valueText == L"9999.9 GiB/s"
                      && longest.diskWriteRate.valueText == L"9999.9 GiB/s"
                      && longest.networkReceiveRate.valueText == L"9999.9 GiB/s"
                      && longest.networkSendRate.valueText == L"9999.9 GiB/s",
                  "display state must retain the longest accepted rate text");

    const auto longestGpu = MonitorDisplayState::fromSnapshot(makeSnapshot(
        521,
        gpuMetrics(
            Availability::Available,
            1.0,
            1023.9 * kGibibyte,
            1023.9 * kGibibyte)
    ));
    test::require(longestGpu.gpuUsage.valueText == L"100%"
                      && longestGpu.gpuDedicatedMemory.valueText
                          == L"1023.9 / 1023.9 GiB",
                  "display state must retain the longest accepted GPU strings");

    const std::array unavailableStates{
        Availability::WarmingUp,
        Availability::NotSupported,
        Availability::NotPresent,
        Availability::PermissionDenied,
        Availability::TemporarilyUnavailable,
        Availability::TimedOut,
        Availability::Stale,
        Availability::SamplingStopped,
    };
    for (const auto availability : unavailableStates) {
        const auto unavailableState = MonitorDisplayState::fromSnapshot(
            makeSnapshot(53, byteMetrics(availability))
        );
        const auto expectedStatus = MetricFormatter::availabilityText(availability);
        const std::array fields{
            &unavailableState.systemDiskCapacity,
            &unavailableState.diskReadRate,
            &unavailableState.diskWriteRate,
            &unavailableState.networkReceiveRate,
            &unavailableState.networkSendRate,
        };
        for (const auto* field : fields) {
            test::require(field->valueText == L"—" && field->statusText == expectedStatus,
                          "every byte field must preserve each unavailable state");
        }


        const auto unavailableGpu = MonitorDisplayState::fromSnapshot(
            makeSnapshot(531, gpuMetrics(availability))
        );
        const std::wstring expectedGpuStatus = availability == Availability::NotPresent
            ? L"未检测到独立显卡"
            : expectedStatus;
        test::require(unavailableGpu.gpuUsage.valueText == L"—"
                          && unavailableGpu.gpuUsage.statusText == expectedGpuStatus
                          && unavailableGpu.gpuDedicatedMemory.valueText == L"—"
                          && unavailableGpu.gpuDedicatedMemory.statusText
                              == expectedGpuStatus,
                      "GPU display fields must preserve every unavailable state");
        test::require(unavailableGpu.gpuTemperature.valueText == L"—"
                          && unavailableGpu.gpuTemperature.statusText == L"不支持",
                      "snapshot availability must never alter GPU temperature capability");
    }


    const auto missingGpuUsed = MonitorDisplayState::fromSnapshot(makeSnapshot(
        541,
        {
            availableGpuUsage(0.5),
            gpuByteMetric(MetricKey::GpuDedicatedMemoryTotalBytes, 8.0 * kGibibyte),
        }
    ));
    const auto missingGpuTotal = MonitorDisplayState::fromSnapshot(makeSnapshot(
        542,
        {
            availableGpuUsage(0.5),
            gpuByteMetric(MetricKey::GpuDedicatedMemoryUsedBytes, 4.0 * kGibibyte),
        }
    ));
    test::require(missingGpuUsed.gpuDedicatedMemory.valueText == L"—"
                      && missingGpuUsed.gpuDedicatedMemory.statusText
                          == L"未检测到独立显卡"
                      && missingGpuTotal.gpuDedicatedMemory.valueText == L"—"
                      && missingGpuTotal.gpuDedicatedMemory.statusText
                          == L"未检测到独立显卡",
                  "missing either GPU VRAM member must map to no discrete GPU");

    const auto missingAllGpu = MonitorDisplayState::fromSnapshot(makeSnapshot(
        5421,
        {
            availableUsage(0.42),
            availableMemory(0.625),
            byteMetric(MetricKey::NetworkSendBytesPerSecond, 40.0),
        }
    ));
    test::require(missingAllGpu.gpuUsage.valueText == L"—"
                      && missingAllGpu.gpuUsage.statusText == L"未检测到独立显卡"
                      && missingAllGpu.gpuDedicatedMemory.valueText == L"—"
                      && missingAllGpu.gpuDedicatedMemory.statusText
                          == L"未检测到独立显卡",
                  "a Snapshot with no GPU keys must use the exact no-dGPU display");
    test::require(missingAllGpu.cpuUsage.valueText == L"42%"
                      && missingAllGpu.memoryUsage.valueText == L"63%"
                      && missingAllGpu.networkSendRate.valueText == L"40 B/s",
                  "missing GPU keys must not suppress existing display fields");

    const auto malformedGpu = MonitorDisplayState::fromSnapshot(makeSnapshot(
        543,
        {
            availableGpuUsage(std::numeric_limits<double>::infinity()),
            gpuByteMetric(MetricKey::GpuDedicatedMemoryUsedBytes, 9.0 * kGibibyte),
            gpuByteMetric(MetricKey::GpuDedicatedMemoryTotalBytes, 8.0 * kGibibyte),
            availableUsage(0.42),
            availableMemory(0.625),
            byteMetric(MetricKey::DiskReadBytesPerSecond, 10.0),
        }
    ));
    test::require(malformedGpu.gpuUsage.statusText == L"暂时不可用"
                      && malformedGpu.gpuDedicatedMemory.statusText == L"暂时不可用",
                  "malformed present GPU values must map to temporary unavailability");
    test::require(malformedGpu.cpuUsage.valueText == L"42%"
                      && malformedGpu.memoryUsage.valueText == L"63%"
                      && malformedGpu.diskReadRate.valueText == L"10 B/s",
                  "malformed GPU values must not suppress valid existing fields");

    const auto mixedGpuMemory = MonitorDisplayState::fromSnapshot(makeSnapshot(
        544,
        {
            unavailableGpuMetric(
                MetricKey::GpuDedicatedMemoryUsedBytes,
                Availability::WarmingUp,
                Unit::Bytes),
            unavailableGpuMetric(
                MetricKey::GpuDedicatedMemoryTotalBytes,
                Availability::PermissionDenied,
                Unit::Bytes),
        }
    ));
    test::require(mixedGpuMemory.gpuDedicatedMemory.statusText == L"暂时不可用",
                  "mixed present GPU VRAM states must map to temporary unavailability");

    auto duplicateGpuUsageMetrics = gpuMetrics(Availability::Available);
    duplicateGpuUsageMetrics.push_back(availableGpuUsage(0.25));
    const auto duplicateGpuUsage = MonitorDisplayState::fromSnapshot(
        makeSnapshot(545, std::move(duplicateGpuUsageMetrics))
    );
    test::require(duplicateGpuUsage.gpuUsage.valueText == L"—"
                      && duplicateGpuUsage.gpuUsage.statusText == L"暂时不可用"
                      && duplicateGpuUsage.gpuDedicatedMemory.valueText == L"6 / 8 GiB",
                  "duplicate GPU usage must be temporary without suppressing VRAM");

    for (const MetricKey duplicateKey : {
             MetricKey::GpuDedicatedMemoryUsedBytes,
             MetricKey::GpuDedicatedMemoryTotalBytes,
         }) {
        auto duplicateGpuMemoryMetrics = gpuMetrics(Availability::Available);
        duplicateGpuMemoryMetrics.insert(
            duplicateGpuMemoryMetrics.begin(),
            gpuByteMetric(duplicateKey, 1.0 * kGibibyte)
        );
        const auto duplicateGpuMemory = MonitorDisplayState::fromSnapshot(
            makeSnapshot(546, std::move(duplicateGpuMemoryMetrics))
        );
        test::require(duplicateGpuMemory.gpuDedicatedMemory.valueText == L"—"
                          && duplicateGpuMemory.gpuDedicatedMemory.statusText
                              == L"暂时不可用"
                          && duplicateGpuMemory.gpuUsage.valueText == L"63%",
                      "duplicate GPU VRAM members must make only the pair temporary");
    }

    const auto numericCpuTemperature = MonitorDisplayState::fromSnapshot(makeSnapshot(
        547,
        {
            MetricSample::available(
                MetricKey::CpuPackageTemperature,
                77.0,
                Unit::Celsius,
                "test",
                MetricSample::Timestamp{}),
            availableGpuUsage(0.5),
        }
    ));
    test::require(numericCpuTemperature.cpuTemperature.valueText == L"77 °C"
                      && numericCpuTemperature.gpuTemperature.valueText == L"—"
                      && numericCpuTemperature.gpuTemperature.statusText == L"不支持",
                  "snapshot contents cannot fabricate a numeric GPU temperature");

    const auto missingUsed = MonitorDisplayState::fromSnapshot(makeSnapshot(
        54,
        {byteMetric(MetricKey::DiskTotalBytes, 1024.0, Unit::Bytes)}
    ));
    const auto missingTotal = MonitorDisplayState::fromSnapshot(makeSnapshot(
        55,
        {byteMetric(MetricKey::DiskUsedBytes, 512.0, Unit::Bytes)}
    ));
    test::require(missingUsed.systemDiskCapacity.valueText == L"—"
                      && missingUsed.systemDiskCapacity.statusText == L"未检测到"
                      && missingTotal.systemDiskCapacity.valueText == L"—"
                      && missingTotal.systemDiskCapacity.statusText == L"未检测到",
                  "capacity missing either required member must map to NotPresent");

    struct MissingRateCase final {
        MetricKey key;
        FormattedMetric MonitorDisplayState::* field;
        std::wstring_view expectedValue;
    };
    const std::array missingRateCases{
        MissingRateCase{MetricKey::DiskReadBytesPerSecond,
                        &MonitorDisplayState::diskReadRate, L"10 B/s"},
        MissingRateCase{MetricKey::DiskWriteBytesPerSecond,
                        &MonitorDisplayState::diskWriteRate, L"20 B/s"},
        MissingRateCase{MetricKey::NetworkReceiveBytesPerSecond,
                        &MonitorDisplayState::networkReceiveRate, L"30 B/s"},
        MissingRateCase{MetricKey::NetworkSendBytesPerSecond,
                        &MonitorDisplayState::networkSendRate, L"40 B/s"},
    };
    for (const auto& missingCase : missingRateCases) {
        auto metrics = byteMetrics(Availability::Available);
        std::erase_if(metrics, [&](const MetricSample& sample) {
            return sample.key() == missingCase.key;
        });
        const auto missingRate = MonitorDisplayState::fromSnapshot(
            makeSnapshot(55, std::move(metrics))
        );
        const auto& field = missingRate.*(missingCase.field);
        test::require(
            field.valueText == L"\u2014"
                && field.statusText == MetricFormatter::availabilityText(
                    Availability::NotPresent
                ),
            "each absent rate must independently map to NotPresent"
        );
        test::require(missingRate.systemDiskCapacity.valueText == L"600 / 1000 B"
                          && missingRate.systemDiskCapacity.statusText.empty(),
                      "a missing rate must not suppress valid capacity");
        for (const auto& expected : missingRateCases) {
            const auto& rateField = missingRate.*(expected.field);
            if (expected.key != missingCase.key) {
                test::require(rateField.valueText == expected.expectedValue
                                  && rateField.statusText.empty(),
                              "each nonmissing peer rate must retain its exact value");
            }
        }
    }

    const auto mixedCapacity = MonitorDisplayState::fromSnapshot(makeSnapshot(
        56,
        {
            unavailableByteMetric(
                MetricKey::DiskUsedBytes, Availability::NotPresent, Unit::Bytes),
            unavailableByteMetric(
                MetricKey::DiskTotalBytes, Availability::PermissionDenied, Unit::Bytes),
        }
    ));
    const auto malformedCapacity = MonitorDisplayState::fromSnapshot(makeSnapshot(
        57,
        {
            byteMetric(MetricKey::DiskUsedBytes, 2.0, Unit::Bytes),
            byteMetric(MetricKey::DiskTotalBytes, 1.0, Unit::Bytes),
        }
    ));
    test::require(mixedCapacity.systemDiskCapacity.statusText == L"暂时不可用"
                      && malformedCapacity.systemDiskCapacity.statusText == L"暂时不可用",
                  "present mixed or malformed capacity must map to TemporaryUnavailable");

    const auto malformedRates = MonitorDisplayState::fromSnapshot(makeSnapshot(
        58,
        {
            byteMetric(MetricKey::DiskReadBytesPerSecond,
                       std::numeric_limits<double>::infinity()),
            byteMetric(MetricKey::DiskWriteBytesPerSecond, 1.0, Unit::Bytes),
            byteMetric(MetricKey::NetworkReceiveBytesPerSecond, 1.0, Unit::Bytes),
            byteMetric(MetricKey::NetworkSendBytesPerSecond, 1.0),
        }
    ));
    test::require(malformedRates.diskReadRate.statusText == L"暂时不可用"
                      && malformedRates.diskWriteRate.statusText == L"暂时不可用"
                      && malformedRates.networkReceiveRate.statusText == L"暂时不可用"
                      && malformedRates.networkSendRate.valueText == L"1 B/s",
                  "present malformed rates must be temporary without suppressing valid peers");

    auto duplicateRateMetrics = byteMetrics(Availability::Available);
    duplicateRateMetrics.push_back(unavailableByteMetric(
        MetricKey::DiskReadBytesPerSecond,
        Availability::PermissionDenied,
        Unit::BytesPerSecond
    ));
    auto reversedDuplicateRateMetrics = byteMetrics(Availability::Available);
    reversedDuplicateRateMetrics.insert(
        reversedDuplicateRateMetrics.begin(),
        unavailableByteMetric(
            MetricKey::DiskReadBytesPerSecond,
            Availability::PermissionDenied,
            Unit::BytesPerSecond
        )
    );
    const auto duplicateRate = MonitorDisplayState::fromSnapshot(
        makeSnapshot(59, std::move(duplicateRateMetrics))
    );
    const auto reversedDuplicateRate = MonitorDisplayState::fromSnapshot(
        makeSnapshot(60, std::move(reversedDuplicateRateMetrics))
    );
    const auto temporaryText = MetricFormatter::availabilityText(
        Availability::TemporarilyUnavailable
    );
    test::require(duplicateRate.diskReadRate.statusText == temporaryText
                      && reversedDuplicateRate.diskReadRate.statusText == temporaryText
                      && duplicateRate.diskWriteRate.valueText == L"20 B/s"
                      && reversedDuplicateRate.diskWriteRate.valueText == L"20 B/s",
                  "duplicate rate keys must be temporary regardless of order or peers");

    auto duplicateCapacityMetrics = byteMetrics(Availability::Available);
    duplicateCapacityMetrics.push_back(
        byteMetric(MetricKey::DiskUsedBytes, 500.0, Unit::Bytes)
    );
    auto reversedDuplicateCapacityMetrics = byteMetrics(Availability::Available);
    reversedDuplicateCapacityMetrics.insert(
        reversedDuplicateCapacityMetrics.begin(),
        byteMetric(MetricKey::DiskUsedBytes, 500.0, Unit::Bytes)
    );
    const auto duplicateCapacity = MonitorDisplayState::fromSnapshot(
        makeSnapshot(61, std::move(duplicateCapacityMetrics))
    );
    const auto reversedDuplicateCapacity = MonitorDisplayState::fromSnapshot(
        makeSnapshot(62, std::move(reversedDuplicateCapacityMetrics))
    );
    test::require(duplicateCapacity.systemDiskCapacity.statusText == temporaryText
                      && reversedDuplicateCapacity.systemDiskCapacity.statusText
                          == temporaryText,
                  "duplicate capacity members must make the pair temporary in any order");

    struct DuplicateSingleCase final {
        MetricKey key;
        FormattedMetric MonitorDisplayState::* field;
    };
    const std::array duplicateSingleCases{
        DuplicateSingleCase{MetricKey::CpuUsage, &MonitorDisplayState::cpuUsage},
        DuplicateSingleCase{MetricKey::MemoryUsage, &MonitorDisplayState::memoryUsage},
        DuplicateSingleCase{MetricKey::CpuPackageTemperature,
                            &MonitorDisplayState::cpuTemperature},
        DuplicateSingleCase{MetricKey::DiskReadBytesPerSecond,
                            &MonitorDisplayState::diskReadRate},
        DuplicateSingleCase{MetricKey::DiskWriteBytesPerSecond,
                            &MonitorDisplayState::diskWriteRate},
        DuplicateSingleCase{MetricKey::NetworkReceiveBytesPerSecond,
                            &MonitorDisplayState::networkReceiveRate},
        DuplicateSingleCase{MetricKey::NetworkSendBytesPerSecond,
                            &MonitorDisplayState::networkSendRate},
    };
    for (const auto& duplicateCase : duplicateSingleCases) {
        auto metrics = byteMetrics(Availability::Available);
        appendBaseMetrics(metrics, Availability::NotSupported);
        metrics.push_back(duplicateMetric(duplicateCase.key));
        const auto duplicateState = MonitorDisplayState::fromSnapshot(
            makeSnapshot(63, std::move(metrics))
        );
        const auto& field = duplicateState.*(duplicateCase.field);
        test::require(field.valueText == L"\u2014" && field.statusText == temporaryText,
                      "every duplicated single-value key must map to temporary");
    }

    auto duplicateTotalMetrics = byteMetrics(Availability::Available);
    duplicateTotalMetrics.push_back(
        byteMetric(MetricKey::DiskTotalBytes, 1200.0, Unit::Bytes)
    );
    auto reversedDuplicateTotalMetrics = byteMetrics(Availability::Available);
    reversedDuplicateTotalMetrics.insert(
        reversedDuplicateTotalMetrics.begin(),
        byteMetric(MetricKey::DiskTotalBytes, 1200.0, Unit::Bytes)
    );
    const auto duplicateTotal = MonitorDisplayState::fromSnapshot(
        makeSnapshot(64, std::move(duplicateTotalMetrics))
    );
    const auto reversedDuplicateTotal = MonitorDisplayState::fromSnapshot(
        makeSnapshot(65, std::move(reversedDuplicateTotalMetrics))
    );
    test::require(duplicateTotal.systemDiskCapacity.valueText == L"\u2014"
                      && duplicateTotal.systemDiskCapacity.statusText == temporaryText
                      && reversedDuplicateTotal.systemDiskCapacity.valueText == L"\u2014"
                      && reversedDuplicateTotal.systemDiskCapacity.statusText
                          == temporaryText,
                  "duplicated total bytes must make the capacity pair temporary");

    state.markDynamicMetricsSamplingStopped();
    test::require(state.sequence == 42,
                  "sampling stop must preserve the last sequence identity");
    test::require(state.cpuUsage.valueText == L"—"
                      && state.cpuUsage.statusText == L"采样已停止",
                  "sampling stop must replace CPU value with an explicit stopped state");
    test::require(state.memoryUsage.valueText == L"—"
                      && state.memoryUsage.statusText == L"采样已停止",
                  "sampling stop must replace memory value with an explicit stopped state");
    requireStopped(state.systemDiskCapacity,
                   "sampling stop must replace system-disk capacity");
    requireStopped(state.diskReadRate,
                   "sampling stop must replace disk read rate");
    requireStopped(state.diskWriteRate,
                   "sampling stop must replace disk write rate");
    requireStopped(state.networkReceiveRate,
                   "sampling stop must replace network receive rate");
    requireStopped(state.networkSendRate,
                   "sampling stop must replace network send rate");
    requireStopped(state.gpuUsage,
                   "sampling stop must replace GPU usage");
    requireStopped(state.gpuDedicatedMemory,
                   "sampling stop must replace GPU dedicated memory");
    test::require(state.cpuTemperature.valueText == L"—"
                      && state.cpuTemperature.statusText == L"不支持",
                  "sampling stop must preserve known temperature capability state");
    test::require(state.gpuTemperature.valueText == L"—"
                      && state.gpuTemperature.statusText == L"不支持",
                  "sampling stop must keep GPU temperature unsupported");

    const std::uint64_t stoppedSequence = state.sequence;
    const FormattedMetric stoppedCpu = state.cpuUsage;
    const FormattedMetric stoppedMemory = state.memoryUsage;
    const FormattedMetric stoppedTemperature = state.cpuTemperature;
    const MonitorDisplayState stoppedState = state;
    state.markDynamicMetricsSamplingStopped();
    test::require(state.sequence == stoppedSequence
                      && state.cpuUsage.valueText == stoppedCpu.valueText
                      && state.cpuUsage.statusText == stoppedCpu.statusText
                      && state.memoryUsage.valueText == stoppedMemory.valueText
                      && state.memoryUsage.statusText == stoppedMemory.statusText
                      && state.cpuTemperature.valueText == stoppedTemperature.valueText
                      && state.cpuTemperature.statusText == stoppedTemperature.statusText,
                  "repeated sampling-stop transitions must be idempotent");
    test::require(sameState(state, stoppedState),
                  "repeated sampling stop must be idempotent across every display field");

    MonitorDisplayState stoppedBeforeFirstSnapshot;
    stoppedBeforeFirstSnapshot.markDynamicMetricsSamplingStopped();
    test::require(stoppedBeforeFirstSnapshot.sequence == 0,
                  "failure before the first snapshot must preserve the initial sequence");
    test::require(stoppedBeforeFirstSnapshot.cpuUsage.valueText == L"—"
                      && stoppedBeforeFirstSnapshot.cpuUsage.statusText == L"采样已停止",
                  "failure before the first snapshot must report stopped CPU sampling");
    test::require(stoppedBeforeFirstSnapshot.memoryUsage.valueText == L"—"
                      && stoppedBeforeFirstSnapshot.memoryUsage.statusText == L"采样已停止",
                  "failure before the first snapshot must report stopped memory sampling");
    requireStopped(stoppedBeforeFirstSnapshot.systemDiskCapacity,
                   "pre-snapshot stop must report stopped system-disk capacity");
    requireStopped(stoppedBeforeFirstSnapshot.diskReadRate,
                   "pre-snapshot stop must report stopped disk read");
    requireStopped(stoppedBeforeFirstSnapshot.diskWriteRate,
                   "pre-snapshot stop must report stopped disk write");
    requireStopped(stoppedBeforeFirstSnapshot.networkReceiveRate,
                   "pre-snapshot stop must report stopped network receive");
    requireStopped(stoppedBeforeFirstSnapshot.networkSendRate,
                   "pre-snapshot stop must report stopped network send");
    requireStopped(stoppedBeforeFirstSnapshot.gpuUsage,
                   "pre-snapshot stop must report stopped GPU usage");
    requireStopped(stoppedBeforeFirstSnapshot.gpuDedicatedMemory,
                   "pre-snapshot stop must report stopped GPU dedicated memory");
    test::require(stoppedBeforeFirstSnapshot.cpuTemperature.valueText == L"—"
                      && stoppedBeforeFirstSnapshot.cpuTemperature.statusText == L"不支持",
                  "failure before the first snapshot must retain the current temperature invariant");
    test::require(stoppedBeforeFirstSnapshot.gpuTemperature.valueText == L"—"
                      && stoppedBeforeFirstSnapshot.gpuTemperature.statusText == L"不支持",
                  "pre-snapshot stop must initialize GPU temperature capability");

    auto preservedTemperature = MonitorDisplayState::fromSnapshot(makeSnapshot(
        46,
        {
            availableUsage(0.25),
            availableMemory(0.5),
            unavailableTemperature(Availability::PermissionDenied),
        }
    ));
    preservedTemperature.markDynamicMetricsSamplingStopped();
    test::require(preservedTemperature.cpuTemperature.statusText == L"权限不足",
                  "sampling stop must not rewrite an existing temperature capability state");

    const auto missingTemperature = MonitorDisplayState::fromSnapshot(
        makeSnapshot(43, {availableUsage(0.0), availableMemory(0.5)})
    );
    test::require(missingTemperature.cpuUsage.valueText == L"0%",
                  "an available zero must remain visible as zero");
    test::require(missingTemperature.cpuTemperature.valueText == L"—",
                  "a completely missing metric must render as unavailable");
    test::require(missingTemperature.cpuTemperature.statusText
                      == L"未检测到",
                  "a completely missing metric must be equivalent to NotPresent");

    const auto missingUsage = MonitorDisplayState::fromSnapshot(
        makeSnapshot(44, {unavailableTemperature(Availability::TimedOut), availableMemory(0.5)})
    );
    test::require(missingUsage.cpuUsage.valueText == L"—",
                  "missing CPU usage must not fabricate zero");
    test::require(missingUsage.cpuUsage.statusText == L"未检测到",
                  "missing CPU usage must be equivalent to NotPresent");

    const auto missingMemory = MonitorDisplayState::fromSnapshot(
        makeSnapshot(45, {availableUsage(0.25), unavailableTemperature(Availability::NotSupported)})
    );
    test::require(missingMemory.memoryUsage.valueText == L"—",
                  "missing memory usage must not fabricate zero");
    test::require(missingMemory.memoryUsage.statusText == L"未检测到",
                  "missing memory usage must be equivalent to NotPresent");

    return EXIT_SUCCESS;
}
