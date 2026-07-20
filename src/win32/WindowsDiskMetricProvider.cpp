#include "win32/WindowsDiskMetricProvider.h"

#include "domain/ByteTelemetryLimits.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace resource_monitor::win32 {
namespace {

constexpr const char* kCapacitySource = "windows.get_disk_free_space_ex";
constexpr const char* kRateSource = "windows.pdh.logical_disk";

[[nodiscard]] NativeMetricStatus win32Status(std::uint32_t code) noexcept
{
    return {classifyDiskWin32Status(code), code};
}

[[nodiscard]] NativeMetricStatus pdhStatus(std::uint32_t code) noexcept
{
    return {classifyDiskPdhStatus(code), code};
}

[[nodiscard]] NativeMetricStatus invalidWin32Data() noexcept
{
    return {NativeMetricCategory::TemporaryFailure, ERROR_INVALID_DATA};
}

[[nodiscard]] NativeMetricStatus invalidPdhData() noexcept
{
    return {NativeMetricCategory::TemporaryFailure, PDH_INVALID_DATA};
}

[[nodiscard]] Availability availabilityFor(NativeMetricCategory category) noexcept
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

[[nodiscard]] MetricSample unavailable(
    MetricKey key,
    Unit unit,
    NativeMetricStatus status,
    const char* source,
    MetricSample::Timestamp timestamp
)
{
    return MetricSample::unavailable(
        key, unit, availabilityFor(status.category), source, timestamp);
}

[[nodiscard]] bool isAsciiDriveRoot(std::wstring_view root) noexcept
{
    if (root.size() != 3u || root[1] != L':' || root[2] != L'\\') {
        return false;
    }
    return (root[0] >= L'A' && root[0] <= L'Z')
        || (root[0] >= L'a' && root[0] <= L'z');
}

[[nodiscard]] std::wstring logicalDiskInstance(std::wstring_view root)
{
    wchar_t drive = root[0];
    if (drive >= L'a' && drive <= L'z') {
        drive = static_cast<wchar_t>(drive - L'a' + L'A');
    }
    return std::wstring{drive, L':'};
}

[[nodiscard]] bool isSuccessful(NativeMetricStatus status) noexcept
{
    return status.category == NativeMetricCategory::Success;
}

[[nodiscard]] bool validCounterStatus(std::uint32_t status) noexcept
{
    return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
}

[[nodiscard]] NativeMetricStatus formattedCounterFailure(
    std::uint32_t status
) noexcept
{
    const NativeMetricStatus mapped = pdhStatus(status);
    if (mapped.category == NativeMetricCategory::NotPresent
        || mapped.category == NativeMetricCategory::NotSupported
        || mapped.category == NativeMetricCategory::PermissionDenied) {
        return mapped;
    }
    return invalidPdhData();
}

[[nodiscard]] bool validRate(double value) noexcept
{
    return std::isfinite(value) && !std::signbit(value)
        && value <= kMaximumByteRate;
}

[[nodiscard]] PDH_HQUERY nativeQuery(PdhHandle query) noexcept
{
    return reinterpret_cast<PDH_HQUERY>(query);
}

[[nodiscard]] PDH_HCOUNTER nativeCounter(PdhHandle counter) noexcept
{
    return reinterpret_cast<PDH_HCOUNTER>(counter);
}

[[nodiscard]] LPWSTR mutableOrNull(std::wstring& value) noexcept
{
    return value.empty() ? nullptr : value.data();
}

class LocalQueryGuard final {
public:
    LocalQueryGuard(IPdhApi& api, PdhHandle query) noexcept
        : api_(&api), query_(query)
    {
    }

    ~LocalQueryGuard()
    {
        if (query_ != 0) {
            api_->closeQuery(query_);
        }
    }

