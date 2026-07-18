#pragma once

#include "domain/MetricSample.h"
#include "win32/NativeMetricStatus.h"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace resource_monitor::win32 {

[[nodiscard]] NativeMetricCategory classifyDiskWin32Status(
    std::uint32_t nativeCode
) noexcept;
[[nodiscard]] NativeMetricCategory classifyDiskPdhStatus(
    std::uint32_t nativeCode
) noexcept;

class ISystemVolumeWin32Api {
public:
    virtual ~ISystemVolumeWin32Api() = default;

    [[nodiscard]] virtual NativeMetricStatus systemWindowsDirectory(
        std::wstring& path
    ) = 0;
    [[nodiscard]] virtual NativeMetricStatus volumePathName(
        std::wstring_view path,
        std::wstring& volumeRoot
    ) = 0;
};

class IVolumePathNameCall {
public:
    virtual ~IVolumePathNameCall() = default;
    [[nodiscard]] virtual std::uint32_t call(
        const std::wstring& path,
        wchar_t* buffer,
        std::uint32_t characters
    ) noexcept = 0;
};

class SystemVolumeWin32Api final : public ISystemVolumeWin32Api {
public:
    SystemVolumeWin32Api();
    explicit SystemVolumeWin32Api(std::unique_ptr<IVolumePathNameCall> volumePathCall);

    [[nodiscard]] NativeMetricStatus systemWindowsDirectory(
        std::wstring& path
    ) override;
    [[nodiscard]] NativeMetricStatus volumePathName(
        std::wstring_view path,
        std::wstring& volumeRoot
    ) override;

private:
    std::unique_ptr<IVolumePathNameCall> volumePathCall_;
};

struct SystemVolumeIdentity final {
    std::wstring volumeRoot;
    std::optional<std::wstring> logicalDiskInstance;
};

struct SystemVolumeIdentityResult final {
    NativeMetricStatus status;
    std::optional<SystemVolumeIdentity> identity;
};

class ISystemVolumeIdentityGateway {
public:
    virtual ~ISystemVolumeIdentityGateway() = default;
    [[nodiscard]] virtual SystemVolumeIdentityResult resolve() = 0;
};

class Win32SystemVolumeIdentityGateway final : public ISystemVolumeIdentityGateway {
public:
    explicit Win32SystemVolumeIdentityGateway(
        std::unique_ptr<ISystemVolumeWin32Api> api
    );

    [[nodiscard]] SystemVolumeIdentityResult resolve() override;

private:
    std::unique_ptr<ISystemVolumeWin32Api> api_;
};

class IDiskSpaceWin32Api {
public:
    virtual ~IDiskSpaceWin32Api() = default;

    [[nodiscard]] virtual NativeMetricStatus diskFreeSpace(
        std::wstring_view volumeRoot,
        std::uint64_t& freeBytesAvailableToCaller,
        std::uint64_t& totalBytes,
        std::uint64_t& totalFreeBytes
    ) = 0;
};

class DiskSpaceWin32Api final : public IDiskSpaceWin32Api {
public:
    [[nodiscard]] NativeMetricStatus diskFreeSpace(
        std::wstring_view volumeRoot,
        std::uint64_t& freeBytesAvailableToCaller,
        std::uint64_t& totalBytes,
        std::uint64_t& totalFreeBytes
    ) override;
};

struct DiskSpace final {
    std::uint64_t totalBytes = 0;
    std::uint64_t totalFreeBytes = 0;
};

struct DiskSpaceResult final {
    NativeMetricStatus status;
    DiskSpace space;
};

class IDiskSpaceGateway {
public:
    virtual ~IDiskSpaceGateway() = default;
    [[nodiscard]] virtual DiskSpaceResult read(std::wstring_view volumeRoot) = 0;
};

class Win32DiskSpaceGateway final : public IDiskSpaceGateway {
public:
    explicit Win32DiskSpaceGateway(std::unique_ptr<IDiskSpaceWin32Api> api);

