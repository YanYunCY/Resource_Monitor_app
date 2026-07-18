#include "TestSupport.h"
#include "win32/WindowsDiskMetricProvider.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using resource_monitor::Availability;
using resource_monitor::MetricKey;
using resource_monitor::MetricSample;
using resource_monitor::Unit;
using namespace resource_monitor::win32;

constexpr std::uint32_t kSuccess = 0u;
constexpr std::uint32_t kFileNotFound = 2u;
constexpr std::uint32_t kPathNotFound = 3u;
constexpr std::uint32_t kAccessDenied = 5u;
constexpr std::uint32_t kInvalidData = 13u;
constexpr std::uint32_t kInvalidDrive = 15u;
constexpr std::uint32_t kNotReady = 21u;
constexpr std::uint32_t kTemporaryFailure = 31u;
constexpr std::uint32_t kPdhValidData = 0x00000000u;
constexpr std::uint32_t kPdhNewData = 0x00000001u;
constexpr std::uint32_t kPdhNoInstance = 0x800007D1u;
constexpr std::uint32_t kPdhMoreData = 0x800007D2u;
constexpr std::uint32_t kPdhNoObject = 0xC0000BB8u;
constexpr std::uint32_t kPdhNoCounter = 0xC0000BB9u;
constexpr std::uint32_t kPdhNoCounterName = 0xC0000BBFu;
constexpr std::uint32_t kPdhBadCounterName = 0xC0000BC0u;
constexpr std::uint32_t kPdhInvalidPath = 0xC0000BC4u;
constexpr std::uint32_t kPdhInvalidData = 0xC0000BC6u;
constexpr std::uint32_t kPdhAccessDenied = 0xC0000BDBu;
constexpr double kMaximumRate = 9999.9 * 1024.0 * 1024.0 * 1024.0;
const auto kTimestamp = MetricSample::Timestamp{};

[[nodiscard]] NativeMetricStatus ok() noexcept
{
    return {NativeMetricCategory::Success, kSuccess};
}

[[nodiscard]] NativeMetricStatus error(
    NativeMetricCategory category,
    std::uint32_t code
) noexcept
{
    return {category, code};
}

[[nodiscard]] SystemVolumeIdentityResult identity(
    std::wstring root,
    std::optional<std::wstring> instance
)
{
    return {ok(), SystemVolumeIdentity{std::move(root), std::move(instance)}};
}

class FakeSystemVolumeApi final : public ISystemVolumeWin32Api {
public:
    NativeMetricStatus systemWindowsDirectory(std::wstring& path) noexcept override
    {
        ++windowsCalls;
        path = windowsDirectory;
        return windowsStatus;
    }

    NativeMetricStatus volumePathName(
        std::wstring_view input,
        std::wstring& root
    ) noexcept override
    {
        ++volumeCalls;
        volumeInput = input;
        root = volumeRoot;
        return volumeStatus;
    }

    NativeMetricStatus windowsStatus{ok()};
    NativeMetricStatus volumeStatus{ok()};
    std::wstring windowsDirectory{L"D:\\Windows"};
    std::wstring volumeRoot{L"D:\\"};
    std::wstring volumeInput;
    std::size_t windowsCalls{0};
    std::size_t volumeCalls{0};
};

class ScriptedVolumePathNameCall final : public IVolumePathNameCall {
public:
    std::uint32_t call(
        const std::wstring&,
        wchar_t* buffer,
        std::uint32_t characters
    ) noexcept override
    {
        capacities.push_back(characters);
        if (capacities.size() == 1u) {
            return 206u;
        }
        if (capacities.size() == 2u) {
            std::copy_n(root.begin(), root.size() - 1u, buffer);
            buffer[root.size() - 1u] = L'\0';
            return kSuccess;
        }
        std::copy(root.begin(), root.end(), buffer);
        buffer[root.size()] = L'\0';
        return kSuccess;
    }

    std::wstring root = L"D:\\A-very-long-system-volume-mount-point-that-exceeds-sixty-four-characters\\";
    std::vector<std::uint32_t> capacities;
};

