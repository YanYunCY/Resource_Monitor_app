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
    }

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
    test::require(state.cpuTemperature.valueText == L"—"
                      && state.cpuTemperature.statusText == L"不支持",
                  "sampling stop must preserve known temperature capability state");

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
    test::require(stoppedBeforeFirstSnapshot.cpuTemperature.valueText == L"—"
                      && stoppedBeforeFirstSnapshot.cpuTemperature.statusText == L"不支持",
                  "failure before the first snapshot must retain the current temperature invariant");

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
