// The EyeToy's camera on Windows: Windows has no driver for it (its camera interface, USB\VID_054C&PID_0155&MI_00, is
// vendor class 0xff: "drivers not installed", code 28). The port binds Microsoft's own WinUSB to that interface (the
// inbox, Microsoft-signed winusb.inf: nothing downloaded, no certificate added) and reads the camera itself
// (runtime/eyetoy_ov519.cpp). Binding a driver needs an administrator: the game asks once, through the Windows prompt,
// the first time it finds an EyeToy without a driver. The microphone (interface 1) keeps Windows' audio driver.
// Undo: Device Manager, the "WinUsb Device" under Universal Serial Bus devices, Uninstall device.
#pragma once
#include <string>

namespace eyetoy::winusb
{
    // The device interface the port registers for the camera's WinUSB binding (DeviceInterfaceGUIDs).
    inline constexpr const char *kInterfaceGuid = "{B0B5B2E7-80F1-462B-B00D-68F9F5389D62}";

    enum class Status
    {
        Absent,   // no EyeToy plugged in
        NoDriver, // plugged in, no driver on its camera interface
        WinUsb,   // bound to WinUSB with the port's interface GUID: ready
        Other,    // bound to another driver (a legacy EyeToy driver): left alone
    };
    // What the camera interface is bound to; `detail` gets its instance id and driver service.
    Status status(std::string *detail = nullptr);
    const char *name(Status s);

    // Binds WinUSB to the camera interface (needs an administrator). False with the reason in `error`.
    bool install(std::string &error);

    // Runs this program again elevated with `argument` (the Windows prompt) and waits: its exit code, or -1 when the
    // player said No or it could not start.
    int runElevated(const std::wstring &argument);

    // For a played game finding an EyeToy without a driver: says why in a dialog, then (on OK) runs this program
    // again elevated with --setup-eyetoy-camera (the Windows prompt). True when the camera is ready after it.
    bool askAndInstall();

    // The elevated run's work (main's --setup-eyetoy-camera): 0 when installed.
    int setupCommand();
} // namespace eyetoy::winusb