class FakeDiskSpaceApi final : public IDiskSpaceWin32Api {
public:
    NativeMetricStatus diskFreeSpace(
        std::wstring_view root,
        std::uint64_t& callerFree,
        std::uint64_t& total,
        std::uint64_t& totalFree
    ) noexcept override
    {
        input = root;
        callerFree = freeForCaller;
        total = totalBytes;
        totalFree = totalFreeBytes;
        return status;
    }

    NativeMetricStatus status{ok()};
    std::uint64_t freeForCaller{1};
    std::uint64_t totalBytes{1000};
    std::uint64_t totalFreeBytes{400};
    std::wstring input;
};

class ScriptedIdentityGateway final : public ISystemVolumeIdentityGateway {
public:
    explicit ScriptedIdentityGateway(std::vector<SystemVolumeIdentityResult> results)
        : results_(std::move(results))
    {
    }

    SystemVolumeIdentityResult resolve() noexcept override
    {
        test::require(!results_.empty(), "identity script must not be empty");
        const auto& result = results_[std::min(index_, results_.size() - 1u)];
        ++index_;
        return result;
    }

private:
    std::vector<SystemVolumeIdentityResult> results_;
    std::size_t index_{0};
};

class ScriptedSpaceGateway final : public IDiskSpaceGateway {
public:
    explicit ScriptedSpaceGateway(std::vector<DiskSpaceResult> results)
        : results_(std::move(results))
    {
    }

    DiskSpaceResult read(std::wstring_view root) noexcept override
    {
        roots.emplace_back(root);
        test::require(!results_.empty(), "capacity script must not be empty");
        const auto& result = results_[std::min(index_, results_.size() - 1u)];
        ++index_;
        return result;
    }

    std::vector<std::wstring> roots;

private:
    std::vector<DiskSpaceResult> results_;
    std::size_t index_{0};
};

struct PathCall {
    PdhCounterPathElements elements;
    bool nullBuffer{false};
    std::uint32_t suppliedCharacters{0};
};

class ScriptedPdhApi final : public IPdhApi {
public:
    NativeMetricStatus openQuery(PdhHandle& query) noexcept override
    {
        ++openCalls;
        const auto status = pop(openResults);
        if (status.category == NativeMetricCategory::Success) {
            query = nextQuery++;
            opened.push_back(query);
        }
        return status;
    }

    NativeMetricStatus makeCounterPath(
        const PdhCounterPathElements& elements,
        wchar_t* buffer,
        std::uint32_t& characters
    ) override
    {
        ++makePathCalls;
        if (throwOnPathCall && makePathCalls == *throwOnPathCall) {
            throw std::bad_alloc{};
        }
        pathCalls.push_back({elements, buffer == nullptr, characters});
        const auto status = pop(pathResults);
        if (status.category != NativeMetricCategory::Success
            && status.nativeCode != kPdhMoreData) {
            return status;
        }

        const auto path = L"\\LogicalDisk(" + elements.instanceName + L")\\"
            + elements.counterName;
        const auto required = static_cast<std::uint32_t>(path.size() + 1u);
        if (buffer == nullptr) {
            test::require(characters == 0u, "PDH sizing call must start with zero size");
            characters = required;
            return error(NativeMetricCategory::TemporaryFailure, kPdhMoreData);
        }
        test::require(characters == required,
                      "PDH fill size must include the string terminator");
        std::copy(path.begin(), path.end(), buffer);
        buffer[path.size()] = L'\0';
        return ok();
    }

    NativeMetricStatus addEnglishCounter(
        PdhHandle query,
        std::wstring_view path,
        PdhHandle& counter
    ) noexcept override
    {
        addQueries.push_back(query);
        addPaths.emplace_back(path);
        const auto status = pop(addResults);
        if (status.category == NativeMetricCategory::Success) {
            counter = nextCounter++;
            counters.push_back(counter);
        }
        return status;
    }

    NativeMetricStatus collectQueryData(PdhHandle query) noexcept override
    {
        collects.push_back(query);
        return pop(collectResults);
    }

    PdhFormattedValue formattedDouble(PdhHandle counter) noexcept override
    {
        formats.push_back(counter);
        if (formattedResults.empty()) {
            return {ok(), kPdhValidData, 0.0};
        }
        const auto result = formattedResults.front();
        formattedResults.pop_front();
        return result;
    }

    void closeQuery(PdhHandle query) noexcept override
    {
        closes.push_back(query);
        closeLog->push_back(query);
    }

