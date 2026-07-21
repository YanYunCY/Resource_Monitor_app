#include "win32/SmokeProtocol.h"

#include <shellapi.h>

#include <algorithm>
#include <cwctype>
#include <limits>
#include <stdexcept>
#include <vector>

namespace resource_monitor::win32::smoke {
namespace {

constexpr std::wstring_view kSmokeFlag = L"--smoke-test";
constexpr std::wstring_view kTokenPrefix = L"--smoke-token=";
constexpr std::wstring_view kMappingPrefix = L"Local\\ResourceMonitor.Smoke.";
constexpr std::wstring_view kHostPrefix = L"Resource Monitor Smoke ";

class LocalArguments final {
public:
    explicit LocalArguments(const wchar_t* commandLine)
    {
        const wchar_t* source = commandLine == nullptr ? L"" : commandLine;
        std::wstring complete = L"ResourceMonitor.exe ";
        complete.append(source);
        arguments_ = CommandLineToArgvW(complete.c_str(), &count_);
    }

    ~LocalArguments()
    {
        if (arguments_ != nullptr) {
            LocalFree(arguments_);
        }
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return arguments_ != nullptr && count_ >= 1;
    }

    [[nodiscard]] int count() const noexcept
    {
        return count_;
    }

    [[nodiscard]] const wchar_t* operator[](int index) const noexcept
    {
        return arguments_[index];
    }

private:
    LPWSTR* arguments_ = nullptr;
    int count_ = 0;
};

} // namespace

ParseResult parseCommandLine(const wchar_t* commandLine)
{
    LocalArguments arguments(commandLine);
    if (!arguments.valid()) {
        return {ParseStatus::Invalid, {}};
    }

    bool smokeRequested = false;
    bool tokenSeen = false;
    std::wstring token;

    for (int index = 1; index < arguments.count(); ++index) {
        const std::wstring_view argument(arguments[index]);
        if (argument == kSmokeFlag) {
            if (smokeRequested) {
                return {ParseStatus::Invalid, {}};
            }
            smokeRequested = true;
            continue;
        }
        if (argument.starts_with(kTokenPrefix)) {
            if (tokenSeen) {
                return {ParseStatus::Invalid, {}};
            }
            tokenSeen = true;
            token.assign(argument.substr(kTokenPrefix.size()));
            continue;
        }
        if (argument.starts_with(L"--smoke-")) {
            return {ParseStatus::Invalid, {}};
        }
    }

    if (!smokeRequested && !tokenSeen) {
        return {ParseStatus::Disabled, {}};
    }
    if (!smokeRequested || !tokenSeen || !isValidToken(token)) {
        return {ParseStatus::Invalid, {}};
    }

    Configuration configuration;
    configuration.token = token;
    configuration.mappingName = makeMappingName(token);
    configuration.hostWindowName = makeHostWindowName(token);
    configuration.cookie = deriveCookie(token);
    return {ParseStatus::Enabled, std::move(configuration)};
}

bool isValidToken(std::wstring_view token) noexcept
{
    return !token.empty()
        && token.size() <= kMaximumTokenLength
        && std::all_of(token.begin(), token.end(), [](wchar_t character) {
               return (character >= L'0' && character <= L'9')
                   || (character >= L'a' && character <= L'f')
                   || (character >= L'A' && character <= L'F');
           });
}

std::uint32_t deriveCookie(std::wstring_view token) noexcept
{
    std::uint32_t hash = 2166136261U;
    for (const wchar_t character : token) {
        hash ^= static_cast<std::uint32_t>(character);
        hash *= 16777619U;
    }
    return hash == 0U ? 1U : hash;
}

std::wstring makeMappingName(std::wstring_view token)
{
    if (!isValidToken(token)) {
        throw std::invalid_argument("invalid smoke token");
    }
    std::wstring name(kMappingPrefix);
    name.append(token);
    return name;
}

std::wstring makeHostWindowName(std::wstring_view token)
{
    if (!isValidToken(token)) {
        throw std::invalid_argument("invalid smoke token");
    }
    std::wstring name(kHostPrefix);
    name.append(token);
    return name;
}

void copyMetricText(
    std::wstring_view source,
    std::array<wchar_t, kMetricTextLength>& destination
) noexcept
{
    destination.fill(L'\0');
    const std::size_t length = (std::min)(source.size(), destination.size() - 1U);
    std::copy_n(source.begin(), length, destination.begin());
}

void copyDisplayMetrics(
    const MonitorDisplayState& display,
    SharedState& destination
) noexcept
{
    copyMetricText(display.cpuUsage.valueText, destination.cpuUsageValue);
    copyMetricText(display.cpuUsage.statusText, destination.cpuUsageStatus);
    copyMetricText(display.memoryUsage.valueText, destination.memoryUsageValue);
    copyMetricText(display.memoryUsage.statusText, destination.memoryUsageStatus);
    copyMetricText(display.cpuTemperature.valueText, destination.cpuTemperatureValue);
    copyMetricText(display.cpuTemperature.statusText, destination.cpuTemperatureStatus);
    copyMetricText(
        display.systemDiskCapacity.valueText,
        destination.systemDiskCapacityValue
    );
    copyMetricText(
        display.systemDiskCapacity.statusText,
        destination.systemDiskCapacityStatus
    );
    copyMetricText(display.diskReadRate.valueText, destination.diskReadRateValue);
    copyMetricText(display.diskReadRate.statusText, destination.diskReadRateStatus);
    copyMetricText(display.diskWriteRate.valueText, destination.diskWriteRateValue);
    copyMetricText(display.diskWriteRate.statusText, destination.diskWriteRateStatus);
    copyMetricText(
        display.networkReceiveRate.valueText,
        destination.networkReceiveRateValue
    );
    copyMetricText(
        display.networkReceiveRate.statusText,
        destination.networkReceiveRateStatus
    );
    copyMetricText(display.networkSendRate.valueText, destination.networkSendRateValue);
    copyMetricText(display.networkSendRate.statusText, destination.networkSendRateStatus);
    copyMetricText(display.gpuUsage.valueText, destination.gpuUsageValue);
    copyMetricText(display.gpuUsage.statusText, destination.gpuUsageStatus);
    copyMetricText(
        display.gpuDedicatedMemory.valueText,
        destination.gpuDedicatedMemoryValue
    );
    copyMetricText(
        display.gpuDedicatedMemory.statusText,
        destination.gpuDedicatedMemoryStatus
    );
}

} // namespace resource_monitor::win32::smoke