    void release() noexcept
    {
        query_ = 0;
    }

private:
    IPdhApi* api_;
    PdhHandle query_;
};

class GetVolumePathNameCall final : public IVolumePathNameCall {
public:
    std::uint32_t call(
        const std::wstring& path,
        wchar_t* buffer,
        std::uint32_t characters
    ) noexcept override
    {
        SetLastError(ERROR_SUCCESS);
        if (GetVolumePathNameW(path.c_str(), buffer, characters) != FALSE) {
            return ERROR_SUCCESS;
        }
        const DWORD error = GetLastError();
        return error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error;
    }
};

} // namespace

NativeMetricCategory classifyDiskWin32Status(std::uint32_t nativeCode) noexcept
{
    switch (nativeCode) {
    case ERROR_SUCCESS:
        return NativeMetricCategory::Success;
    case ERROR_ACCESS_DENIED:
        return NativeMetricCategory::PermissionDenied;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
    case ERROR_NOT_READY:
        return NativeMetricCategory::NotPresent;
    default:
        return NativeMetricCategory::TemporaryFailure;
    }
}

NativeMetricCategory classifyDiskPdhStatus(std::uint32_t nativeCode) noexcept
{
    switch (nativeCode) {
    case ERROR_SUCCESS:
        return NativeMetricCategory::Success;
    case PDH_ACCESS_DENIED:
        return NativeMetricCategory::PermissionDenied;
    case PDH_CSTATUS_NO_OBJECT:
    case PDH_CSTATUS_NO_COUNTER:
    case PDH_CSTATUS_NO_COUNTERNAME:
    case PDH_CSTATUS_BAD_COUNTERNAME:
    case PDH_INVALID_PATH:
        return NativeMetricCategory::NotSupported;
    case PDH_CSTATUS_NO_INSTANCE:
        return NativeMetricCategory::NotPresent;
    default:
        return NativeMetricCategory::TemporaryFailure;
    }
}

SystemVolumeWin32Api::SystemVolumeWin32Api()
    : SystemVolumeWin32Api(std::make_unique<GetVolumePathNameCall>())
{
}

SystemVolumeWin32Api::SystemVolumeWin32Api(
    std::unique_ptr<IVolumePathNameCall> volumePathCall
)
    : volumePathCall_(std::move(volumePathCall))
{
    if (!volumePathCall_) {
        throw std::invalid_argument("system-volume API requires a volume-path call");
    }
}

NativeMetricStatus SystemVolumeWin32Api::systemWindowsDirectory(std::wstring& path)
{
    path.clear();
    UINT characters = GetSystemWindowsDirectoryW(nullptr, 0u);
    if (characters == 0u) {
        const DWORD error = GetLastError();
        return win32Status(error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error);
    }

    std::vector<wchar_t> buffer(static_cast<std::size_t>(characters) + 1u, L'\0');
    characters = GetSystemWindowsDirectoryW(
        buffer.data(), static_cast<UINT>(buffer.size()));
    if (characters == 0u) {
        const DWORD error = GetLastError();
        return win32Status(error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error);
    }
    if (characters >= buffer.size()) {
        buffer.assign(static_cast<std::size_t>(characters) + 1u, L'\0');
        characters = GetSystemWindowsDirectoryW(
            buffer.data(), static_cast<UINT>(buffer.size()));
        if (characters == 0u || characters >= buffer.size()) {
            const DWORD error = GetLastError();
            return win32Status(error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error);
        }
    }

    path.assign(buffer.data(), characters);
    return win32Status(ERROR_SUCCESS);
}

NativeMetricStatus SystemVolumeWin32Api::volumePathName(
    std::wstring_view path,
    std::wstring& volumeRoot
)
{
    volumeRoot.clear();
    const std::wstring terminatedPath(path);
    DWORD capacity = 64u;
    for (;;) {
        std::vector<wchar_t> buffer(capacity, L'\0');
        const std::uint32_t error = volumePathCall_->call(
            terminatedPath,
            buffer.data(),
            capacity
        );
        if (error == ERROR_SUCCESS) {
            volumeRoot.assign(buffer.data());
            if (!volumeRoot.empty() && volumeRoot.back() == L'\\') {
                return win32Status(ERROR_SUCCESS);
            }
        }

        const bool retryable = error == ERROR_SUCCESS
            || error == ERROR_MORE_DATA
            || error == ERROR_FILENAME_EXCED_RANGE;
        if (!retryable || capacity > 32768u) {
            return win32Status(error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error);
        }
        capacity *= 2u;
    }
}