    std::deque<NativeMetricStatus> openResults;
    std::deque<NativeMetricStatus> pathResults;
    std::deque<NativeMetricStatus> addResults;
    std::deque<NativeMetricStatus> collectResults;
    std::deque<PdhFormattedValue> formattedResults;
    std::optional<std::size_t> throwOnPathCall;
    std::size_t makePathCalls{0};
    std::size_t openCalls{0};
    std::vector<PdhHandle> opened;
    std::vector<PathCall> pathCalls;
    std::vector<PdhHandle> addQueries;
    std::vector<std::wstring> addPaths;
    std::vector<PdhHandle> counters;
    std::vector<PdhHandle> collects;
    std::vector<PdhHandle> formats;
    std::vector<PdhHandle> closes;
    std::shared_ptr<std::vector<PdhHandle>> closeLog{
        std::make_shared<std::vector<PdhHandle>>()};

private:
    static NativeMetricStatus pop(std::deque<NativeMetricStatus>& values) noexcept
    {
        if (values.empty()) {
            return ok();
        }
        const auto value = values.front();
        values.pop_front();
        return value;
    }

    PdhHandle nextQuery{1};
    PdhHandle nextCounter{101};
};

struct Fixture {
    Fixture(
        std::vector<SystemVolumeIdentityResult> identities = {
            identity(L"D:\\", L"D:")},
        std::vector<DiskSpaceResult> spaces = {
            {ok(), DiskSpace{1000u, 400u}}})
    {
        auto identityGateway = std::make_unique<ScriptedIdentityGateway>(
            std::move(identities));
        auto spaceGateway = std::make_unique<ScriptedSpaceGateway>(std::move(spaces));
        auto pdh = std::make_unique<ScriptedPdhApi>();
        space = spaceGateway.get();
        api = pdh.get();
        provider = std::make_unique<WindowsDiskMetricProvider>(
            std::move(identityGateway), std::move(spaceGateway), std::move(pdh));
    }

    ScriptedSpaceGateway* space{nullptr};
    ScriptedPdhApi* api{nullptr};
    std::unique_ptr<WindowsDiskMetricProvider> provider;
};

void requireSample(
    const MetricSample& sample,
    MetricKey key,
    Unit unit,
    Availability availability,
    std::optional<double> value = std::nullopt
)
{
    test::require(sample.key() == key && sample.unit() == unit,
                  "disk batch sample key/unit must match its fixed slot");
    test::require(sample.availability() == availability,
                  "disk batch availability must match its source group");
    test::require(sample.timestamp() == kTimestamp, "provider must preserve timestamp");
    test::require(
        sample.source() == (unit == Unit::Bytes
            ? "windows.get_disk_free_space_ex"
            : "windows.pdh.logical_disk"),
        "disk sample source must match its capacity or rate provider"
    );
    test::require(sample.value().has_value() == value.has_value(),
                  "only available disk samples carry values");
    if (value) {
        test::require(*sample.value() == *value, "available disk value must match");
    }
}

void requireCapacity(
    const DiskMetricBatch& batch,
    Availability availability,
    std::optional<double> used = std::nullopt,
    std::optional<double> total = std::nullopt
)
{
    requireSample(batch.samples[0], MetricKey::DiskUsedBytes, Unit::Bytes,
                  availability, used);
    requireSample(batch.samples[1], MetricKey::DiskTotalBytes, Unit::Bytes,
                  availability, total);
}

void requireRates(
    const DiskMetricBatch& batch,
    Availability availability,
    std::optional<double> read = std::nullopt,
    std::optional<double> write = std::nullopt
)
{
    requireSample(batch.samples[2], MetricKey::DiskReadBytesPerSecond,
                  Unit::BytesPerSecond, availability, read);
    requireSample(batch.samples[3], MetricKey::DiskWriteBytesPerSecond,
                  Unit::BytesPerSecond, availability, write);
}

