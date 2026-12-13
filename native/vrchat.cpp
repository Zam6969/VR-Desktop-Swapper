#include "vrchat.h"

#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <wincred.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <memory>
#include <regex>
#include <stdexcept>
#include <utility>

namespace {
using namespace winrt;
using namespace Windows::Data::Json;
constexpr wchar_t credentialName[] = L"Zam.VRDesktopSwapper.Session";
constexpr wchar_t currentUser[] = L"/api/1/auth/user";

struct CloseInternet {
    void operator()(void* handle) const { WinHttpCloseHandle(handle); }
};
using InternetHandle = std::unique_ptr<void, CloseInternet>;

void check(bool success) {
    if (!success) {
        throw hresult_error(HRESULT_FROM_WIN32(GetLastError()));
    }
}

bool cookieValue(const std::wstring& value) {
    return !value.empty() && value.find_first_not_of(
        L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.~%+=:/") == std::wstring::npos;
}

std::string percentEncode(const std::wstring& text) {
    std::string encoded;
    for (unsigned char byte : to_string(text)) {
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' ||
            byte == '_' || byte == '~') {
            encoded.push_back(static_cast<char>(byte));
        } else {
            constexpr char hex[] = "0123456789ABCDEF";
            encoded += '%';
            encoded += hex[byte >> 4];
            encoded += hex[byte & 15];
        }
    }
    return encoded;
}

std::wstring basicAuth(const std::wstring& username, const std::wstring& password) {
    auto credentials = percentEncode(username) + ":" + percentEncode(password);
    DWORD length = 0;
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    check(CryptBinaryToStringW(reinterpret_cast<const BYTE*>(credentials.data()),
        static_cast<DWORD>(credentials.size()), flags, nullptr, &length));
    std::wstring encoded(length, L'\0');
    check(CryptBinaryToStringW(reinterpret_cast<const BYTE*>(credentials.data()),
        static_cast<DWORD>(credentials.size()), flags, encoded.data(), &length));
    SecureZeroMemory(credentials.data(), credentials.size());
    encoded.resize(length);
    return L"Authorization: Basic " + encoded + L"\r\n";
}

struct Response {
    DWORD status = 0;
    JsonObject json{nullptr};
};

void readCookies(HINTERNET request, Session& session) {
    DWORD index = 0;
    while (true) {
        DWORD bytes = 0;
        WinHttpQueryHeaders(request, WINHTTP_QUERY_SET_COOKIE, nullptr, nullptr, &bytes, &index);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            return;
        }
        std::wstring header(bytes / sizeof(wchar_t), L'\0');
        check(WinHttpQueryHeaders(request, WINHTTP_QUERY_SET_COOKIE, nullptr,
            header.data(), &bytes, &index));
        header.resize(bytes / sizeof(wchar_t));
        const auto equals = header.find(L'=');
        if (equals == std::wstring::npos) {
            continue;
        }
        const auto end = header.find(L';', equals + 1);
        auto value = header.substr(equals + 1, end - equals - 1);
        if (!value.empty() && !cookieValue(value)) {
            continue;
        }
        const auto name = header.substr(0, equals);
        if (name == L"auth") {
            session.auth = std::move(value);
        } else if (name == L"twoFactorAuth") {
            session.twoFactorAuth = std::move(value);
        }
    }
}

class Api {
public:
    Api() : internet(WinHttpOpen(L"ZamVRChatTool/2.0 (github.com/Zam6969/VR-Desktop-Swapper)",
                                 WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)) {
        check(static_cast<bool>(internet));
        check(WinHttpSetTimeouts(internet.get(), 5000, 5000, 5000, 8000));
        host.reset(WinHttpConnect(internet.get(), L"api.vrchat.cloud", INTERNET_DEFAULT_HTTPS_PORT, 0));
        check(static_cast<bool>(host));
    }

    Response call(Session& session, const std::wstring& path,
                  std::wstring headers = {}, std::string body = {}) const {
        InternetHandle request(WinHttpOpenRequest(host.get(), body.empty() ? L"GET" : L"POST",
            path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE));
        check(static_cast<bool>(request));
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES |
                         WINHTTP_DISABLE_AUTHENTICATION;
        check(WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)));

        if (cookieValue(session.auth)) {
            headers += L"Cookie: auth=" + session.auth;
            if (cookieValue(session.twoFactorAuth)) {
                headers += L"; twoFactorAuth=" + session.twoFactorAuth;
            }
            headers += L"\r\n";
        }
        if (!body.empty()) {
            headers += L"Content-Type: application/json\r\n";
        }

        const auto size = static_cast<DWORD>(body.size());
        const bool sent = WinHttpSendRequest(request.get(), headers.c_str(),
            static_cast<DWORD>(headers.size()), body.empty() ? nullptr : body.data(), size, size, 0);
        const DWORD sendError = sent ? ERROR_SUCCESS : GetLastError();
        SecureZeroMemory(headers.data(), headers.size() * sizeof(wchar_t));
        SecureZeroMemory(body.data(), body.size());
        if (!sent) {
            throw hresult_error(HRESULT_FROM_WIN32(sendError));
        }
        check(WinHttpReceiveResponse(request.get(), nullptr));

        Response response;
        DWORD statusSize = sizeof(response.status);
        check(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            nullptr, &response.status, &statusSize, nullptr));
        readCookies(request.get(), session);

        std::string text;
        char buffer[8192];
        DWORD received;
        const ULONGLONG deadline = GetTickCount64() + 10000;
        do {
            check(WinHttpReadData(request.get(), buffer, sizeof(buffer), &received));
            text.append(buffer, received);
            if (text.size() > 1024 * 1024 || GetTickCount64() > deadline) {
                throw std::runtime_error("Response exceeded size or time limit");
            }
        } while (received != 0);
        if (response.status == 200 && !JsonObject::TryParse(to_hstring(text), response.json)) {
            throw std::runtime_error("VRChat returned an invalid JSON response");
        }
        return response;
    }

