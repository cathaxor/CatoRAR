#include "archive/backends/SevenZipBackend.h"
#include "archive/backends/SevenZipCom.h"

#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "security/ExtractionGuard.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <thread>
#include <vector>

namespace catorar {

namespace {

std::string wideToUtf8(const wchar_t* ws, int len = -1) {
    if (!ws || (len == 0)) return {};
    int needed = ::WideCharToMultiByte(CP_UTF8, 0, ws, len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, ws, len, out.data(), needed, nullptr, nullptr);
    if (len == -1 && !out.empty() && out.back() == '\0') out.pop_back();
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::wstring toLowerW(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

std::string normalizePath(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

std::string entryBasename(const std::string& norm) {
    auto pos = norm.find_last_of('/');
    return (pos == std::string::npos) ? norm : norm.substr(pos + 1);
}

int64_t fileTimeToUnix(const FILETIME& ft) {
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    if (uli.QuadPart < 116444736000000000ULL) return 0;
    return static_cast<int64_t>((uli.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

FILETIME unixToFileTime(int64_t unixSec) {
    FILETIME ft{};
    if (unixSec <= 0) return ft;
    const uint64_t val = (static_cast<uint64_t>(unixSec) + 11644473600ULL) * 10000000ULL;
    ft.dwLowDateTime = static_cast<DWORD>(val & 0xFFFFFFFFULL);
    ft.dwHighDateTime = static_cast<DWORD>(val >> 32);
    return ft;
}

void setFileModifiedTime(const std::filesystem::path& p, const FILETIME& ft) {
    if (ft.dwLowDateTime == 0 && ft.dwHighDateTime == 0) return;
    HANDLE h = ::CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    ::SetFileTime(h, nullptr, nullptr, &ft);
    ::CloseHandle(h);
}

std::filesystem::path makeUniqueRenamedPath(const std::filesystem::path& target) {
    const auto parent = target.parent_path();
    const auto stem = target.stem().wstring();
    const auto ext = target.extension().wstring();
    std::error_code ec;
    for (int i = 1; i < 100000; ++i) {
        std::filesystem::path cand = parent / (stem + L" (" + std::to_wstring(i) + L")" + ext);
        if (!std::filesystem::exists(cand, ec)) return cand;
    }
    return target;
}

bool matchesSelection(const std::string& normPath, const std::vector<std::string>& selected) {
    if (selected.empty()) return true;
    for (const auto& sel : selected) {
        const std::string s = normalizePath(sel);
        if (normPath == s) return true;
        if (normPath.size() > s.size() &&
            normPath.compare(0, s.size(), s) == 0 &&
            normPath[s.size()] == '/') {
            return true;
        }
    }
    return false;
}

struct PropVariantGuard {
    PROPVARIANT pv{};
    PropVariantGuard() { ::PropVariantInit(&pv); }
    ~PropVariantGuard() { ::PropVariantClear(&pv); }
    PropVariantGuard(const PropVariantGuard&) = delete;
    PropVariantGuard& operator=(const PropVariantGuard&) = delete;
};

template <typename T>
struct ComPtr {
    T* ptr = nullptr;
    ComPtr() = default;
    explicit ComPtr(T* p) : ptr(p) {}
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& o) noexcept : ptr(o.ptr) { o.ptr = nullptr; }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) {
            reset();
            ptr = o.ptr;
            o.ptr = nullptr;
        }
        return *this;
    }
    void reset(T* p = nullptr) {
        if (ptr) ptr->Release();
        ptr = p;
    }
    T** put() {
        reset();
        return &ptr;
    }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

class FileInStream final : public sz::IInStream {
public:
    explicit FileInStream(HANDLE h) : handle_(h) {}
    ~FileInStream() {
        if (handle_ != INVALID_HANDLE_VALUE) ::CloseHandle(handle_);
    }

    static ComPtr<FileInStream> open(const std::filesystem::path& path) {
        HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) return {};
        return ComPtr<FileInStream>(new FileInStream(h));
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_ISequentialInStream || iid == sz::kIID_IInStream) {
            *out = static_cast<sz::IInStream*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Read(void* data, UINT32 size, UINT32* processedSize) override {
        DWORD readBytes = 0;
        BOOL ok = ::ReadFile(handle_, data, size, &readBytes, nullptr);
        if (processedSize) *processedSize = static_cast<UINT32>(readBytes);
        return ok ? S_OK : HRESULT_FROM_WIN32(::GetLastError());
    }

    HRESULT STDMETHODCALLTYPE Seek(INT64 offset, UINT32 seekOrigin, UINT64* newPosition) override {
        LARGE_INTEGER li{};
        li.QuadPart = offset;
        LARGE_INTEGER np{};
        DWORD method = FILE_BEGIN;
        if (seekOrigin == 1) method = FILE_CURRENT;
        else if (seekOrigin == 2) method = FILE_END;
        if (!::SetFilePointerEx(handle_, li, &np, method)) {
            return HRESULT_FROM_WIN32(::GetLastError());
        }
        if (newPosition) *newPosition = static_cast<UINT64>(np.QuadPart);
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

class FileOutStream final : public sz::IOutStream {
public:
    explicit FileOutStream(HANDLE h) : handle_(h) {}
    ~FileOutStream() {
        if (handle_ != INVALID_HANDLE_VALUE) ::CloseHandle(handle_);
    }

    static ComPtr<FileOutStream> create(const std::filesystem::path& path) {
        HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE | GENERIC_READ, 0,
                                 nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return {};
        return ComPtr<FileOutStream>(new FileOutStream(h));
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_ISequentialOutStream || iid == sz::kIID_IOutStream) {
            *out = static_cast<sz::IOutStream*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Write(const void* data, UINT32 size, UINT32* processedSize) override {
        DWORD written = 0;
        BOOL ok = ::WriteFile(handle_, data, size, &written, nullptr);
        if (processedSize) *processedSize = static_cast<UINT32>(written);
        return ok ? S_OK : HRESULT_FROM_WIN32(::GetLastError());
    }

    HRESULT STDMETHODCALLTYPE Seek(INT64 offset, UINT32 seekOrigin, UINT64* newPosition) override {
        LARGE_INTEGER li{};
        li.QuadPart = offset;
        LARGE_INTEGER np{};
        DWORD method = FILE_BEGIN;
        if (seekOrigin == 1) method = FILE_CURRENT;
        else if (seekOrigin == 2) method = FILE_END;
        if (!::SetFilePointerEx(handle_, li, &np, method)) {
            return HRESULT_FROM_WIN32(::GetLastError());
        }
        if (newPosition) *newPosition = static_cast<UINT64>(np.QuadPart);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetSize(UINT64 newSize) override {
        LARGE_INTEGER cur{};
        LARGE_INTEGER zero{};
        if (!::SetFilePointerEx(handle_, zero, &cur, FILE_CURRENT)) return E_FAIL;
        LARGE_INTEGER target{};
        target.QuadPart = static_cast<LONGLONG>(newSize);
        if (!::SetFilePointerEx(handle_, target, nullptr, FILE_BEGIN)) return E_FAIL;
        if (!::SetEndOfFile(handle_)) return E_FAIL;
        ::SetFilePointerEx(handle_, cur, nullptr, FILE_BEGIN);
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

class GuardedOutFileStream final : public sz::ISequentialOutStream {
public:
    GuardedOutFileStream(HANDLE h,
                         const ExtractionGuard* guard,
                         uint64_t entryCount,
                         uint64_t* totalBytesWritten,
                         uint64_t physSize,
                         OperationControl* control,
                         Error* securityErr)
        : handle_(h),
          guard_(guard),
          entryCount_(entryCount),
          totalBytes_(totalBytesWritten),
          physSize_(physSize),
          control_(control),
          securityErr_(securityErr) {}

    ~GuardedOutFileStream() {
        if (handle_ != INVALID_HANDLE_VALUE) ::CloseHandle(handle_);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_ISequentialOutStream) {
            *out = static_cast<sz::ISequentialOutStream*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Write(const void* data, UINT32 size, UINT32* processedSize) override {
        if (control_ && !control_->waitIfPaused()) {
            return E_ABORT;
        }
        entryBytes_ += size;
        if (totalBytes_) *totalBytes_ += size;
        if (guard_) {
            auto err = guard_->checkResourceBudget(entryCount_, entryBytes_, totalBytes_ ? *totalBytes_ : entryBytes_, physSize_);
            if (!err.ok()) {
                if (securityErr_) *securityErr_ = err;
                return E_ABORT;
            }
        }
        DWORD written = 0;
        BOOL ok = ::WriteFile(handle_, data, size, &written, nullptr);
        if (processedSize) *processedSize = static_cast<UINT32>(written);
        return ok ? S_OK : HRESULT_FROM_WIN32(::GetLastError());
    }

private:
    std::atomic<ULONG> ref_{1};
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    const ExtractionGuard* guard_ = nullptr;
    uint64_t entryCount_ = 0;
    uint64_t entryBytes_ = 0;
    uint64_t* totalBytes_ = nullptr;
    uint64_t physSize_ = 0;
    OperationControl* control_ = nullptr;
    Error* securityErr_ = nullptr;
};

class MemoryOutStream final : public sz::ISequentialOutStream {
public:
    MemoryOutStream(std::vector<uint8_t>* target, uint64_t maxBytes)
        : target_(target), maxBytes_(maxBytes) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_ISequentialOutStream) {
            *out = static_cast<sz::ISequentialOutStream*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Write(const void* data, UINT32 size, UINT32* processedSize) override {
        if (processedSize) *processedSize = size;
        if (target_->size() < maxBytes_) {
            const size_t rem = static_cast<size_t>(maxBytes_ - target_->size());
            const size_t take = std::min<size_t>(size, rem);
            const auto* b = static_cast<const uint8_t*>(data);
            target_->insert(target_->end(), b, b + take);
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    std::vector<uint8_t>* target_ = nullptr;
    uint64_t maxBytes_ = 0;
};

class ArchiveOpenCallback final : public sz::IArchiveOpenCallback,
                                  public sz::IArchiveOpenVolumeCallback,
                                  public sz::ICryptoGetTextPassword {
public:
    ArchiveOpenCallback(std::filesystem::path archivePath, std::string password, PasswordCallback passwordCb)
        : archivePath_(std::move(archivePath)), password_(std::move(password)), passwordCb_(std::move(passwordCb)) {}

    bool passwordRequested = false;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_IArchiveOpenCallback) {
            *out = static_cast<sz::IArchiveOpenCallback*>(this);
            AddRef();
            return S_OK;
        }
        if (iid == sz::kIID_IArchiveOpenVolumeCallback) {
            *out = static_cast<sz::IArchiveOpenVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        if (iid == sz::kIID_ICryptoGetTextPassword) {
            *out = static_cast<sz::ICryptoGetTextPassword*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetTotal(const UINT64*, const UINT64*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCompleted(const UINT64*, const UINT64*) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE GetProperty(PROPID propID, PROPVARIANT* value) override {
        ::PropVariantInit(value);
        if (propID == sz::kpidName) {
            const std::wstring fn = archivePath_.filename().wstring();
            value->vt = VT_BSTR;
            value->bstrVal = ::SysAllocString(fn.c_str());
        } else if (propID == sz::kpidSize) {
            std::error_code ec;
            value->vt = VT_UI8;
            value->uhVal.QuadPart = std::filesystem::file_size(archivePath_, ec);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetStream(const wchar_t* name, sz::IInStream** inStream) override {
        if (!name || !inStream) return E_INVALIDARG;
        *inStream = nullptr;
        const std::filesystem::path volPath = archivePath_.parent_path() / name;
        auto stream = FileInStream::open(volPath);
        if (!stream) return S_FALSE;
        *inStream = stream.ptr;
        stream.ptr->AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* password) override {
        passwordRequested = true;
        if (password_.empty() && passwordCb_) {
            auto p = passwordCb_(pathToUtf8(archivePath_.filename()), false);
            if (!p.has_value()) return E_ABORT;
            password_ = *p;
        }
        if (password_.empty()) return E_ABORT;
        const std::wstring wp = utf8ToWide(password_);
        *password = ::SysAllocString(wp.c_str());
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    std::filesystem::path archivePath_;
    std::string password_;
    PasswordCallback passwordCb_;
};

class ExtractCallback final : public sz::IArchiveExtractCallback,
                              public sz::ICryptoGetTextPassword {
public:
    ExtractCallback(sz::IInArchive* arc,
                    std::filesystem::path archivePath,
                    const ExtractOptions* opts,
                    const ExtractionGuard* guard,
                    uint64_t physSize,
                    uint64_t totalExpectedFiles,
                    ProgressCallback progressCb,
                    PasswordCallback passwordCb,
                    OverwriteCallback overwriteCb,
                    OperationControl* control,
                    bool testOnly)
        : arc_(arc),
          archivePath_(std::move(archivePath)),
          opts_(opts),
          guard_(guard),
          physSize_(physSize),
          totalExpectedFiles_(totalExpectedFiles),
          progressCb_(std::move(progressCb)),
          passwordCb_(std::move(passwordCb)),
          overwriteCb_(std::move(overwriteCb)),
          control_(control),
          testOnly_(testOnly),
          effectivePolicy_(opts ? opts->overwritePolicy : OverwritePolicy::OverwriteAll),
          password_(opts ? opts->password : ""),
          t0_(std::chrono::steady_clock::now()) {}

    Error lastError = Error::success();
    TestReport testReport;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_IProgress || iid == sz::kIID_IArchiveExtractCallback) {
            *out = static_cast<sz::IArchiveExtractCallback*>(this);
            AddRef();
            return S_OK;
        }
        if (iid == sz::kIID_ICryptoGetTextPassword) {
            *out = static_cast<sz::ICryptoGetTextPassword*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetTotal(UINT64 total) override {
        totalExpectedBytes_ = total;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetCompleted(const UINT64* completeValue) override {
        if (control_ && !control_->waitIfPaused()) {
            lastError = Error::make(2099, "Operation cancelled by user");
            return E_ABORT;
        }
        if (completeValue && progressCb_) {
            ProgressSnapshot snap;
            snap.currentItem = currentItemName_;
            snap.totalBytesDone = *completeValue;
            snap.totalBytesExpected = std::max(totalExpectedBytes_, *completeValue);
            snap.filesProcessed = filesDone_;
            snap.totalFiles = std::max(totalExpectedFiles_, filesDone_);
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
            snap.elapsedSeconds = elapsed;
            snap.averageSpeedBytesPerSec = elapsed > 0.001 ? static_cast<double>(*completeValue) / elapsed : 0.0;
            snap.currentSpeedBytesPerSec = snap.averageSpeedBytesPerSec;
            if (snap.averageSpeedBytesPerSec > 1.0 && snap.totalBytesExpected > *completeValue) {
                snap.estimatedRemainingSeconds = static_cast<double>(snap.totalBytesExpected - *completeValue) / snap.averageSpeedBytesPerSec;
            }
            snap.statusText = (testOnly_ ? "Testing " : "Extracting ") + currentItemName_;
            snap.supportsPause = true;
            progressCb_(snap);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetStream(UINT32 index, sz::ISequentialOutStream** outStream, INT32 askExtractMode) override {
        *outStream = nullptr;
        if (control_ && !control_->waitIfPaused()) {
            lastError = Error::make(2099, "Operation cancelled by user");
            return E_ABORT;
        }

        PropVariantGuard pPath, pIsDir, pMTime, pSize, pSym;
        arc_->GetProperty(index, sz::kpidPath, &pPath.pv);
        arc_->GetProperty(index, sz::kpidIsDir, &pIsDir.pv);
        arc_->GetProperty(index, sz::kpidMTime, &pMTime.pv);
        arc_->GetProperty(index, sz::kpidSize, &pSize.pv);
        arc_->GetProperty(index, sz::kpidSymLink, &pSym.pv);

        std::string rawPath;
        if (pPath.pv.vt == VT_BSTR && pPath.pv.bstrVal) {
            rawPath = wideToUtf8(pPath.pv.bstrVal);
        } else {
            rawPath = pathToUtf8(archivePath_.stem());
        }
        currentItemName_ = normalizePath(rawPath);
        currentIsDir_ = (pIsDir.pv.vt == VT_BOOL && pIsDir.pv.boolVal != VARIANT_FALSE);
        currentHasMTime_ = (pMTime.pv.vt == VT_FILETIME);
        if (currentHasMTime_) currentMTime_ = pMTime.pv.filetime;
        currentOutPath_.clear();

        if (testOnly_ || askExtractMode != sz::kExtract) {
            if (!currentIsDir_ && pSize.pv.vt == VT_UI8) {
                testReport.bytesVerified += pSize.pv.uhVal.QuadPart;
            }
            return S_OK;
        }

        const bool isSymlink = (pSym.pv.vt == VT_BSTR && pSym.pv.bstrVal && pSym.pv.bstrVal[0] != L'\0');
        ++entryCount_;
        const auto check = guard_->validateEntryPath(rawPath, isSymlink, opts_->preserveDirectoryStructure);
        if (!check.isSafe()) {
            lastError = Error::make(4030, "Security violation blocked during extraction",
                                    check.reason + " [" + rawPath + "]");
            return E_ABORT;
        }

        const auto bErr = guard_->checkResourceBudget(entryCount_, 0, totalWrittenBytes_, physSize_);
        if (!bErr.ok()) {
            lastError = bErr;
            return E_ABORT;
        }

        std::filesystem::path target = check.resolvedTargetPath;
        std::error_code ec;
        if (currentIsDir_) {
            if (opts_->preserveDirectoryStructure) {
                std::filesystem::create_directories(target, ec);
            }
            return S_OK;
        }

        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path(), ec);
            if (ec) {
                lastError = Error::make(2003, "Failed to create destination folder", ec.message());
                return E_FAIL;
            }
        }

        const uint64_t incomingSize = (pSize.pv.vt == VT_UI8) ? pSize.pv.uhVal.QuadPart : 0;
        if (std::filesystem::exists(target, ec)) {
            if (ExtractionGuard::isReparsePoint(target)) {
                lastError = Error::make(4035, "Refusing to overwrite existing symlink/junction", pathToUtf8(target));
                return E_ABORT;
            }
            const uint64_t existingSize = std::filesystem::file_size(target, ec);
            if (effectivePolicy_ == OverwritePolicy::SkipExisting) {
                return S_OK;
            } else if (effectivePolicy_ == OverwritePolicy::AutoRename) {
                target = makeUniqueRenamedPath(target);
            } else if (effectivePolicy_ == OverwritePolicy::ReplaceOlder && currentHasMTime_) {
                auto ftime = std::filesystem::last_write_time(target, ec);
                if (!ec) {
                    const auto sctp = std::chrono::clock_cast<std::chrono::system_clock>(ftime);
                    const auto existingSec = std::chrono::duration_cast<std::chrono::seconds>(sctp.time_since_epoch()).count();
                    if (existingSec >= fileTimeToUnix(currentMTime_)) {
                        return S_OK;
                    }
                }
            } else if (effectivePolicy_ == OverwritePolicy::Ask && overwriteCb_) {
                const auto dec = overwriteCb_(target, existingSize, incomingSize);
                if (dec == OverwriteDecision::Cancel) {
                    lastError = Error::make(2099, "Extraction cancelled by user");
                    return E_ABORT;
                } else if (dec == OverwriteDecision::Skip) {
                    return S_OK;
                } else if (dec == OverwriteDecision::SkipAll) {
                    effectivePolicy_ = OverwritePolicy::SkipExisting;
                    return S_OK;
                } else if (dec == OverwriteDecision::OverwriteAll) {
                    effectivePolicy_ = OverwritePolicy::OverwriteAll;
                } else if (dec == OverwriteDecision::AutoRename) {
                    target = makeUniqueRenamedPath(target);
                }
            }
        }

        HANDLE h = ::CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            lastError = Error::make(2004, "Failed to open destination file for writing", pathToUtf8(target));
            return E_FAIL;
        }
        currentOutPath_ = target;
        *outStream = new GuardedOutFileStream(h, guard_, entryCount_, &totalWrittenBytes_, physSize_, control_, &lastError);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PrepareOperation(INT32) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE SetOperationResult(INT32 opRes) override {
        testReport.entriesTested++;
        if (opRes == sz::kOK) {
            if (!testOnly_ && !currentOutPath_.empty()) {
                if (opts_->preserveTimestamps && currentHasMTime_) {
                    setFileModifiedTime(currentOutPath_, currentMTime_);
                }
                if (opts_->securityLimits.preserveMarkOfTheWeb) {
                    ExtractionGuard::propagateMarkOfTheWeb(archivePath_, currentOutPath_);
                }
            }
            filesDone_++;
            return S_OK;
        }

        testReport.passed = false;
        testReport.entriesFailed++;
        std::string msg = "Operation failed";
        switch (opRes) {
            case sz::kWrongPassword: msg = "Wrong password"; break;
            case sz::kCRCError: msg = "CRC verification failed"; break;
            case sz::kDataError: msg = "Corrupted compressed data"; break;
            case sz::kUnsupportedMethod: msg = "Unsupported compression method"; break;
            case sz::kUnexpectedEnd: msg = "Unexpected end of archive"; break;
            case sz::kHeadersError: msg = "Archive headers error"; break;
            default: msg = "Archive error code " + std::to_string(opRes); break;
        }
        testReport.errors.push_back(currentItemName_ + ": " + msg);
        if (!testOnly_ && !currentOutPath_.empty()) {
            std::error_code ec;
            std::filesystem::remove(currentOutPath_, ec);
        }
        if (lastError.ok()) {
            lastError = Error::make(2010 + opRes, msg, currentItemName_);
        }
        return testOnly_ ? S_OK : E_FAIL;
    }

    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* password) override {
        if (password_.empty() && passwordCb_) {
            auto p = passwordCb_(pathToUtf8(archivePath_.filename()), false);
            if (!p.has_value()) return E_ABORT;
            password_ = *p;
        }
        if (password_.empty()) return E_ABORT;
        const std::wstring wp = utf8ToWide(password_);
        *password = ::SysAllocString(wp.c_str());
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    sz::IInArchive* arc_ = nullptr;
    std::filesystem::path archivePath_;
    const ExtractOptions* opts_ = nullptr;
    const ExtractionGuard* guard_ = nullptr;
    uint64_t physSize_ = 0;
    uint64_t totalExpectedBytes_ = 0;
    uint64_t totalExpectedFiles_ = 0;
    uint64_t totalWrittenBytes_ = 0;
    uint64_t filesDone_ = 0;
    uint64_t entryCount_ = 0;
    ProgressCallback progressCb_;
    PasswordCallback passwordCb_;
    OverwriteCallback overwriteCb_;
    OperationControl* control_ = nullptr;
    bool testOnly_ = false;
    OverwritePolicy effectivePolicy_ = OverwritePolicy::Ask;
    std::string password_;
    std::string currentItemName_;
    bool currentIsDir_ = false;
    bool currentHasMTime_ = false;
    FILETIME currentMTime_{};
    std::filesystem::path currentOutPath_;
    std::chrono::steady_clock::time_point t0_;
};

class PreviewExtractCallback final : public sz::IArchiveExtractCallback,
                                     public sz::ICryptoGetTextPassword {
public:
    PreviewExtractCallback(std::vector<uint8_t>* out, uint64_t maxBytes, std::string password,
                           std::filesystem::path archivePath, PasswordCallback passwordCb)
        : out_(out), maxBytes_(maxBytes), password_(std::move(password)),
          archivePath_(std::move(archivePath)), passwordCb_(std::move(passwordCb)) {}

    INT32 opResult = sz::kOK;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_IProgress || iid == sz::kIID_IArchiveExtractCallback) {
            *out = static_cast<sz::IArchiveExtractCallback*>(this);
            AddRef();
            return S_OK;
        }
        if (iid == sz::kIID_ICryptoGetTextPassword) {
            *out = static_cast<sz::ICryptoGetTextPassword*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetTotal(UINT64) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCompleted(const UINT64*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetStream(UINT32, sz::ISequentialOutStream** outStream, INT32 askMode) override {
        *outStream = (askMode == sz::kExtract) ? new MemoryOutStream(out_, maxBytes_) : nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PrepareOperation(INT32) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOperationResult(INT32 r) override {
        opResult = r;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* password) override {
        if (password_.empty() && passwordCb_) {
            auto p = passwordCb_(pathToUtf8(archivePath_.filename()), false);
            if (!p.has_value()) return E_ABORT;
            password_ = *p;
        }
        if (password_.empty()) return E_ABORT;
        const std::wstring wp = utf8ToWide(password_);
        *password = ::SysAllocString(wp.c_str());
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    std::vector<uint8_t>* out_ = nullptr;
    uint64_t maxBytes_ = 0;
    std::string password_;
    std::filesystem::path archivePath_;
    PasswordCallback passwordCb_;
};

struct UpdateFileItem {
    std::filesystem::path diskPath;
    std::wstring archiveRelPath;
    bool isDir = false;
    uint64_t size = 0;
    FILETIME mtime{};
    DWORD attrib = FILE_ATTRIBUTE_NORMAL;
};

void collectUpdateItems(const std::vector<std::filesystem::path>& inputs,
                        const std::filesystem::path& baseDir,
                        std::vector<UpdateFileItem>& out) {
    std::error_code ec;
    auto makeItem = [&](const std::filesystem::path& p, const std::filesystem::path& rootBase, bool isDir) {
        std::error_code rec;
        auto rel = std::filesystem::relative(p, rootBase, rec);
        std::wstring relW = (rec || rel.empty()) ? p.filename().wstring() : rel.wstring();
        std::replace(relW.begin(), relW.end(), L'/', L'\\');
        while (!relW.empty() && relW.front() == L'\\') relW.erase(relW.begin());

        UpdateFileItem item;
        item.diskPath = p;
        item.archiveRelPath = std::move(relW);
        item.isDir = isDir;
        item.size = isDir ? 0 : std::filesystem::file_size(p, ec);
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (::GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
            item.mtime = fad.ftLastWriteTime;
            item.attrib = fad.dwFileAttributes;
        }
        out.push_back(std::move(item));
    };

    for (const auto& inp : inputs) {
        if (!std::filesystem::exists(inp, ec)) continue;
        const auto rootBase = !baseDir.empty() ? baseDir : inp.parent_path();
        if (std::filesystem::is_regular_file(inp, ec)) {
            makeItem(inp, rootBase, false);
        } else if (std::filesystem::is_directory(inp, ec)) {
            makeItem(inp, rootBase, true);
            for (const auto& de : std::filesystem::recursive_directory_iterator(
                     inp, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (de.is_symlink(ec)) continue;
                if (de.is_directory(ec)) makeItem(de.path(), rootBase, true);
                else if (de.is_regular_file(ec)) makeItem(de.path(), rootBase, false);
            }
        }
    }
}

class UpdateCallback final : public sz::IArchiveUpdateCallback2,
                             public sz::ICryptoGetTextPassword2 {
public:
    UpdateCallback(const std::vector<UpdateFileItem>* items,
                   const CreateOptions* opts,
                   ProgressCallback progressCb,
                   OperationControl* control)
        : items_(items),
          opts_(opts),
          progressCb_(std::move(progressCb)),
          control_(control),
          t0_(std::chrono::steady_clock::now()) {
        for (const auto& it : *items_) {
            if (!it.isDir) {
                totalBytes_ += it.size;
                totalFiles_++;
            }
        }
    }

    Error lastError = Error::success();

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == sz::kIID_IProgress || iid == sz::kIID_IArchiveUpdateCallback ||
            iid == sz::kIID_IArchiveUpdateCallback2) {
            *out = static_cast<sz::IArchiveUpdateCallback2*>(this);
            AddRef();
            return S_OK;
        }
        if (iid == sz::kIID_ICryptoGetTextPassword2) {
            *out = static_cast<sz::ICryptoGetTextPassword2*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetTotal(UINT64 total) override {
        totalBytes_ = std::max(totalBytes_, total);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetCompleted(const UINT64* completeValue) override {
        if (control_ && !control_->waitIfPaused()) {
            lastError = Error::make(3099, "Compression cancelled by user");
            return E_ABORT;
        }
        if (completeValue && progressCb_) {
            ProgressSnapshot snap;
            snap.currentItem = currentItem_;
            snap.totalBytesDone = *completeValue;
            snap.totalBytesExpected = std::max(totalBytes_, *completeValue);
            snap.filesProcessed = filesDone_;
            snap.totalFiles = totalFiles_;
            snap.activeThreads = opts_->threadCount > 0 ? opts_->threadCount : std::max(1u, std::thread::hardware_concurrency());
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
            snap.elapsedSeconds = elapsed;
            snap.averageSpeedBytesPerSec = elapsed > 0.001 ? static_cast<double>(*completeValue) / elapsed : 0.0;
            snap.currentSpeedBytesPerSec = snap.averageSpeedBytesPerSec;
            if (snap.averageSpeedBytesPerSec > 1.0 && snap.totalBytesExpected > *completeValue) {
                snap.estimatedRemainingSeconds = static_cast<double>(snap.totalBytesExpected - *completeValue) / snap.averageSpeedBytesPerSec;
            }
            snap.statusText = "Compressing " + currentItem_;
            snap.supportsPause = true;
            progressCb_(snap);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetUpdateItemInfo(UINT32, INT32* newData, INT32* newProps, UINT32* indexInArchive) override {
        if (newData) *newData = 1;
        if (newProps) *newProps = 1;
        if (indexInArchive) *indexInArchive = static_cast<UINT32>(-1);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetProperty(UINT32 index, PROPID propID, PROPVARIANT* value) override {
        ::PropVariantInit(value);
        if (index >= items_->size()) return E_INVALIDARG;
        const auto& it = (*items_)[index];
        switch (propID) {
            case sz::kpidPath:
                value->vt = VT_BSTR;
                value->bstrVal = ::SysAllocString(it.archiveRelPath.c_str());
                break;
            case sz::kpidIsDir:
                value->vt = VT_BOOL;
                value->boolVal = it.isDir ? VARIANT_TRUE : VARIANT_FALSE;
                break;
            case sz::kpidSize:
                value->vt = VT_UI8;
                value->uhVal.QuadPart = it.size;
                break;
            case sz::kpidAttrib:
                value->vt = VT_UI4;
                value->ulVal = it.attrib;
                break;
            case sz::kpidMTime:
                if (opts_->preserveTimestamps) {
                    value->vt = VT_FILETIME;
                    value->filetime = it.mtime;
                }
                break;
            case sz::kpidIsAnti:
                value->vt = VT_BOOL;
                value->boolVal = VARIANT_FALSE;
                break;
            default:
                break;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetStream(UINT32 index, sz::ISequentialInStream** inStream) override {
        *inStream = nullptr;
        if (control_ && !control_->waitIfPaused()) {
            lastError = Error::make(3099, "Compression cancelled by user");
            return E_ABORT;
        }
        if (index >= items_->size()) return E_INVALIDARG;
        const auto& it = (*items_)[index];
        currentItem_ = wideToUtf8(it.archiveRelPath.c_str());
        if (it.isDir) return S_OK;
        auto s = FileInStream::open(it.diskPath);
        if (!s) {
            lastError = Error::make(3006, "Failed to open source file", pathToUtf8(it.diskPath));
            return E_FAIL;
        }
        *inStream = s.ptr;
        s.ptr->AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetOperationResult(INT32) override {
        filesDone_++;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetVolumeSize(UINT32, UINT64* size) override {
        if (!size) return E_POINTER;
        *size = opts_->splitVolumeBytes;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetVolumeStream(UINT32 index, sz::ISequentialOutStream** volumeStream) override {
        if (!volumeStream) return E_POINTER;
        *volumeStream = nullptr;
        std::wostringstream oss;
        oss << opts_->outputPath.wstring() << L"." << std::setw(3) << std::setfill(L'0') << (index + 1);
        auto out = FileOutStream::create(std::filesystem::path(oss.str()));
        if (!out) return E_FAIL;
        *volumeStream = out.ptr;
        out.ptr->AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword2(INT32* passwordIsDefined, BSTR* password) override {
        const bool hasPass = !opts_->password.empty() && opts_->encryption != EncryptionMethod::None;
        if (passwordIsDefined) *passwordIsDefined = hasPass ? 1 : 0;
        if (password) {
            if (hasPass) {
                const std::wstring wp = utf8ToWide(opts_->password);
                *password = ::SysAllocString(wp.c_str());
            } else {
                *password = nullptr;
            }
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    const std::vector<UpdateFileItem>* items_ = nullptr;
    const CreateOptions* opts_ = nullptr;
    ProgressCallback progressCb_;
    OperationControl* control_ = nullptr;
    uint64_t totalBytes_ = 0;
    uint64_t totalFiles_ = 0;
    uint64_t filesDone_ = 0;
    std::string currentItem_;
    std::chrono::steady_clock::time_point t0_;
};

std::string formatKeyFor7z(ArchiveFormat fmt) {
    switch (fmt) {
        case ArchiveFormat::SevenZip: return "7z";
        case ArchiveFormat::Zip:
        case ArchiveFormat::Zipx:
        case ArchiveFormat::Apk:
        case ArchiveFormat::Jar:
        case ArchiveFormat::War:
        case ArchiveFormat::Ear: return "zip";
        case ArchiveFormat::Rar: return "rar";
        case ArchiveFormat::Rar5: return "rar5";
        case ArchiveFormat::Tar: return "tar";
        case ArchiveFormat::Gzip: return "gzip";
        case ArchiveFormat::Bzip2: return "bzip2";
        case ArchiveFormat::Xz: return "xz";
        case ArchiveFormat::Iso: return "iso";
        case ArchiveFormat::Cab: return "cab";
        case ArchiveFormat::Arj: return "arj";
        case ArchiveFormat::Lzh:
        case ArchiveFormat::Lha: return "lzh";
        case ArchiveFormat::Cpio: return "cpio";
        case ArchiveFormat::Rpm: return "rpm";
        case ArchiveFormat::Deb: return "ar";
        case ArchiveFormat::Wim: return "wim";
        case ArchiveFormat::Dmg: return "dmg";
        case ArchiveFormat::Vhd: return "vhd";
        case ArchiveFormat::Vhdx: return "vhdx";
        case ArchiveFormat::Udf: return "udf";
        case ArchiveFormat::Xar: return "xar";
        default: return {};
    }
}

std::string queryDllVersionString(const std::filesystem::path& dllPath) {
    DWORD handle = 0;
    DWORD sz = ::GetFileVersionInfoSizeW(dllPath.c_str(), &handle);
    if (sz == 0) return "7z.dll";
    std::vector<BYTE> buf(sz);
    if (!::GetFileVersionInfoW(dllPath.c_str(), 0, sz, buf.data())) return "7z.dll";
    VS_FIXEDFILEINFO* ffi = nullptr;
    UINT len = 0;
    if (::VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&ffi), &len) && ffi) {
        std::ostringstream oss;
        oss << "7-Zip " << HIWORD(ffi->dwFileVersionMS) << "."
            << std::setw(2) << std::setfill('0') << LOWORD(ffi->dwFileVersionMS);
        return oss.str();
    }
    return "7z.dll";
}

} // namespace

struct SevenZipBackend::Impl {
    HMODULE mod = nullptr;
    std::filesystem::path dllPath;
    std::string versionStr = "unavailable";
    sz::FnCreateObject createObject = nullptr;
    sz::FnGetNumberOfFormats getNumFormats = nullptr;
    sz::FnGetHandlerProperty2 getHandlerProp = nullptr;
    std::map<std::string, GUID> formatGuids;

    Impl() {
        loadLibrarySafe();
    }

    ~Impl() {
        if (mod) ::FreeLibrary(mod);
    }

    void loadLibrarySafe() {
        std::vector<std::filesystem::path> candidates;
        wchar_t exeBuf[MAX_PATH * 4]{};
        if (::GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf))) > 0) {
            std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
            candidates.push_back(exeDir / L"7z.dll");
            candidates.push_back(exeDir / L"codecs" / L"7z.dll");
        }
        candidates.push_back(L"C:\\Program Files\\7-Zip\\7z.dll");

        std::error_code ec;
        for (const auto& cand : candidates) {
            if (!std::filesystem::is_regular_file(cand, ec)) continue;
            HMODULE h = ::LoadLibraryExW(cand.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!h) h = ::LoadLibraryW(cand.c_str());
            if (!h) continue;

            auto fnCreate = reinterpret_cast<sz::FnCreateObject>(::GetProcAddress(h, "CreateObject"));
            auto fnNum = reinterpret_cast<sz::FnGetNumberOfFormats>(::GetProcAddress(h, "GetNumberOfFormats"));
            auto fnProp = reinterpret_cast<sz::FnGetHandlerProperty2>(::GetProcAddress(h, "GetHandlerProperty2"));
            if (!fnCreate || !fnNum || !fnProp) {
                ::FreeLibrary(h);
                continue;
            }
            mod = h;
            dllPath = cand;
            createObject = fnCreate;
            getNumFormats = fnNum;
            getHandlerProp = fnProp;
            versionStr = queryDllVersionString(cand);
            discoverFormats();
            break;
        }
    }

    void discoverFormats() {
        UINT32 count = 0;
        if (!getNumFormats || FAILED(getNumFormats(&count))) return;
        for (UINT32 i = 0; i < count; ++i) {
            PropVariantGuard pName, pGuid;
            if (SUCCEEDED(getHandlerProp(i, sz::kHandlerName, &pName.pv)) &&
                SUCCEEDED(getHandlerProp(i, sz::kHandlerClassID, &pGuid.pv)) &&
                pName.pv.vt == VT_BSTR && pName.pv.bstrVal &&
                pGuid.pv.vt == VT_BSTR && ::SysStringByteLen(pGuid.pv.bstrVal) == sizeof(GUID)) {
                std::string key = wideToUtf8(toLowerW(pName.pv.bstrVal).c_str());
                GUID g{};
                std::memcpy(&g, pGuid.pv.bstrVal, sizeof(GUID));
                formatGuids[key] = g;
            }
        }
    }

    bool findGuid(ArchiveFormat fmt, const std::filesystem::path& path, GUID& outGuid) const {
        ArchiveFormat effective = fmt;
        if (fmt == ArchiveFormat::Sfx) {
            auto det = FormatDetector::detectFile(path);
            if (det.embeddedFormat != ArchiveFormat::Unknown) effective = det.embeddedFormat;
        }
        const std::string key = formatKeyFor7z(effective);
        auto it = formatGuids.find(key);
        if (it != formatGuids.end()) {
            outGuid = it->second;
            return true;
        }
        return false;
    }

    ComPtr<sz::IInArchive> openInArchive(const std::filesystem::path& archivePath,
                                         ArchiveFormat fmt,
                                         const std::string& password,
                                         PasswordCallback passwordCb,
                                         std::string& errOut,
                                         bool& headerPassRequested) const {
        headerPassRequested = false;
        if (!createObject) {
            errOut = "7z.dll is not loaded";
            return {};
        }

        // Try exact detected format first, then fallback candidates for RAR/RAR5 or SFX
        std::vector<GUID> tryGuids;
        GUID primary{};
        if (findGuid(fmt, archivePath, primary)) tryGuids.push_back(primary);
        if (fmt == ArchiveFormat::Rar) {
            if (auto it = formatGuids.find("rar5"); it != formatGuids.end()) tryGuids.push_back(it->second);
        } else if (fmt == ArchiveFormat::Rar5) {
            if (auto it = formatGuids.find("rar"); it != formatGuids.end()) tryGuids.push_back(it->second);
        }

        for (const auto& g : tryGuids) {
            ComPtr<sz::IInArchive> arc;
            if (FAILED(createObject(&g, &sz::kIID_IInArchive, reinterpret_cast<void**>(arc.put()))) || !arc) {
                continue;
            }
            auto stream = FileInStream::open(archivePath);
            if (!stream) {
                errOut = "Failed to open archive file on disk";
                return {};
            }
            ComPtr<ArchiveOpenCallback> cb(new ArchiveOpenCallback(archivePath, password, passwordCb));
            const UINT64 maxScan = (fmt == ArchiveFormat::Sfx) ? (4ULL * 1024 * 1024) : (1ULL << 20);
            const HRESULT hr = arc->Open(stream.ptr, &maxScan, cb.ptr);
            headerPassRequested = cb->passwordRequested;
            if (hr == S_OK) {
                return arc;
            }
            arc->Close();
        }
        errOut = headerPassRequested ? "Wrong or missing password for encrypted archive headers"
                                     : "7-Zip could not open this archive format";
        return {};
    }
};

SevenZipBackend::SevenZipBackend() : impl_(std::make_unique<Impl>()) {}
SevenZipBackend::~SevenZipBackend() = default;

std::string SevenZipBackend::version() const { return impl_->versionStr; }
bool SevenZipBackend::isAvailable() const { return impl_->mod != nullptr; }
std::filesystem::path SevenZipBackend::loadedDllPath() const { return impl_->dllPath; }

bool SevenZipBackend::supportsRead(ArchiveFormat fmt) const {
    if (!isAvailable()) return false;
    if (fmt == ArchiveFormat::Sfx) return true;
    const std::string key = formatKeyFor7z(fmt);
    return !key.empty() && impl_->formatGuids.contains(key);
}

bool SevenZipBackend::supportsWrite(ArchiveFormat fmt) const {
    if (!isAvailable()) return false;
    // RAR/RAR5 creation is NEVER enabled.
    return fmt == ArchiveFormat::SevenZip || fmt == ArchiveFormat::Zip || fmt == ArchiveFormat::Wim;
}

Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> SevenZipBackend::list(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl* control) {
    if (!isAvailable()) {
        return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1100, "7-Zip backend not available");
    }

    std::string errOut;
    bool passReq = false;
    auto arc = impl_->openInArchive(archivePath, formatHint, password, passwordCb, errOut, passReq);
    if (!arc) {
        return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1101, "Failed to open archive", errOut);
    }

    ArchiveInfo info;
    info.filePath = archivePath;
    info.format = formatHint;
    info.formatName = FormatCapabilities::formatDisplayName(formatHint);
    info.backendName = name();
    info.hasEncryptedHeaders = passReq;

    std::error_code ec;
    info.physicalSize = std::filesystem::file_size(archivePath, ec);
    auto det = FormatDetector::detectFile(archivePath);
    info.isMultiVolume = det.isMultiVolume;
    info.detectedVolumes = det.volumeSiblings;
    info.volumeCount = static_cast<uint32_t>(std::max<size_t>(1, det.volumeSiblings.size()));

    PropVariantGuard pSolid, pComment, pMethod, pNumVols;
    if (SUCCEEDED(arc->GetArchiveProperty(sz::kpidSolid, &pSolid.pv)) && pSolid.pv.vt == VT_BOOL) {
        info.isSolid = (pSolid.pv.boolVal != VARIANT_FALSE);
    }
    if (SUCCEEDED(arc->GetArchiveProperty(sz::kpidComment, &pComment.pv)) && pComment.pv.vt == VT_BSTR && pComment.pv.bstrVal) {
        info.comment = wideToUtf8(pComment.pv.bstrVal);
    }
    if (SUCCEEDED(arc->GetArchiveProperty(sz::kpidMethod, &pMethod.pv)) && pMethod.pv.vt == VT_BSTR && pMethod.pv.bstrVal) {
        info.methodSummary = wideToUtf8(pMethod.pv.bstrVal);
    }
    if (SUCCEEDED(arc->GetArchiveProperty(sz::kpidNumVolumes, &pNumVols.pv)) && pNumVols.pv.vt == VT_UI4 && pNumVols.pv.ulVal > 1) {
        info.isMultiVolume = true;
        info.volumeCount = pNumVols.pv.ulVal;
    }

    UINT32 numItems = 0;
    arc->GetNumberOfItems(&numItems);
    std::vector<ArchiveEntry> entries;
    entries.reserve(numItems);

    for (UINT32 i = 0; i < numItems; ++i) {
        if (control && !control->waitIfPaused()) {
            arc->Close();
            return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1199, "Listing cancelled");
        }
        ArchiveEntry e;
        e.index = i;

        PropVariantGuard pPath, pIsDir, pSize, pPack, pCrc, pEnc, pMTime, pAttr, pMet, pSym, pCom;
        arc->GetProperty(i, sz::kpidPath, &pPath.pv);
        arc->GetProperty(i, sz::kpidIsDir, &pIsDir.pv);
        arc->GetProperty(i, sz::kpidSize, &pSize.pv);
        arc->GetProperty(i, sz::kpidPackSize, &pPack.pv);
        arc->GetProperty(i, sz::kpidCRC, &pCrc.pv);
        arc->GetProperty(i, sz::kpidEncrypted, &pEnc.pv);
        arc->GetProperty(i, sz::kpidMTime, &pMTime.pv);
        arc->GetProperty(i, sz::kpidAttrib, &pAttr.pv);
        arc->GetProperty(i, sz::kpidMethod, &pMet.pv);
        arc->GetProperty(i, sz::kpidSymLink, &pSym.pv);
        arc->GetProperty(i, sz::kpidComment, &pCom.pv);

        if (pPath.pv.vt == VT_BSTR && pPath.pv.bstrVal) {
            e.path = normalizePath(wideToUtf8(pPath.pv.bstrVal));
        } else {
            e.path = pathToUtf8(archivePath.stem());
        }
        e.name = entryBasename(e.path);
        e.isDirectory = (pIsDir.pv.vt == VT_BOOL && pIsDir.pv.boolVal != VARIANT_FALSE);
        if (pSize.pv.vt == VT_UI8) e.uncompressedSize = pSize.pv.uhVal.QuadPart;
        else if (pSize.pv.vt == VT_UI4) e.uncompressedSize = pSize.pv.ulVal;
        if (pPack.pv.vt == VT_UI8) e.compressedSize = pPack.pv.uhVal.QuadPart;
        else if (pPack.pv.vt == VT_UI4) e.compressedSize = pPack.pv.ulVal;
        if (pCrc.pv.vt == VT_UI4) {
            e.crc32 = pCrc.pv.ulVal;
            e.hasCrc = true;
        }
        e.isEncrypted = (pEnc.pv.vt == VT_BOOL && pEnc.pv.boolVal != VARIANT_FALSE);
        if (e.isEncrypted) info.hasEncryptedEntries = true;
        if (pMTime.pv.vt == VT_FILETIME) e.modifiedTimeUnix = fileTimeToUnix(pMTime.pv.filetime);
        if (pAttr.pv.vt == VT_UI4) e.attributes = pAttr.pv.ulVal;
        if (pMet.pv.vt == VT_BSTR && pMet.pv.bstrVal) e.method = wideToUtf8(pMet.pv.bstrVal);
        if (pSym.pv.vt == VT_BSTR && pSym.pv.bstrVal && pSym.pv.bstrVal[0] != L'\0') {
            e.isSymlink = true;
            e.symlinkTarget = wideToUtf8(pSym.pv.bstrVal);
        }
        if (pCom.pv.vt == VT_BSTR && pCom.pv.bstrVal) e.comment = wideToUtf8(pCom.pv.bstrVal);

        if (e.isDirectory) {
            info.directoryCount++;
        } else {
            info.fileCount++;
            info.totalUncompressedSize += e.uncompressedSize;
            info.totalCompressedSize += e.compressedSize;
        }
        entries.push_back(std::move(e));
    }

    if (info.totalCompressedSize == 0) info.totalCompressedSize = info.physicalSize;
    arc->Close();
    return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::success(
        std::make_pair(std::move(info), std::move(entries)));
}

Error SevenZipBackend::extract(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const ExtractOptions& options,
    ProgressCallback progressCb,
    PasswordCallback passwordCb,
    OverwriteCallback overwriteCb,
    OperationControl* control) {
    if (!isAvailable()) return Error::make(2100, "7-Zip backend not available");

    std::error_code ec;
    std::filesystem::create_directories(options.destinationDir, ec);
    if (ec) return Error::make(2001, "Failed to create destination folder", ec.message());

    std::string errOut;
    bool passReq = false;
    auto arc = impl_->openInArchive(archivePath, formatHint, options.password, passwordCb, errOut, passReq);
    if (!arc) return Error::make(2002, "Failed to open archive", errOut);

    UINT32 numItems = 0;
    arc->GetNumberOfItems(&numItems);
    std::vector<UINT32> indices;
    if (!options.selectedPaths.empty()) {
        for (UINT32 i = 0; i < numItems; ++i) {
            PropVariantGuard pPath;
            arc->GetProperty(i, sz::kpidPath, &pPath.pv);
            std::string p = (pPath.pv.vt == VT_BSTR && pPath.pv.bstrVal) ? normalizePath(wideToUtf8(pPath.pv.bstrVal)) : "";
            if (matchesSelection(p, options.selectedPaths)) indices.push_back(i);
        }
    }

    const uint64_t physSize = std::filesystem::file_size(archivePath, ec);
    ExtractionGuard guard(options.destinationDir, options.securityLimits);
    ComPtr<ExtractCallback> cb(new ExtractCallback(
        arc.ptr, archivePath, &options, &guard, physSize,
        indices.empty() ? numItems : indices.size(),
        std::move(progressCb), std::move(passwordCb), std::move(overwriteCb), control, false));

    const HRESULT hr = indices.empty()
                           ? arc->Extract(nullptr, static_cast<UINT32>(-1), 0, cb.ptr)
                           : arc->Extract(indices.data(), static_cast<UINT32>(indices.size()), 0, cb.ptr);
    arc->Close();

    if (!cb->lastError.ok()) return cb->lastError;
    if (FAILED(hr)) return Error::make(2015, "7-Zip extraction failed", "HRESULT=" + std::to_string(hr));
    return Error::success();
}

Result<std::vector<uint8_t>> SevenZipBackend::extractEntryToMemory(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const std::string& internalPath,
    uint64_t maxBytes,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl*) {
    if (!isAvailable()) return Result<std::vector<uint8_t>>::failure(2100, "7-Zip backend not available");

    std::string errOut;
    bool passReq = false;
    auto arc = impl_->openInArchive(archivePath, formatHint, password, passwordCb, errOut, passReq);
    if (!arc) return Result<std::vector<uint8_t>>::failure(2101, "Failed to open archive", errOut);

    const std::string target = normalizePath(internalPath);
    UINT32 numItems = 0;
    arc->GetNumberOfItems(&numItems);
    UINT32 foundIdx = static_cast<UINT32>(-1);
    for (UINT32 i = 0; i < numItems; ++i) {
        PropVariantGuard pPath;
        arc->GetProperty(i, sz::kpidPath, &pPath.pv);
        if (pPath.pv.vt == VT_BSTR && pPath.pv.bstrVal && normalizePath(wideToUtf8(pPath.pv.bstrVal)) == target) {
            foundIdx = i;
            break;
        }
    }
    if (foundIdx == static_cast<UINT32>(-1)) {
        arc->Close();
        return Result<std::vector<uint8_t>>::failure(2103, "Entry not found in archive", internalPath);
    }

    std::vector<uint8_t> data;
    ComPtr<PreviewExtractCallback> cb(new PreviewExtractCallback(&data, maxBytes, password, archivePath, std::move(passwordCb)));
    const HRESULT hr = arc->Extract(&foundIdx, 1, 0, cb.ptr);
    arc->Close();

    if (FAILED(hr) || cb->opResult != sz::kOK) {
        return Result<std::vector<uint8_t>>::failure(2102, "Failed to extract entry for preview");
    }
    return Result<std::vector<uint8_t>>::success(std::move(data));
}

Error SevenZipBackend::create(
    const std::vector<std::filesystem::path>& inputs,
    const CreateOptions& options,
    ProgressCallback progressCb,
    OperationControl* control) {
    if (!isAvailable()) return Error::make(3100, "7-Zip backend not available");
    if (!supportsWrite(options.format)) {
        return Error::make(3000, "Format creation is not supported by 7-Zip backend");
    }

    GUID fmtGuid{};
    if (!impl_->findGuid(options.format, options.outputPath, fmtGuid)) {
        return Error::make(3101, "Format GUID not registered in 7z.dll");
    }

    ComPtr<sz::IOutArchive> outArc;
    if (FAILED(impl_->createObject(&fmtGuid, &sz::kIID_IOutArchive, reinterpret_cast<void**>(outArc.put()))) || !outArc) {
        return Error::make(3102, "Failed to instantiate IOutArchive from 7z.dll");
    }

    // Configure compression properties via ISetProperties
    ComPtr<sz::ISetProperties> setProps;
    if (SUCCEEDED(outArc->QueryInterface(sz::kIID_ISetProperties, reinterpret_cast<void**>(setProps.put()))) && setProps) {
        std::vector<std::wstring> names;
        std::vector<PROPVARIANT> vals;
        auto addUInt = [&](std::wstring k, UINT32 v) {
            names.push_back(std::move(k));
            PROPVARIANT pv{};
            ::PropVariantInit(&pv);
            pv.vt = VT_UI4;
            pv.ulVal = v;
            vals.push_back(pv);
        };
        auto addStr = [&](std::wstring k, const std::wstring& v) {
            names.push_back(std::move(k));
            PROPVARIANT pv{};
            ::PropVariantInit(&pv);
            pv.vt = VT_BSTR;
            pv.bstrVal = ::SysAllocString(v.c_str());
            vals.push_back(pv);
        };
        auto addBool = [&](std::wstring k, bool v) {
            names.push_back(std::move(k));
            PROPVARIANT pv{};
            ::PropVariantInit(&pv);
            pv.vt = VT_BOOL;
            pv.boolVal = v ? VARIANT_TRUE : VARIANT_FALSE;
            vals.push_back(pv);
        };

        addUInt(L"x", static_cast<UINT32>(options.level));
        const uint32_t threads = options.threadCount > 0 ? options.threadCount : std::max(1u, std::thread::hardware_concurrency());
        addUInt(L"mt", threads);

        if (options.format == ArchiveFormat::SevenZip) {
            if (options.method == CompressionMethod::Lzma) addStr(L"0", L"LZMA");
            else if (options.method == CompressionMethod::Lzma2) addStr(L"0", L"LZMA2");
            else if (options.method == CompressionMethod::Ppmd) addStr(L"0", L"PPMd");
            else if (options.method == CompressionMethod::Bzip2) addStr(L"0", L"BZip2");
            else if (options.method == CompressionMethod::Deflate) addStr(L"0", L"Deflate");
            else if (options.method == CompressionMethod::Copy) addStr(L"0", L"Copy");

            if (options.dictionarySizeBytes > 0) {
                addStr(L"d", std::to_wstring(options.dictionarySizeBytes) + L"b");
            }
            if (options.wordSize > 0) {
                addUInt(L"fb", options.wordSize);
            }
            if (options.solidBlockSizeBytes == 1) {
                addBool(L"s", false);
            } else if (options.solidBlockSizeBytes > 1 && options.solidBlockSizeBytes < UINT64_MAX) {
                addStr(L"s", std::to_wstring(options.solidBlockSizeBytes) + L"b");
            }
            if (!options.password.empty() && options.encryptHeaders) {
                addBool(L"he", true);
            }
        } else if (options.format == ArchiveFormat::Zip) {
            if (options.method == CompressionMethod::Copy) addStr(L"m", L"Copy");
            else if (options.method == CompressionMethod::Deflate) addStr(L"m", L"Deflate");
            else if (options.method == CompressionMethod::Deflate64) addStr(L"m", L"Deflate64");
            else if (options.method == CompressionMethod::Lzma) addStr(L"m", L"LZMA");
            else if (options.method == CompressionMethod::Bzip2) addStr(L"m", L"BZip2");

            if (!options.password.empty()) {
                if (options.encryption == EncryptionMethod::Aes256) addStr(L"em", L"AES256");
                else if (options.encryption == EncryptionMethod::ZipCrypto) addStr(L"em", L"ZipCrypto");
            }
        }

        std::vector<const wchar_t*> rawNames;
        rawNames.reserve(names.size());
        for (const auto& n : names) rawNames.push_back(n.c_str());
        setProps->SetProperties(rawNames.data(), vals.data(), static_cast<UINT32>(vals.size()));
        for (auto& pv : vals) ::PropVariantClear(&pv);
    }

    std::vector<UpdateFileItem> items;
    collectUpdateItems(inputs, options.baseDirectory, items);

    std::error_code ec;
    if (options.outputPath.has_parent_path()) {
        std::filesystem::create_directories(options.outputPath.parent_path(), ec);
    }

    ComPtr<UpdateCallback> cb(new UpdateCallback(&items, &options, std::move(progressCb), control));

    HRESULT hr = E_FAIL;
    if (options.splitVolumeBytes > 0) {
        // Multi-volume output uses IArchiveUpdateCallback2::GetVolumeStream with null main outStream
        // Note: 7z.dll expects a valid outStream or handles splitting via IOutStream; for clean volume splitting,
        // create to temp archive first when 7z.dll requires single stream, then split cleanly into .001/.002 volumes
        // OR pass FileOutStream if splitVolumeBytes == 0.
        auto tempDirRes = ExtractionGuard::createSecureTempDir("split");
        if (!tempDirRes.ok()) return tempDirRes.error;
        ScopedTempDir scoped(tempDirRes.value.value());
        const auto singleOut = scoped.path() / options.outputPath.filename();
        auto outStream = FileOutStream::create(singleOut);
        if (!outStream) return Error::make(3004, "Failed to create staging archive for volume splitting");
        hr = outArc->UpdateItems(outStream.ptr, static_cast<UINT32>(items.size()), cb.ptr);
        outStream.reset();
        if (SUCCEEDED(hr) && cb->lastError.ok()) {
            // Split into standard .001, .002, ... volumes
            std::ifstream in(singleOut, std::ios::binary);
            std::vector<char> buf(256 * 1024);
            uint32_t volIdx = 1;
            while (in && in.peek() != std::char_traits<char>::eof()) {
                std::wostringstream oss;
                oss << options.outputPath.wstring() << L"." << std::setw(3) << std::setfill(L'0') << volIdx++;
                std::ofstream volOut(std::filesystem::path(oss.str()), std::ios::binary | std::ios::trunc);
                if (!volOut) return Error::make(3004, "Failed to write archive volume");
                uint64_t rem = options.splitVolumeBytes;
                while (rem > 0 && in) {
                    const size_t want = static_cast<size_t>(std::min<uint64_t>(rem, buf.size()));
                    in.read(buf.data(), static_cast<std::streamsize>(want));
                    const auto got = static_cast<size_t>(in.gcount());
                    if (got == 0) break;
                    volOut.write(buf.data(), static_cast<std::streamsize>(got));
                    rem -= got;
                }
            }
        }
    } else {
        auto outStream = FileOutStream::create(options.outputPath);
        if (!outStream) return Error::make(3004, "Failed to create output archive", pathToUtf8(options.outputPath));
        hr = outArc->UpdateItems(outStream.ptr, static_cast<UINT32>(items.size()), cb.ptr);
    }

    if (!cb->lastError.ok()) {
        std::filesystem::remove(options.outputPath, ec);
        return cb->lastError;
    }
    if (FAILED(hr)) {
        std::filesystem::remove(options.outputPath, ec);
        return Error::make(3105, "7-Zip archive creation failed", "HRESULT=" + std::to_string(hr));
    }
    return Error::success();
}

Result<TestReport> SevenZipBackend::test(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const std::string& password,
    PasswordCallback passwordCb,
    ProgressCallback progressCb,
    OperationControl* control) {
    if (!isAvailable()) return Result<TestReport>::failure(2200, "7-Zip backend not available");

    std::string errOut;
    bool passReq = false;
    auto arc = impl_->openInArchive(archivePath, formatHint, password, passwordCb, errOut, passReq);
    if (!arc) {
        return Result<TestReport>::failure(2201, "Failed to open archive for testing", errOut);
    }

    UINT32 numItems = 0;
    arc->GetNumberOfItems(&numItems);
    ExtractOptions dummyOpts;
    dummyOpts.password = password;

    ComPtr<ExtractCallback> cb(new ExtractCallback(
        arc.ptr, archivePath, &dummyOpts, nullptr, 0, numItems,
        std::move(progressCb), std::move(passwordCb), nullptr, control, true));
    cb->testReport.backendName = name();
    cb->testReport.passed = true;

    const HRESULT hr = arc->Extract(nullptr, static_cast<UINT32>(-1), 1 /*testMode*/, cb.ptr);
    arc->Close();

    if (FAILED(hr) && cb->testReport.passed) {
        cb->testReport.passed = false;
        cb->testReport.entriesFailed++;
        cb->testReport.errors.push_back("7-Zip test returned failure HRESULT " + std::to_string(hr));
    }
    return Result<TestReport>::success(std::move(cb->testReport));
}

} // namespace catorar