void testNativeMappingsAndSdkFreeGateways()
{
    const std::array win32Cases{
        std::pair{kSuccess, NativeMetricCategory::Success},
        std::pair{kAccessDenied, NativeMetricCategory::PermissionDenied},
        std::pair{kFileNotFound, NativeMetricCategory::NotPresent},
        std::pair{kPathNotFound, NativeMetricCategory::NotPresent},
        std::pair{kInvalidDrive, NativeMetricCategory::NotPresent},
        std::pair{kNotReady, NativeMetricCategory::NotPresent},
        std::pair{kTemporaryFailure, NativeMetricCategory::TemporaryFailure},
    };
    for (const auto& [code, category] : win32Cases) {
        test::require(classifyDiskWin32Status(code) == category,
                      "Win32 disk status mapping must be exact");
    }
    const std::array pdhCases{
        std::pair{kSuccess, NativeMetricCategory::Success},
        std::pair{kPdhAccessDenied, NativeMetricCategory::PermissionDenied},
        std::pair{kPdhNoObject, NativeMetricCategory::NotSupported},
        std::pair{kPdhNoCounter, NativeMetricCategory::NotSupported},
        std::pair{kPdhNoCounterName, NativeMetricCategory::NotSupported},
        std::pair{kPdhBadCounterName, NativeMetricCategory::NotSupported},
        std::pair{kPdhInvalidPath, NativeMetricCategory::NotSupported},
        std::pair{kPdhNoInstance, NativeMetricCategory::NotPresent},
        std::pair{kPdhInvalidData, NativeMetricCategory::TemporaryFailure},
    };
    for (const auto& [code, category] : pdhCases) {
        test::require(classifyDiskPdhStatus(code) == category,
                      "PDH disk status mapping must be exact");
    }

    auto systemApi = std::make_unique<FakeSystemVolumeApi>();
    auto* systemApiView = systemApi.get();
    Win32SystemVolumeIdentityGateway identityGateway(std::move(systemApi));
    const auto resolved = identityGateway.resolve();
    test::require(resolved.status.category == NativeMetricCategory::Success
                      && resolved.identity->volumeRoot == L"D:\\"
                      && resolved.identity->logicalDiskInstance == L"D:",
                  "non-C drive root must resolve to the matching LogicalDisk instance");
    test::require(systemApiView->windowsCalls == 1u && systemApiView->volumeCalls == 1u
                      && systemApiView->volumeInput == L"D:\\Windows",
                  "resolution must be GetSystemWindowsDirectoryW then GetVolumePathNameW");

    systemApiView->volumeRoot = L"D:\\MountedSystem\\";
    const auto mounted = identityGateway.resolve();
    test::require(mounted.identity->volumeRoot == L"D:\\MountedSystem\\"
                      && !mounted.identity->logicalDiskInstance,
                  "directory mount keeps capacity identity but has no PDH instance");
    systemApiView->volumeRoot =
        L"\\\\?\\Volume{01234567-89ab-cdef-0123-456789abcdef}\\";
    test::require(!identityGateway.resolve().identity->logicalDiskInstance,
                  "volume-GUID root must not fall back to _Total");

    auto diskApi = std::make_unique<FakeDiskSpaceApi>();
    auto* diskApiView = diskApi.get();
    Win32DiskSpaceGateway spaceGateway(std::move(diskApi));
    const auto space = spaceGateway.read(L"D:\\");
    test::require(space.space.totalBytes == 1000u && space.space.totalFreeBytes == 400u
                      && diskApiView->input == L"D:\\",
                  "capacity gateway must retain total free, independent of caller quota");

    SystemVolumeWin32Api nativeVolumeApi;
    std::wstring nativeWindowsDirectory;
    test::require(
        nativeVolumeApi.systemWindowsDirectory(nativeWindowsDirectory).category
            == NativeMetricCategory::Success,
        "native Windows-directory adapter must resolve on the test host"
    );
    const std::wstring longPath = nativeWindowsDirectory
        + L"\\" + std::wstring(96u, L'x');
    std::wstring nativeRoot;
    test::require(
        nativeVolumeApi.volumePathName(longPath, nativeRoot).category
                == NativeMetricCategory::Success
            && !nativeRoot.empty()
            && nativeRoot.back() == L'\\',
        "native volume-path adapter must grow and retain the trailing separator"
    );

    auto scriptedVolumeCall = std::make_unique<ScriptedVolumePathNameCall>();
    auto* scriptedVolumeCallView = scriptedVolumeCall.get();
    SystemVolumeWin32Api scriptedVolumeApi(std::move(scriptedVolumeCall));
    std::wstring scriptedRoot;
    test::require(
        scriptedVolumeApi.volumePathName(L"D:\\Windows", scriptedRoot).category
                == NativeMetricCategory::Success
            && scriptedRoot == scriptedVolumeCallView->root
            && scriptedVolumeCallView->capacities.size() == 3u,
        "volume-path adapter must retry range errors and truncated successful roots"
    );

    Win32PdhApi nativePdhApi;
    const PdhCounterPathElements nativeElements{
        L"", L"LogicalDisk", L"D:", L"",
        (std::numeric_limits<std::uint32_t>::max)(),
        L"Disk Read Bytes/sec",
    };
    std::uint32_t nativeCharacters = 0;
    const auto sizing = nativePdhApi.makeCounterPath(
        nativeElements, nullptr, nativeCharacters);
    test::require(sizing.nativeCode == kPdhMoreData && nativeCharacters > 1u,
                  "native PDH path adapter must expose the sizing contract");
    std::vector<wchar_t> nativePath(nativeCharacters, L'\0');
    test::require(
        nativePdhApi.makeCounterPath(
            nativeElements, nativePath.data(), nativeCharacters).category
                == NativeMetricCategory::Success
            && std::wstring(nativePath.data())
                == L"\\LogicalDisk(D:)\\Disk Read Bytes/sec",
        "native PDH adapter must produce the local single-prefix English path"
    );
}

