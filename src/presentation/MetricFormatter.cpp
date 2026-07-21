#include "presentation/MetricFormatter.h"

#include "domain/ByteTelemetryLimits.h"

#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>

namespace resource_monitor {
namespace {

FormattedMetric unavailableMetric(Availability availability)
{
    return {L"—", MetricFormatter::availabilityText(availability)};
}

FormattedMetric unavailableGpuMetric(Availability availability)
{
    if (availability == Availability::NotPresent) {
        return {L"—", L"未检测到独立显卡"};
    }
    return unavailableMetric(availability);
}

const double& availableValue(const MetricSample& sample)
{
    if (!sample.value().has_value()) {
        throw std::logic_error("available metric must carry a value");
    }
    return *sample.value();
}

FormattedMetric formatRatio(const MetricSample& sample)
{
    if (sample.availability() != Availability::Available) {
        return unavailableMetric(sample.availability());
    }

    const auto percent = std::lround(availableValue(sample) * 100.0);
    return {std::to_wstring(percent) + L"%", L""};
}

FormattedMetric formatGpuRatio(const MetricSample& sample)
{
    if (sample.key() != MetricKey::GpuUsage || sample.unit() != Unit::Ratio) {
        return unavailableMetric(Availability::TemporarilyUnavailable);
    }
    if (sample.availability() != Availability::Available) {
        return unavailableGpuMetric(sample.availability());
    }
    if (!sample.value()) {
        return unavailableMetric(Availability::TemporarilyUnavailable);
    }

    const double ratio = *sample.value();
    if (!std::isfinite(ratio)
        || ratio < 0.0
        || std::signbit(ratio)
        || ratio > 1.0) {
        return unavailableMetric(Availability::TemporarilyUnavailable);
    }

    const auto percent = std::lround(ratio * 100.0);
    return {std::to_wstring(percent) + L"%", L""};
}

struct ByteScale final {
    double factor;
    const wchar_t* suffix;
};

FormattedMetric temporaryMetric()
{
    return unavailableMetric(Availability::TemporarilyUnavailable);
}

std::wstring formatTenth(double value)
{
    const double rounded = std::round(value * 10.0) / 10.0;
    std::wostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(1) << rounded;
    std::wstring text = stream.str();
    if (text.ends_with(L".0")) {
        text.resize(text.size() - 2U);
    }
    return text;
}

ByteScale capacityScale(double total) noexcept
{
    if (total >= kExbibyte) {
        return {kExbibyte, L"EiB"};
    }
    if (total >= kPebibyte) {
        return {kPebibyte, L"PiB"};
    }
    if (total >= kTebibyte) {
        return {kTebibyte, L"TiB"};
    }
    if (total >= kGibibyte) {
        return {kGibibyte, L"GiB"};
    }
    if (total >= kMebibyte) {
        return {kMebibyte, L"MiB"};
    }
    if (total >= kKibibyte) {
        return {kKibibyte, L"KiB"};
    }
    return {1.0, L"B"};
}

ByteScale rateScale(double value) noexcept
{
    if (value >= kGibibyte) {
        return {kGibibyte, L"GiB"};
    }
    if (value >= kMebibyte) {
        return {kMebibyte, L"MiB"};
    }
    if (value >= kKibibyte) {
        return {kKibibyte, L"KiB"};
    }
    return {1.0, L"B"};
}

bool isRateKey(MetricKey key) noexcept
{
    return key == MetricKey::DiskReadBytesPerSecond
        || key == MetricKey::DiskWriteBytesPerSecond
        || key == MetricKey::NetworkReceiveBytesPerSecond
        || key == MetricKey::NetworkSendBytesPerSecond;
}

FormattedMetric formatCapacity(
    const MetricSample& used,
    const MetricSample& total,
    MetricKey usedKey,
    MetricKey totalKey,
    bool gpu
)
{
    if (used.key() != usedKey
        || total.key() != totalKey
        || used.unit() != Unit::Bytes
        || total.unit() != Unit::Bytes) {
        return temporaryMetric();
    }

    if (used.availability() != Availability::Available
        || total.availability() != Availability::Available) {
        if (used.availability() == total.availability()
            && used.availability() != Availability::Available) {
            return gpu
                ? unavailableGpuMetric(used.availability())
                : unavailableMetric(used.availability());
        }
        return temporaryMetric();
    }

    if (!used.value() || !total.value()) {
        return temporaryMetric();
    }
    const double usedBytes = *used.value();
    const double totalBytes = *total.value();
    if (!std::isfinite(usedBytes)
        || !std::isfinite(totalBytes)
        || usedBytes < 0.0
        || std::signbit(usedBytes)
        || totalBytes <= 0.0
        || usedBytes > totalBytes
        || usedBytes > kMaximumByteValue
        || totalBytes > kMaximumByteValue) {
        return temporaryMetric();
    }

    const ByteScale scale = capacityScale(totalBytes);
    return {
        formatTenth(usedBytes / scale.factor)
            + L" / "
            + formatTenth(totalBytes / scale.factor)
            + L" "
            + scale.suffix,
        L""
    };
}

} // namespace

FormattedMetric MetricFormatter::formatCpuUsage(const MetricSample& sample)
{
    return formatRatio(sample);
}

FormattedMetric MetricFormatter::formatMemoryUsage(const MetricSample& sample)
{
    return formatRatio(sample);
}

FormattedMetric MetricFormatter::formatGpuUsage(const MetricSample& sample)
{
    return formatGpuRatio(sample);
}

FormattedMetric MetricFormatter::formatCpuTemperature(const MetricSample& sample)
{
    if (sample.availability() != Availability::Available) {
        return unavailableMetric(sample.availability());
    }

    const auto degrees = std::lround(availableValue(sample));
    return {std::to_wstring(degrees) + L" °C", L""};
}

FormattedMetric MetricFormatter::formatDiskCapacity(
    const MetricSample& used,
    const MetricSample& total
)
{
    return formatCapacity(
        used,
        total,
        MetricKey::DiskUsedBytes,
        MetricKey::DiskTotalBytes,
        false
    );
}

FormattedMetric MetricFormatter::formatGpuDedicatedMemory(
    const MetricSample& used,
    const MetricSample& total
)
{
    return formatCapacity(
        used,
        total,
        MetricKey::GpuDedicatedMemoryUsedBytes,
        MetricKey::GpuDedicatedMemoryTotalBytes,
        true
    );
}

FormattedMetric MetricFormatter::formatByteRate(const MetricSample& sample)
{
    if (sample.availability() != Availability::Available) {
        return unavailableMetric(sample.availability());
    }
    if (!isRateKey(sample.key())
        || sample.unit() != Unit::BytesPerSecond
        || !sample.value()) {
        return temporaryMetric();
    }

    const double bytesPerSecond = *sample.value();
    if (!std::isfinite(bytesPerSecond)
        || bytesPerSecond < 0.0
        || std::signbit(bytesPerSecond)
        || bytesPerSecond > kMaximumByteRate) {
        return temporaryMetric();
    }

    const ByteScale scale = rateScale(bytesPerSecond);
    const std::wstring value = scale.factor == 1.0
        ? std::to_wstring(static_cast<long long>(std::round(bytesPerSecond)))
        : formatTenth(bytesPerSecond / scale.factor);
    return {value + L" " + scale.suffix + L"/s", L""};
}

std::wstring MetricFormatter::availabilityText(Availability availability)
{
    switch (availability) {
    case Availability::Available:
        return L"";
    case Availability::WarmingUp:
        return L"正在准备";
    case Availability::NotSupported:
        return L"不支持";
    case Availability::NotPresent:
        return L"未检测到";
    case Availability::PermissionDenied:
        return L"权限不足";
    case Availability::TemporarilyUnavailable:
        return L"暂时不可用";
    case Availability::TimedOut:
        return L"超时";
    case Availability::Stale:
        return L"数据已过期";
    case Availability::SamplingStopped:
        return L"采样已停止";
    }

    throw std::invalid_argument("unknown availability");
}

} // namespace resource_monitor
