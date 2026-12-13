#pragma once

#include <string>

struct Session {
    std::wstring auth;
    std::wstring twoFactorAuth;
};

struct Result {
    Session session;
    std::wstring message;
    std::wstring account;
    std::wstring location;
    std::wstring world;
    std::wstring challenge;
    bool signedIn = false;
    bool expired = false;
    bool fromClient = false;
};

Session loadSession();
void storeSession(const Session& session);
Result refresh(Session session);
Result signIn(std::wstring username, std::wstring password);
Result verify(Session session, const std::wstring& method, const std::wstring& code);
bool isInstance(const std::wstring& location);