void testResolutionFailuresAreSharedAndNonDriveRatesAreUnsupported()
{
    const auto denied = error(NativeMetricCategory::PermissionDenied, kAccessDenied);
    Fixture failureFixture({{denied, std::nullopt}});
    const auto failed = failureFixture.provider->collect(kTimestamp);
    requireCapacity(failed, Availability::PermissionDenied);
    requireRates(failed, Availability::PermissionDenied);
    test::require(failed.capacityDiagnostic.nativeCode == kAccessDenied
                      && failed.rateDiagnostic.nativeCode == kAccessDenied,
                  "shared resolution failure must diagnose both disk groups");
    test::require(failureFixture.space->roots.empty()
                      && failureFixture.api->openCalls == 0u,
                  "shared resolution failure must skip capacity and PDH");

    Fixture mountedFixture({identity(L"D:\\MountedSystem\\", std::nullopt)});
    const auto mounted = mountedFixture.provider->collect(kTimestamp);
    requireCapacity(mounted, Availability::Available, 600.0, 1000.0);
    requireRates(mounted, Availability::NotSupported);
    test::require(mountedFixture.api->openCalls == 0u,
                  "non-drive root must not open PDH or use _Total");
}

void testCapacityValidationAndGroupIsolation()
{
    Fixture fixture({identity(L"D:\\", L"D:")}, {
        {ok(), DiskSpace{0u, 0u}},
        {ok(), DiskSpace{100u, 101u}},
        {error(NativeMetricCategory::PermissionDenied, kAccessDenied), {}},
        {ok(), DiskSpace{1000u, 400u}},
    });
    fixture.api->formattedResults = {
        {ok(), kPdhValidData, 12.0}, {ok(), kPdhNewData, 34.0},
        {ok(), kPdhValidData, 56.0}, {ok(), kPdhValidData, 78.0},
        {ok(), kPdhValidData, 90.0}, {ok(), kPdhValidData, 91.0},
    };

    const auto zeroTotal = fixture.provider->collect(kTimestamp);
    requireCapacity(zeroTotal, Availability::TemporarilyUnavailable);
    requireRates(zeroTotal, Availability::WarmingUp);
    test::require(zeroTotal.capacityDiagnostic.nativeCode == kInvalidData,
                  "zero total must normalize to ERROR_INVALID_DATA");

    const auto freeAboveTotal = fixture.provider->collect(kTimestamp);
    requireCapacity(freeAboveTotal, Availability::TemporarilyUnavailable);
    requireRates(freeAboveTotal, Availability::Available, 12.0, 34.0);
    test::require(freeAboveTotal.capacityDiagnostic.nativeCode == kInvalidData,
                  "totalFree above total must normalize to ERROR_INVALID_DATA");

    const auto denied = fixture.provider->collect(kTimestamp);
    requireCapacity(denied, Availability::PermissionDenied);
    requireRates(denied, Availability::Available, 56.0, 78.0);
    test::require(fixture.api->openCalls == 1u && fixture.api->closes.empty(),
                  "capacity failures must not reset an established PDH query");

    fixture.api->collectResults = {
        error(NativeMetricCategory::PermissionDenied, kPdhAccessDenied)};
    const auto pdhFailed = fixture.provider->collect(kTimestamp);
    requireCapacity(pdhFailed, Availability::Available, 600.0, 1000.0);
    requireRates(pdhFailed, Availability::PermissionDenied);
    test::require(fixture.api->closes.size() == 1u && fixture.api->openCalls == 1u,
                  "runtime PDH failure closes now and does not poison capacity");

    const auto recovered = fixture.provider->collect(kTimestamp);
    requireCapacity(recovered, Availability::Available, 600.0, 1000.0);
    requireRates(recovered, Availability::WarmingUp);
    test::require(fixture.api->openCalls == 2u,
                  "PDH recreation must be deferred and recovery must warm");
}