Win32SystemVolumeIdentityGateway::Win32SystemVolumeIdentityGateway(
    std::unique_ptr<ISystemVolumeWin32Api> api
)
    : api_(std::move(api))
{
    if (!api_) {
        throw std::invalid_argument("system-volume identity gateway requires an API");
    }
}

SystemVolumeIdentityResult Win32SystemVolumeIdentityGateway::resolve()
{
    std::wstring windowsDirectory;
    auto status = api_->systemWindowsDirectory(windowsDirectory);
    if (!isSuccessful(status)) {
        return {status, std::nullopt};
    }
    if (windowsDirectory.empty()) {
        return {invalidWin32Data(), std::nullopt};
    }

    std::wstring volumeRoot;
    status = api_->volumePathName(windowsDirectory, volumeRoot);
    if (!isSuccessful(status)) {
        return {status, std::nullopt};
    }
    if (volumeRoot.empty()) {
        return {invalidWin32Data(), std::nullopt};
    }

    std::optional<std::wstring> instance;
    if (isAsciiDriveRoot(volumeRoot)) {
        instance = logicalDiskInstance(volumeRoot);
    }
    return {status, SystemVolumeIdentity{std::move(volumeRoot), std::move(instance)}};
}

NativeMetricStatus DiskSpaceWin32Api::diskFreeSpace(
    std::wstring_view volumeRoot,
    std::uint64_t& freeBytesAvailableToCaller,
    std::uint64_t& totalBytes,
    std::uint64_t& totalFreeBytes
)
{
    const std::wstring terminatedRoot(volumeRoot);
    ULARGE_INTEGER callerFree{};
    ULARGE_INTEGER total{};
    ULARGE_INTEGER totalFree{};
    if (GetDiskFreeSpaceExW(
            terminatedRoot.c_str(), &callerFree, &total, &totalFree) == FALSE) {
        const DWORD error = GetLastError();
        return win32Status(error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error);
    }

    freeBytesAvailableToCaller = callerFree.QuadPart;
    totalBytes = total.QuadPart;
    totalFreeBytes = totalFree.QuadPart;
    return win32Status(ERROR_SUCCESS);
}

Win32DiskSpaceGateway::Win32DiskSpaceGateway(
    std::unique_ptr<IDiskSpaceWin32Api> api
)
    : api_(std::move(api))
{
    if (!api_) {
        throw std::invalid_argument("disk-space gateway requires an API");
    }
}

DiskSpaceResult Win32DiskSpaceGateway::read(std::wstring_view volumeRoot)
{
    std::uint64_t callerFree = 0;
    DiskSpace space{};
    const auto status = api_->diskFreeSpace(
        volumeRoot, callerFree, space.totalBytes, space.totalFreeBytes);
    return {status, space};
}

NativeMetricStatus Win32PdhApi::openQuery(PdhHandle& query) noexcept
{
    PDH_HQUERY opened = nullptr;
    const PDH_STATUS status = PdhOpenQueryW(nullptr, 0, &opened);
    if (status == ERROR_SUCCESS) {
        query = reinterpret_cast<PdhHandle>(opened);
    }
    return pdhStatus(static_cast<std::uint32_t>(status));
}

NativeMetricStatus Win32PdhApi::makeCounterPath(
    const PdhCounterPathElements& elements,
    wchar_t* buffer,
    std::uint32_t& characters
)
{
    auto machineName = elements.machineName;
    auto objectName = elements.objectName;
    auto instanceName = elements.instanceName;
    auto parentInstance = elements.parentInstance;
    auto counterName = elements.counterName;
    PDH_COUNTER_PATH_ELEMENTS_W nativeElements{};
    nativeElements.szMachineName = mutableOrNull(machineName);
    nativeElements.szObjectName = mutableOrNull(objectName);
    nativeElements.szInstanceName = mutableOrNull(instanceName);
    nativeElements.szParentInstance = mutableOrNull(parentInstance);
    nativeElements.dwInstanceIndex = elements.instanceIndex;
    nativeElements.szCounterName = mutableOrNull(counterName);

    DWORD nativeCharacters = characters;
    const PDH_STATUS status = PdhMakeCounterPathW(
        &nativeElements, buffer, &nativeCharacters, 0u);
    characters = nativeCharacters;
    return pdhStatus(static_cast<std::uint32_t>(status));
}

