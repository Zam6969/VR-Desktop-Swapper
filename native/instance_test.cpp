#include "vrchat.h"
#include "client_log.h"

#include <iostream>
#include <sstream>
#include <string_view>

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--live-client") {
        const bool found = !activeClientInstance().empty();
        std::cout << (found ? "Confirmed an instance from the running VRChat client.\n"
                           : "No confirmed instance found in the running client's log.\n");
        return found ? 0 : 1;
    }
    const std::wstring world = L"wrld_4432ea9b-729c-46e3-8eaf-846aa0a37fdd:";
    const std::wstring valid[] = {
        world + L"12345",
        world + L"12345~private(usr_c1644b5b-3ca4-45b4-97c6-a2a0de70d469)"
                L"~canRequestInvite~region(eu)~nonce(27e8414a-59a0-4f3d-af1f-f27557eb49a2)",
        world + L"12345~group(grp_c1644b5b-3ca4-45b4-97c6-a2a0de70d469)"
                L"~groupAccessType(members)~ageGate~region(us)"
    };
    const std::wstring invalid[] = {
        L"", L"offline", L"private", L"traveling", L"traveling:traveling", world,
        world + L"12345\" --no-vr", world + L"12345&other=1", world + L"12345~nonce(",
        world + std::wstring(1024, L'1')
    };
    for (const auto& location : valid) {
        if (!isInstance(location)) {
            std::wcerr << L"Rejected valid instance: " << location << L'\n';
            return 1;
        }
    }
    for (const auto& location : invalid) {
        if (isInstance(location)) {
            std::wcerr << L"Accepted invalid instance: " << location << L'\n';
            return 1;
        }
    }
    const std::string prefix = "2026.12.12 18:43:09 Debug      -  [Behaviour] ";
    const auto join = prefix + "Joining wrld_4432ea9b-729c-46e3-8eaf-846aa0a37fdd:12345\r\n";
    const auto confirmed = join + prefix + "Successfully joined room\n";
    std::istringstream active(confirmed);
    std::istringstream pending(join);
    std::istringstream left(confirmed + prefix + "OnLeftRoom\n");
    std::istringstream disconnected(confirmed + prefix + "OnDisconnected\n");
    if (instanceFromLog(active) != valid[0] || !instanceFromLog(pending).empty() ||
        !instanceFromLog(left).empty() || !instanceFromLog(disconnected).empty()) {
        std::cerr << "Unexpected client log state.\n";
        return 1;
    }
}