void requirePathContract(const ScriptedPdhApi& api, std::wstring_view instance)
{
    test::require(api.pathCalls.size() == 4u && api.addPaths.size() == 2u,
                  "each direction needs two path calls and one English add");
    for (std::size_t i = 0; i < api.pathCalls.size(); ++i) {
        const auto& call = api.pathCalls[i];
        test::require(call.elements.machineName.empty()
                          && call.elements.parentInstance.empty()
                          && call.elements.objectName == L"LogicalDisk"
                          && call.elements.instanceName == instance
                          && call.elements.instanceIndex
                              == std::numeric_limits<std::uint32_t>::max(),
                      "PDH_COUNTER_PATH_ELEMENTS_W fields must describe one local drive");
        test::require(call.elements.counterName
                          == (i < 2u ? L"Disk Read Bytes/sec" : L"Disk Write Bytes/sec"),
                      "counter element must use the exact English direction name");
        test::require(call.nullBuffer == (i % 2u == 0u),
                      "PdhMakeCounterPathW must size then fill each path");
    }
    test::require(api.addPaths[0] == L"\\LogicalDisk(D:)\\Disk Read Bytes/sec"
                      && api.addPaths[1]
                          == L"\\LogicalDisk(D:)\\Disk Write Bytes/sec",
                  "PdhAddEnglishCounterW must receive API-produced paths");
}

void testPersistentPdhFirstSecondAndIdentityTransitions()
{
    Fixture fixture({
        identity(L"D:\\", L"D:"),
        identity(L"D:\\", L"D:"),
        {error(NativeMetricCategory::NotPresent, kPathNotFound), std::nullopt},
        identity(L"D:\\", L"D:"),
        identity(L"E:\\", L"E:"),
    });
    fixture.api->formattedResults = {
        {ok(), kPdhValidData, 0.0}, {ok(), kPdhNewData, 0.0}};

    const auto first = fixture.provider->collect(kTimestamp);
    requireRates(first, Availability::WarmingUp);
    test::require(fixture.api->formats.empty(),
                  "first successful collect must not request formatted values");
    requirePathContract(*fixture.api, L"D:");

    const auto second = fixture.provider->collect(kTimestamp);
    requireRates(second, Availability::Available, 0.0, 0.0);
    test::require(fixture.api->openCalls == 1u && fixture.api->formats.size() == 2u,
                  "second collect must atomically publish both valid zero directions");

    const auto unresolved = fixture.provider->collect(kTimestamp);
    requireCapacity(unresolved, Availability::NotPresent);
    requireRates(unresolved, Availability::NotPresent);
    test::require(fixture.api->closes.size() == 1u,
                  "resolution loss must close and clear the established query");

    requireRates(fixture.provider->collect(kTimestamp), Availability::WarmingUp);
    const auto changed = fixture.provider->collect(kTimestamp);
    requireRates(changed, Availability::WarmingUp);
    test::require(fixture.api->openCalls == 3u && fixture.api->closes.size() == 2u,
                  "resolution recovery and later instance change each start a fresh warm query");
    test::require(fixture.api->pathCalls.back().elements.instanceName == L"E:",
                  "instance change must rebuild paths for the new scope");
}