private:
    InternetHandle internet;
    InternetHandle host;
};

std::wstring field(const JsonObject& object, const wchar_t* name) {
    const auto value = object.TryLookup(name);
    return value && value.ValueType() == JsonValueType::String
        ? std::wstring(value.GetString()) : std::wstring{};
}

Result userResult(const Api& api, Session session, const Response& response) {
    Result result;
    result.session = std::move(session);
    if (response.status != 200) {
        result.expired = response.status == 401 || response.status == 403;
        result.message = L"VRChat returned HTTP " + std::to_wstring(response.status) + L".";
        return result;
    }

    const auto methods = response.json.TryLookup(L"requiresTwoFactorAuth");
    if (methods && methods.ValueType() == JsonValueType::Array) {
        for (const auto& method : methods.GetArray()) {
            const auto name = method.ValueType() == JsonValueType::String
                ? method.GetString() : hstring{};
            if (name == L"totp" || name == L"emailOtp" || name == L"emailotp") {
                result.challenge = name == L"totp" ? L"totp" : L"emailotp";
                result.message = result.challenge == L"totp" ? L"Enter your authenticator code."
                                                               : L"Enter the code from VRChat's email.";
                return result;
            }
        }
    }

    if (field(response.json, L"id").empty() || result.session.auth.empty()) {
        result.message = L"VRChat did not return an authenticated account.";
        return result;
    }

    result.signedIn = true;
    result.account = field(response.json, L"displayName");
    auto location = field(response.json, L"location");
    if (!isInstance(location)) {
        result.message = L"No joinable current instance. Enter an instance and refresh.";
        return result;
    }
    result.location = std::move(location);
    result.message = L"Instance ready.";
    try {
        const auto worldId = result.location.substr(0, result.location.find(L':'));
        const auto world = api.call(result.session, L"/api/1/worlds/" + worldId);
        if (world.status == 200) {
            result.world = field(world.json, L"name");
        }
    } catch (...) {
        // World metadata is optional. The instance remains usable.
    }
    return result;
}
}

bool isInstance(const std::wstring& location) {
    static const std::wregex pattern(
        LR"(wrld_[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}:[A-Za-z0-9_-]+(~[A-Za-z0-9_-]+(\([A-Za-z0-9_.%+=:/-]+\))?)*)");
    return location.size() <= 1024 && std::regex_match(location, pattern);
}

Session loadSession() {
    PCREDENTIALW raw = nullptr;
    if (!CredReadW(credentialName, CRED_TYPE_GENERIC, 0, &raw)) {
        return {};
    }
    const std::unique_ptr<CREDENTIALW, decltype(&CredFree)> credential(raw, CredFree);
    if (raw->CredentialBlobSize == 0 || raw->CredentialBlobSize % sizeof(wchar_t) != 0) {
        return {};
    }
    std::wstring data(raw->CredentialBlobSize / sizeof(wchar_t), L'\0');
    memcpy(data.data(), raw->CredentialBlob, raw->CredentialBlobSize);
    const auto split = data.find(L'\n');
    if (split == std::wstring::npos) {
        return {};
    }
    auto auth = data.substr(0, split);
    auto twoFactor = data.substr(split + 1);
    return cookieValue(auth) && (twoFactor.empty() || cookieValue(twoFactor))
        ? Session{std::move(auth), std::move(twoFactor)} : Session{};
}

void storeSession(const Session& session) {
    if (session.auth.empty()) {
        if (!CredDeleteW(credentialName, CRED_TYPE_GENERIC, 0) && GetLastError() != ERROR_NOT_FOUND) {
            check(false);
        }
        return;
    }
    auto data = session.auth + L"\n" + session.twoFactorAuth;
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<wchar_t*>(credentialName);
    credential.CredentialBlob = reinterpret_cast<BYTE*>(data.data());
    credential.CredentialBlobSize = static_cast<DWORD>(data.size() * sizeof(wchar_t));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    check(CredWriteW(&credential, 0));
}

Result refresh(Session session) {
    const Api api;
    const auto response = api.call(session, currentUser);
    return userResult(api, std::move(session), response);
}

Result signIn(std::wstring username, std::wstring password) {
    auto headers = basicAuth(username, password);
    SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    const Api api;
    Session session;
    const auto response = api.call(session, currentUser, std::move(headers));
    return userResult(api, std::move(session), response);
}

Result verify(Session session, const std::wstring& method, const std::wstring& code) {
    const Api api;
    JsonObject input;
    input.Insert(L"code", JsonValue::CreateStringValue(code));
    const auto response = api.call(session, L"/api/1/auth/twofactorauth/" + method + L"/verify",
                                   {}, to_string(input.Stringify()));
    if (response.status != 200 || !response.json.GetNamedBoolean(L"verified", false)) {
        Result result;
        result.session = std::move(session);
        result.challenge = method;
        result.message = L"Code verification failed. Check the code and try again.";
        return result;
    }
    const auto user = api.call(session, currentUser);
    return userResult(api, std::move(session), user);
}