NativeMetricStatus Win32PdhApi::addEnglishCounter(
    PdhHandle query,
    std::wstring_view path,
    PdhHandle& counter
)
{
    const std::wstring terminatedPath(path);
    PDH_HCOUNTER added = nullptr;
    const PDH_STATUS status = PdhAddEnglishCounterW(
        nativeQuery(query), terminatedPath.c_str(), 0, &added);
    if (status == ERROR_SUCCESS) {
        counter = reinterpret_cast<PdhHandle>(added);
    }
    return pdhStatus(static_cast<std::uint32_t>(status));
}

NativeMetricStatus Win32PdhApi::collectQueryData(PdhHandle query) noexcept
{
    return pdhStatus(static_cast<std::uint32_t>(PdhCollectQueryData(nativeQuery(query))));
}

PdhFormattedValue Win32PdhApi::formattedDouble(PdhHandle counter) noexcept
{
    DWORD type = 0;
    PDH_FMT_COUNTERVALUE value{};
    const PDH_STATUS status = PdhGetFormattedCounterValue(
        nativeCounter(counter), PDH_FMT_DOUBLE, &type, &value);
    return {
        pdhStatus(static_cast<std::uint32_t>(status)),
        value.CStatus,
        value.doubleValue,
    };
}

void Win32PdhApi::closeQuery(PdhHandle query) noexcept
{
    if (query != 0) {
        static_cast<void>(PdhCloseQuery(nativeQuery(query)));
    }
}

WindowsDiskMetricProvider::WindowsDiskMetricProvider()
    : WindowsDiskMetricProvider(
        std::make_unique<Win32SystemVolumeIdentityGateway>(
            std::make_unique<SystemVolumeWin32Api>()),
        std::make_unique<Win32DiskSpaceGateway>(
            std::make_unique<DiskSpaceWin32Api>()),
        std::make_unique<Win32PdhApi>())
{
}

WindowsDiskMetricProvider::WindowsDiskMetricProvider(
    std::unique_ptr<ISystemVolumeIdentityGateway> identityGateway,
    std::unique_ptr<IDiskSpaceGateway> spaceGateway,
    std::unique_ptr<IPdhApi> pdhApi
)
    : identityGateway_(std::move(identityGateway)),
      spaceGateway_(std::move(spaceGateway)),
      pdhApi_(std::move(pdhApi))
{
    if (!identityGateway_ || !spaceGateway_ || !pdhApi_) {
        throw std::invalid_argument("disk metric provider requires all gateways");
    }
}

WindowsDiskMetricProvider::~WindowsDiskMetricProvider()
{
    resetQuery();
}

void WindowsDiskMetricProvider::resetQuery() noexcept
{
    if (query_ != 0) {
        pdhApi_->closeQuery(query_);
    }
    query_ = 0;
    readCounter_ = 0;
    writeCounter_ = 0;
    queryInstance_.reset();
    hasRateBaseline_ = false;
}

