// eyetoy_camera_setup [status|install]: the EyeToy's WinUSB binding on its own (runtime/eyetoy_winusb_setup.cpp), for
// trying it apart from the game. "install" asks for an administrator through the Windows prompt when it is not one.
//   g++ -std=c++17 -O2 -Iruntime tools/eyetoy_camera_setup.cpp runtime/eyetoy_winusb_setup.cpp -lsetupapi -lnewdev
//       -lshell32 -o eyetoy_camera_setup.exe
#include "eyetoy_winusb_setup.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

static bool elevated()
{
    HANDLE token = nullptr;
    TOKEN_ELEVATION e = {};
    DWORD size = 0;
    const bool ok = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) &&
                    GetTokenInformation(token, TokenElevation, &e, sizeof e, &size);
    if (token)
        CloseHandle(token);
    return ok && e.TokenIsElevated;
}

int main(int argc, char **argv)
{
    using namespace eyetoy::winusb;
    const bool doInstall = argc > 1 && std::strcmp(argv[1], "install") == 0;
    std::string detail;
    Status s = status(&detail);
    std::printf("EyeToy camera: %s%s%s\n", name(s), detail.empty() ? "" : ": ", detail.c_str());
    if (!doInstall || s != Status::NoDriver)
        return s == Status::WinUsb ? 0 : 1;
    if (!elevated())
    {
        const int code = runElevated(L"install");
        s = status(&detail);
        std::printf("after the elevated install (exit %d): %s%s%s\n", code, name(s), detail.empty() ? "" : ": ",
                    detail.c_str());
        return s == Status::WinUsb ? 0 : 1;
    }
    std::string error;
    if (!install(error))
    {
        std::printf("install failed: %s\n", error.c_str());
        return 2;
    }
    std::printf("installed\n");
    return 0;
}