void testInitializationCleanupAndDeferredRetry()
{
    struct Case {
        std::deque<NativeMetricStatus> ScriptedPdhApi::* script;
        std::deque<NativeMetricStatus> values;
        Availability availability;
        std::size_t acquiredCounters;
        bool queryAcquired;
    };
    const std::vector<Case> cases{
        {&ScriptedPdhApi::openResults,
         {error(NativeMetricCategory::PermissionDenied, kPdhAccessDenied)},
         Availability::PermissionDenied, 0u, false},
        {&ScriptedPdhApi::pathResults,
         {error(NativeMetricCategory::NotSupported, kPdhInvalidPath)},
         Availability::NotSupported, 0u, true},
        {&ScriptedPdhApi::addResults,
         {error(NativeMetricCategory::NotSupported, kPdhNoCounter)},
         Availability::NotSupported, 0u, true},
        {&ScriptedPdhApi::addResults,
         {ok(), error(NativeMetricCategory::NotPresent, kPdhNoInstance)},
         Availability::NotPresent, 1u, true},
    };

    for (const auto& item : cases) {
        Fixture fixture;
        (fixture.api->*(item.script)) = item.values;
        const auto failed = fixture.provider->collect(kTimestamp);
        requireRates(failed, item.availability);
        test::require(fixture.api->counters.size() == item.acquiredCounters,
                      "initialization case must acquire the scripted number of counters");
        test::require(fixture.api->closes.size() == (item.queryAcquired ? 1u : 0u),
                      "every partially initialized acquired query must close immediately");
        test::require(fixture.api->openCalls == 1u,
                      "initialization failure must not retry during the same collect");

        const auto next = fixture.provider->collect(kTimestamp);
        requireRates(next, Availability::WarmingUp);
        test::require(fixture.api->openCalls == 2u,
                      "initialization retry is deferred to the next collect");
    }

    for (const std::size_t throwCall : {1u, 3u}) {
        Fixture allocationFailure;
        allocationFailure.api->throwOnPathCall = throwCall;
        bool sawAllocationFailure = false;
        try {
            (void)allocationFailure.provider->collect(kTimestamp);
        } catch (const std::bad_alloc&) {
            sawAllocationFailure = true;
        }
        test::require(sawAllocationFailure,
                      "allocation failure during initialization must escape");
        test::require(allocationFailure.api->closes.size() == 1u,
                      "allocation failure must close the local query in the same call");
        test::require(
            allocationFailure.api->counters.size() == (throwCall == 1u ? 0u : 1u),
            "allocation failure must cover empty and partially-added counter states"
        );
        allocationFailure.api->throwOnPathCall.reset();
        requireRates(
            allocationFailure.provider->collect(kTimestamp),
            Availability::WarmingUp
        );
        test::require(allocationFailure.api->openCalls == 2u,
                      "allocation failure recovery must recreate and warm next call");
    }
}

void testNullDependenciesAreRejected()
{
    bool rejectedVolumeCall = false;
    try {
        SystemVolumeWin32Api api(nullptr);
    } catch (const std::invalid_argument&) {
        rejectedVolumeCall = true;
    }
    test::require(rejectedVolumeCall,
                  "system-volume API must reject a null volume-path call");

    bool rejectedIdentityApi = false;
    try {
        Win32SystemVolumeIdentityGateway gateway(nullptr);
    } catch (const std::invalid_argument&) {
        rejectedIdentityApi = true;
    }
    test::require(rejectedIdentityApi, "identity gateway must reject a null API");

    bool rejectedSpaceApi = false;
    try {
        Win32DiskSpaceGateway gateway(nullptr);
    } catch (const std::invalid_argument&) {
        rejectedSpaceApi = true;
    }
    test::require(rejectedSpaceApi, "space gateway must reject a null API");

    for (const int missingDependency : {0, 1, 2}) {
        bool rejectedProviderDependency = false;
        try {
            auto identityGateway = missingDependency == 0
                ? std::unique_ptr<ISystemVolumeIdentityGateway>{}
                : std::make_unique<ScriptedIdentityGateway>(
                    std::vector<SystemVolumeIdentityResult>{identity(L"D:\\", L"D:")});
            auto spaceGateway = missingDependency == 1
                ? std::unique_ptr<IDiskSpaceGateway>{}
                : std::make_unique<ScriptedSpaceGateway>(
                    std::vector<DiskSpaceResult>{{ok(), DiskSpace{100u, 50u}}});
            auto pdhApi = missingDependency == 2
                ? std::unique_ptr<IPdhApi>{}
                : std::make_unique<ScriptedPdhApi>();
            WindowsDiskMetricProvider provider(
                std::move(identityGateway), std::move(spaceGateway), std::move(pdhApi));
        } catch (const std::invalid_argument&) {
            rejectedProviderDependency = true;
        }
        test::require(rejectedProviderDependency,
                      "disk provider must reject every null dependency");
    }
}