    [[nodiscard]] DiskSpaceResult read(std::wstring_view volumeRoot) override;

private:
    std::unique_ptr<IDiskSpaceWin32Api> api_;
};

using PdhHandle = std::uintptr_t;

struct PdhCounterPathElements final {
    std::wstring machineName;
    std::wstring objectName;
    std::wstring instanceName;
    std::wstring parentInstance;
    std::uint32_t instanceIndex = (std::numeric_limits<std::uint32_t>::max)();
    std::wstring counterName;
};

struct PdhFormattedValue final {
    NativeMetricStatus status;
    std::uint32_t counterStatus = 0;
    double value = 0.0;
};

class IPdhApi {
public:
    virtual ~IPdhApi() = default;

    [[nodiscard]] virtual NativeMetricStatus openQuery(PdhHandle& query) noexcept = 0;
    [[nodiscard]] virtual NativeMetricStatus makeCounterPath(
        const PdhCounterPathElements& elements,
        wchar_t* buffer,
        std::uint32_t& characters
    ) = 0;
    [[nodiscard]] virtual NativeMetricStatus addEnglishCounter(
        PdhHandle query,
        std::wstring_view path,
        PdhHandle& counter
    ) = 0;
    [[nodiscard]] virtual NativeMetricStatus collectQueryData(
        PdhHandle query
    ) noexcept = 0;
    [[nodiscard]] virtual PdhFormattedValue formattedDouble(
        PdhHandle counter
    ) noexcept = 0;
    virtual void closeQuery(PdhHandle query) noexcept = 0;
};

class Win32PdhApi final : public IPdhApi {
public:
    [[nodiscard]] NativeMetricStatus openQuery(PdhHandle& query) noexcept override;
    [[nodiscard]] NativeMetricStatus makeCounterPath(
        const PdhCounterPathElements& elements,
        wchar_t* buffer,
        std::uint32_t& characters
    ) override;
    [[nodiscard]] NativeMetricStatus addEnglishCounter(
        PdhHandle query,
        std::wstring_view path,
        PdhHandle& counter
    ) override;
    [[nodiscard]] NativeMetricStatus collectQueryData(
        PdhHandle query
    ) noexcept override;
    [[nodiscard]] PdhFormattedValue formattedDouble(
        PdhHandle counter
    ) noexcept override;
    void closeQuery(PdhHandle query) noexcept override;
};

struct DiskMetricBatch final {
    std::array<MetricSample, 4> samples;
    NativeMetricStatus capacityDiagnostic;
    NativeMetricStatus rateDiagnostic;
};

class IDiskMetricProvider {
public:
    virtual ~IDiskMetricProvider() = default;
    [[nodiscard]] virtual DiskMetricBatch collect(MetricSample::Timestamp timestamp) = 0;
};

class WindowsDiskMetricProvider final : public IDiskMetricProvider {
public:
    WindowsDiskMetricProvider();
    WindowsDiskMetricProvider(
        std::unique_ptr<ISystemVolumeIdentityGateway> identityGateway,
        std::unique_ptr<IDiskSpaceGateway> spaceGateway,
        std::unique_ptr<IPdhApi> pdhApi
    );
    ~WindowsDiskMetricProvider() override;

    WindowsDiskMetricProvider(const WindowsDiskMetricProvider&) = delete;
    WindowsDiskMetricProvider& operator=(const WindowsDiskMetricProvider&) = delete;

    [[nodiscard]] DiskMetricBatch collect(MetricSample::Timestamp timestamp) override;

private:
    void resetQuery() noexcept;

    std::unique_ptr<ISystemVolumeIdentityGateway> identityGateway_;
    std::unique_ptr<IDiskSpaceGateway> spaceGateway_;
    std::unique_ptr<IPdhApi> pdhApi_;
    PdhHandle query_ = 0;
    PdhHandle readCounter_ = 0;
    PdhHandle writeCounter_ = 0;
    std::optional<std::wstring> queryInstance_;
    bool hasRateBaseline_ = false;
};

} // namespace resource_monitor::win32
