# VR/Desktop Switcher by Zam

A native Windows tool that looks up your current VRChat instance and launches VRChat in Desktop or VR mode with that instance as the destination. VRChat handles admission and queue placement.

## Use the Windows build

1. Run VRDesktopSwapper.exe on Windows 10 or 11.
2. Sign in only if you need account lookup. The app can detect a confirmed instance from one running local VRChat client without a login.
3. If the launcher path is empty or incorrect, choose Browse and select launch.exe from your VRChat installation.
4. In your current VRChat client, enter the instance you want to return to. Select Get Current Instance and verify the displayed location. The app checks the running client first and uses your signed-in account as a fallback.
5. For Desktop mode, select Launch in Desktop mode. For VR mode, clear that checkbox and start SteamVR if needed.
6. Select Launch VRChat. Confirm that the new client has joined before closing the original client.

Windows Credential Manager stores the session. Use Forget session to remove the locally saved sign-in. If you used the Python version, sign in again and reselect your launcher path. The native app does not read the old plaintext session file.

## Build from source

Install Visual Studio 2022 or later with Desktop development with C++, a Windows 10 or 11 SDK, and CMake. Run these commands from the source folder in a Visual Studio developer terminal.

~~~powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
~~~

The executable is at build/Release/VRDesktopSwapper.exe. It uses Windows libraries and runs without Python or Qt. The original Python implementation remains in Desktoptovr.py for reference.

## References

- [VRChat launch options](https://docs.vrchat.com/docs/launch-options)
- [VRChat community API documentation](https://vrchat.community/reference/get-current-user)

Created by Zam.