void testRuntimeValidationIsAtomicAndRecreatesWarm()
{
    struct InvalidCase {
        PdhFormattedValue read;
        PdhFormattedValue write;
        Availability availability;
        std::uint32_t diagnostic;
    };
    const std::vector<InvalidCase> cases{
        {{ok(), kPdhValidData, 1.0}, {ok(), kPdhInvalidData, 2.0},
         Availability::TemporarilyUnavailable, kPdhInvalidData},
        {{ok(), kPdhValidData, 1.0}, {ok(), kPdhNoInstance, 2.0},
         Availability::NotPresent, kPdhNoInstance},
        {{ok(), kPdhNoObject, 1.0}, {ok(), kPdhValidData, 2.0},
         Availability::NotSupported, kPdhNoObject},
        {{error(NativeMetricCategory::PermissionDenied, kPdhAccessDenied),
          kPdhValidData, 0.0}, {ok(), kPdhValidData, 1.0},
         Availability::PermissionDenied, kPdhAccessDenied},
        {{ok(), kPdhValidData, -1.0}, {ok(), kPdhValidData, 1.0},
         Availability::TemporarilyUnavailable, kPdhInvalidData},
        {{ok(), kPdhValidData, std::numeric_limits<double>::infinity()},
         {ok(), kPdhValidData, 1.0}, Availability::TemporarilyUnavailable,
         kPdhInvalidData},
        {{ok(), kPdhValidData,
          std::nextafter(kMaximumRate, std::numeric_limits<double>::infinity())},
         {ok(), kPdhValidData, 1.0}, Availability::TemporarilyUnavailable,
         kPdhInvalidData},
    };

    for (const auto& item : cases) {
        Fixture fixture;
        fixture.api->formattedResults = {item.read, item.write};
        requireRates(fixture.provider->collect(kTimestamp), Availability::WarmingUp);
        const auto failed = fixture.provider->collect(kTimestamp);
        requireRates(failed, item.availability);
        test::require(failed.rateDiagnostic.nativeCode == item.diagnostic,
                      "runtime failure must retain or normalize the exact diagnostic");
        test::require(fixture.api->closes.size() == 1u && fixture.api->openCalls == 1u,
                      "one-direction runtime failure closes atomically without same-call retry");
        requireRates(fixture.provider->collect(kTimestamp), Availability::WarmingUp);
        test::require(fixture.api->openCalls == 2u,
                      "runtime recovery recreates on the next call and warms");
    }

    Fixture ceiling;
    ceiling.api->formattedResults = {
        {ok(), kPdhValidData, kMaximumRate},
        {ok(), kPdhNewData, kMaximumRate}};
    requireRates(ceiling.provider->collect(kTimestamp), Availability::WarmingUp);
    requireRates(ceiling.provider->collect(kTimestamp), Availability::Available,
                 kMaximumRate, kMaximumRate);
}

void testLiveQueryClosesWithProvider()
{
    auto fixture = std::make_unique<Fixture>();
    const auto closeLog = fixture->api->closeLog;
    requireRates(fixture->provider->collect(kTimestamp), Availability::WarmingUp);
    fixture->provider.reset();
    test::require(closeLog->size() == 1u,
                  "provider destruction must deterministically close a live PDH query");
}

} // namespace

int main()
{
    testNativeMappingsAndSdkFreeGateways();
    testResolutionFailuresAreSharedAndNonDriveRatesAreUnsupported();
    testCapacityValidationAndGroupIsolation();
    testPersistentPdhFirstSecondAndIdentityTransitions();
    testInitializationCleanupAndDeferredRetry();
    testRuntimeValidationIsAtomicAndRecreatesWarm();
    testLiveQueryClosesWithProvider();
    testNullDependenciesAreRejected();
    return EXIT_SUCCESS;
}