DiskMetricBatch WindowsDiskMetricProvider::collect(MetricSample::Timestamp timestamp)
{
    auto identityResult = identityGateway_->resolve();
    if (!isSuccessful(identityResult.status) || !identityResult.identity
        || identityResult.identity->volumeRoot.empty()) {
        if (isSuccessful(identityResult.status)) {
            identityResult.status = invalidWin32Data();
        }
        resetQuery();
        return {{
            unavailable(MetricKey::DiskUsedBytes, Unit::Bytes,
                        identityResult.status, kCapacitySource, timestamp),
            unavailable(MetricKey::DiskTotalBytes, Unit::Bytes,
                        identityResult.status, kCapacitySource, timestamp),
            unavailable(MetricKey::DiskReadBytesPerSecond, Unit::BytesPerSecond,
                        identityResult.status, kRateSource, timestamp),
            unavailable(MetricKey::DiskWriteBytesPerSecond, Unit::BytesPerSecond,
                        identityResult.status, kRateSource, timestamp),
        }, identityResult.status, identityResult.status};
    }

    const auto& identity = *identityResult.identity;
    auto capacityStatus = NativeMetricStatus{NativeMetricCategory::Success, ERROR_SUCCESS};
    auto usedSample = unavailable(
        MetricKey::DiskUsedBytes, Unit::Bytes, invalidWin32Data(),
        kCapacitySource, timestamp);
    auto totalSample = unavailable(
        MetricKey::DiskTotalBytes, Unit::Bytes, invalidWin32Data(),
        kCapacitySource, timestamp);

    const auto capacityResult = spaceGateway_->read(identity.volumeRoot);
    capacityStatus = capacityResult.status;
    if (isSuccessful(capacityStatus)) {
        if (capacityResult.space.totalBytes == 0u
            || capacityResult.space.totalFreeBytes > capacityResult.space.totalBytes) {
            capacityStatus = invalidWin32Data();
            usedSample = unavailable(MetricKey::DiskUsedBytes, Unit::Bytes,
                                     capacityStatus, kCapacitySource, timestamp);
            totalSample = unavailable(MetricKey::DiskTotalBytes, Unit::Bytes,
                                      capacityStatus, kCapacitySource, timestamp);
        } else {
            const auto used = capacityResult.space.totalBytes
                - capacityResult.space.totalFreeBytes;
            usedSample = MetricSample::available(
                MetricKey::DiskUsedBytes, static_cast<double>(used), Unit::Bytes,
                kCapacitySource, timestamp);
            totalSample = MetricSample::available(
                MetricKey::DiskTotalBytes,
                static_cast<double>(capacityResult.space.totalBytes), Unit::Bytes,
                kCapacitySource, timestamp);
        }
    } else {
        usedSample = unavailable(MetricKey::DiskUsedBytes, Unit::Bytes,
                                 capacityStatus, kCapacitySource, timestamp);
        totalSample = unavailable(MetricKey::DiskTotalBytes, Unit::Bytes,
                                  capacityStatus, kCapacitySource, timestamp);
    }

    NativeMetricStatus rateStatus{};
    auto readSample = unavailable(
        MetricKey::DiskReadBytesPerSecond, Unit::BytesPerSecond,
        invalidPdhData(), kRateSource, timestamp);
    auto writeSample = unavailable(
        MetricKey::DiskWriteBytesPerSecond, Unit::BytesPerSecond,
        invalidPdhData(), kRateSource, timestamp);

    const auto rateUnavailable = [&](NativeMetricStatus status) {
        rateStatus = status;
        readSample = unavailable(MetricKey::DiskReadBytesPerSecond,
                                 Unit::BytesPerSecond, status, kRateSource, timestamp);
        writeSample = unavailable(MetricKey::DiskWriteBytesPerSecond,
                                  Unit::BytesPerSecond, status, kRateSource, timestamp);
    };

    if (!identity.logicalDiskInstance) {
        resetQuery();
        rateUnavailable({NativeMetricCategory::NotSupported, ERROR_SUCCESS});
    } else {
        const auto& instance = *identity.logicalDiskInstance;
        if (query_ != 0 && queryInstance_ != instance) {
            resetQuery();
        }

        const auto failRate = [&](NativeMetricStatus status) {
            resetQuery();
            rateUnavailable(status);
        };

        const auto buildPath = [&](std::wstring counterName, std::wstring& path) {
            const PdhCounterPathElements elements{
                L"", L"LogicalDisk", instance, L"",
                (std::numeric_limits<std::uint32_t>::max)(),
                std::move(counterName),
            };
            std::uint32_t characters = 0;
            auto status = pdhApi_->makeCounterPath(elements, nullptr, characters);
            if (status.nativeCode != PDH_MORE_DATA || characters == 0u) {
                return isSuccessful(status) ? invalidPdhData() : status;
            }

            std::vector<wchar_t> buffer(characters, L'\0');
            status = pdhApi_->makeCounterPath(elements, buffer.data(), characters);
            if (!isSuccessful(status)) {
                return status;
            }
            const auto terminator = std::find(buffer.cbegin(), buffer.cend(), L'\0');
            if (terminator == buffer.cend()) {
                return invalidPdhData();
            }
            path.assign(buffer.cbegin(), terminator);
            return path.empty() ? invalidPdhData() : status;
        };

        if (query_ == 0) {
            PdhHandle newQuery = 0;
            PdhHandle newReadCounter = 0;
            PdhHandle newWriteCounter = 0;
            auto status = pdhApi_->openQuery(newQuery);
            if (!isSuccessful(status) || newQuery == 0) {
                rateUnavailable(isSuccessful(status) ? invalidPdhData() : status);
            } else {
                LocalQueryGuard queryGuard(*pdhApi_, newQuery);
                std::optional<std::wstring> committedInstance(instance);
                std::wstring readPath;
                status = buildPath(L"Disk Read Bytes/sec", readPath);
                if (isSuccessful(status)) {
                    status = pdhApi_->addEnglishCounter(
                        newQuery, readPath, newReadCounter);
                    if (isSuccessful(status) && newReadCounter == 0) {
                        status = invalidPdhData();
                    }
                }

                std::wstring writePath;
                if (isSuccessful(status)) {
                    status = buildPath(L"Disk Write Bytes/sec", writePath);
                }
                if (isSuccessful(status)) {
                    status = pdhApi_->addEnglishCounter(
                        newQuery, writePath, newWriteCounter);
                    if (isSuccessful(status) && newWriteCounter == 0) {
                        status = invalidPdhData();
                    }
                }

                if (!isSuccessful(status)) {
                    rateUnavailable(status);
                } else {
                    query_ = newQuery;
                    readCounter_ = newReadCounter;
                    writeCounter_ = newWriteCounter;
                    queryInstance_ = std::move(committedInstance);
                    queryGuard.release();
                }
            }
        }

        if (query_ != 0) {
            auto status = pdhApi_->collectQueryData(query_);
            if (!isSuccessful(status)) {
                failRate(status);
            } else if (!hasRateBaseline_) {
                hasRateBaseline_ = true;
                rateUnavailable({NativeMetricCategory::WarmingUp, ERROR_SUCCESS});
            } else {
                const auto read = pdhApi_->formattedDouble(readCounter_);
                if (!isSuccessful(read.status)) {
                    failRate(read.status);
                } else {
                    const auto write = pdhApi_->formattedDouble(writeCounter_);
                    if (!isSuccessful(write.status)) {
                        failRate(write.status);
                    } else if (!validCounterStatus(read.counterStatus)) {
                        failRate(formattedCounterFailure(read.counterStatus));
                    } else if (!validCounterStatus(write.counterStatus)) {
                        failRate(formattedCounterFailure(write.counterStatus));
                    } else if (!validRate(read.value) || !validRate(write.value)) {
                        failRate(invalidPdhData());
                    } else {
                        rateStatus = {NativeMetricCategory::Success, ERROR_SUCCESS};
                        readSample = MetricSample::available(
                            MetricKey::DiskReadBytesPerSecond, read.value,
                            Unit::BytesPerSecond, kRateSource, timestamp);
                        writeSample = MetricSample::available(
                            MetricKey::DiskWriteBytesPerSecond, write.value,
                            Unit::BytesPerSecond, kRateSource, timestamp);
                    }
                }
            }
        }
    }

    return {{
        std::move(usedSample),
        std::move(totalSample),
        std::move(readSample),
        std::move(writeSample),
    }, capacityStatus, rateStatus};
}

} // namespace resource_monitor::win32
