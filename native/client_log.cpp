#include "client_log.h"
#include "vrchat.h"

#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <array>
#include <string_view>

namespace {
ULONGLONG ticks(const FILETIME& time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

struct CloseHandleDeleter {
    void operator()(void* handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseHandleDeleter>;

ULONGLONG clientStartTime() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }
    const Handle processes(snapshot);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD client = 0;
    for (BOOL found = Process32FirstW(snapshot, &entry); found; found = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"VRChat.exe") == 0) {
            if (client != 0) {
                return 0; // The API can disambiguate multiple clients.
            }
            client = entry.th32ProcessID;
        }
    }
    const Handle process(client ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, client) : nullptr);
    FILETIME created{}, exited{}, kernel{}, user{};
    DWORD exitCode = 0;
    if (process && GetProcessTimes(process.get(), &created, &exited, &kernel, &user) &&
        GetExitCodeProcess(process.get(), &exitCode) && exitCode == STILL_ACTIVE) {
        return ticks(created);
    }
    return 0;
}
}

std::wstring instanceFromLog(std::istream& log) {
    std::wstring pending;
    std::wstring current;
    std::string line;
    while (std::getline(log, line)) {
        constexpr std::string_view prefix = "  -  [Behaviour] ";
        const auto start = line.find(prefix);
        if (start == std::string::npos || line.size() < 20 || line[4] != '.' || line[7] != '.') {
            continue;
        }
        std::string_view event(line);
        event.remove_prefix(start + prefix.size());
        if (event.ends_with('\r')) {
            event.remove_suffix(1);
        }

        constexpr std::string_view joining = "Joining wrld_";
        if (event.starts_with(joining)) {
            current.clear();
            auto location = event.substr(std::string_view("Joining ").size());
            pending.assign(location.begin(), location.end());
            if (!isInstance(pending)) {
                pending.clear();
            }
        } else if (event == "Successfully joined room") {
            if (!pending.empty()) {
                current = std::move(pending);
                pending.clear();
            }
        } else if (event.starts_with("OnLeftRoom") || event.starts_with("OnDisconnected")) {
            current.clear();
            pending.clear();
        }
    }
    return current;
}

std::wstring activeClientInstance() {
    const auto started = clientStartTime();
    if (!started) {
        return {};
    }
    PWSTR folder = nullptr;
    const HRESULT result = SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &folder);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> localLow(folder, CoTaskMemFree);
    auto pattern = SUCCEEDED(result) && localLow
        ? std::filesystem::path(localLow.get()) / L"VRChat" / L"VRChat" / L"output_log_*.txt"
        : std::filesystem::path{};
    WIN32_FIND_DATAW file{};
    HANDLE search = pattern.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW(pattern.c_str(), &file);
    if (search == INVALID_HANDLE_VALUE) {
        std::array<wchar_t, 32768> local{};
        const auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), static_cast<DWORD>(local.size()));
        if (length && length < local.size()) {
            pattern = std::filesystem::path(local.data()).parent_path() / L"LocalLow" /
                L"VRChat" / L"VRChat" / L"output_log_*.txt";
            search = FindFirstFileW(pattern.c_str(), &file);
        }
    }
    if (search == INVALID_HANDLE_VALUE) {
        return {};
    }
    std::filesystem::path latest;
    ULONGLONG lastWrite = 0;
    do {
        const auto created = ticks(file.ftCreationTime);
        const auto modified = ticks(file.ftLastWriteTime);
        if (!(file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            created >= started && created - started <= 60ULL * 10000000 && modified > lastWrite) {
            latest = file.cFileName;
            lastWrite = modified;
        }
    } while (FindNextFileW(search, &file));
    FindClose(search);
    if (latest.empty()) {
        return {};
    }

    std::ifstream log(pattern.parent_path() / latest, std::ios::binary | std::ios::ate);
    if (!log) {
        return {};
    }
    constexpr std::streamoff readLimit = 8 * 1024 * 1024;
    const auto size = log.tellg();
    if (size > readLimit) {
        log.seekg(size - readLimit);
        log.ignore((std::numeric_limits<std::streamsize>::max)(), '\n');
    } else {
        log.seekg(0);
    }
    auto location = instanceFromLog(log);
    return clientStartTime() == started ? location : std::wstring{};
}
