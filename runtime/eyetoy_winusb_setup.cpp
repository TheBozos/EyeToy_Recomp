// Binding WinUSB to the EyeToy's camera interface (runtime/eyetoy_winusb_setup.h): SetupAPI's own steps, as Device
// Manager's "Have Disk" does them. The driver is the inbox winusb.inf's generic "WinUsb Device" (hardware id
// USB\MS_COMP_WINUSB, class USBDevice), chosen for the camera's interface even though its ids do not match the model's.
// Before the install the device's DeviceInterfaceGUIDs gets the port's GUID: WinUSB registers that interface when it
// starts, and the reader opens the camera through it.
#ifdef _WIN32
#ifndef UNICODE
#define UNICODE // DiInstallDevice takes the wide SP_DRVINFO_DATA
#endif
#include "eyetoy_winusb_setup.h"
#include <windows.h>
#include <cfgmgr32.h>
#include <newdev.h>
#include <setupapi.h>
#include <shellapi.h>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <vector>

namespace eyetoy::winusb
{
    namespace
    {
        constexpr const wchar_t *kCameraPrefix = L"USB\\VID_054C&PID_0155&MI_00";
        // winusb.inf's class: Universal Serial Bus devices.
        constexpr GUID kUsbDeviceClass = {0x88bae032, 0x5a81, 0x49f0, {0xbc, 0x3d, 0xa4, 0xff, 0x13, 0x82, 0x16, 0xd6}};

        std::string narrow(const std::wstring &w)
        {
            std::string s;
            for (wchar_t c : w)
                s.push_back(c < 128 ? static_cast<char>(c) : '?');
            return s;
        }

        std::wstring widen(const char *s)
        {
            std::wstring w;
            for (; *s; ++s)
                w.push_back(static_cast<wchar_t>(*s));
            return w;
        }

        std::string lastError(const char *what)
        {
            const DWORD e = GetLastError();
            char text[256] = {};
            FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, text, sizeof text,
                           nullptr);
            for (char *p = text; *p; ++p)
                if (*p == '\r' || *p == '\n')
                    *p = ' ';
            char buffer[400];
            std::snprintf(buffer, sizeof buffer, "%s failed (0x%08lx: %s)", what, static_cast<unsigned long>(e), text);
            return buffer;
        }

        bool startsWith(const std::wstring &s, const wchar_t *prefix)
        {
            const size_t n = std::wcslen(prefix);
            if (s.size() < n)
                return false;
            for (size_t i = 0; i < n; ++i)
                if (std::towupper(s[i]) != std::towupper(prefix[i]))
                    return false;
            return true;
        }

        // The device set of present USB devices and, in `dev`, the camera interface's entry. Null when absent.
        HDEVINFO findCamera(SP_DEVINFO_DATA &dev, std::wstring &instance)
        {
            HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
            if (set == INVALID_HANDLE_VALUE)
                return nullptr;
            for (DWORD i = 0;; ++i)
            {
                dev = {};
                dev.cbSize = sizeof dev;
                if (!SetupDiEnumDeviceInfo(set, i, &dev))
                    break;
                wchar_t id[512] = {};
                if (SetupDiGetDeviceInstanceIdW(set, &dev, id, 512, nullptr) && startsWith(id, kCameraPrefix))
                {
                    instance = id;
                    return set;
                }
            }
            SetupDiDestroyDeviceInfoList(set);
            return nullptr;
        }

        std::wstring stringProperty(HDEVINFO set, SP_DEVINFO_DATA &dev, DWORD property)
        {
            wchar_t value[512] = {};
            if (!SetupDiGetDeviceRegistryPropertyW(set, &dev, property, nullptr, reinterpret_cast<BYTE *>(value),
                                                   sizeof value - sizeof(wchar_t), nullptr))
                return {};
            return value;
        }

        // Writes DeviceInterfaceGUIDs (REG_MULTI_SZ) into the device's hardware key.
        bool writeInterfaceGuid(HDEVINFO set, SP_DEVINFO_DATA &dev, std::string &error)
        {
            HKEY key = SetupDiCreateDevRegKeyW(set, &dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, nullptr, nullptr);
            if (key == INVALID_HANDLE_VALUE)
            {
                error = lastError("SetupDiCreateDevRegKey");
                return false;
            }
            std::wstring value = widen(kInterfaceGuid);
            value.push_back(L'\0');
            value.push_back(L'\0');
            const LONG r = RegSetValueExW(key, L"DeviceInterfaceGUIDs", 0, REG_MULTI_SZ,
                                          reinterpret_cast<const BYTE *>(value.c_str()),
                                          static_cast<DWORD>(value.size() * sizeof(wchar_t)));
            RegCloseKey(key);
            if (r != ERROR_SUCCESS)
            {
                SetLastError(static_cast<DWORD>(r));
                error = lastError("writing DeviceInterfaceGUIDs");
                return false;
            }
            return true;
        }

        // Lists winusb.inf's drivers for the device and selects the generic WinUsb Device. False when none is offered.
        bool selectWinUsb(HDEVINFO set, SP_DEVINFO_DATA &dev, SP_DRVINFO_DATA_W &chosen, std::string &error)
        {
            SP_DEVINSTALL_PARAMS_W params = {};
            params.cbSize = sizeof params;
            if (!SetupDiGetDeviceInstallParamsW(set, &dev, &params))
            {
                error = lastError("SetupDiGetDeviceInstallParams");
                return false;
            }
            wchar_t windows[MAX_PATH] = {};
            GetWindowsDirectoryW(windows, MAX_PATH);
            std::swprintf(params.DriverPath, MAX_PATH, L"%ls\\INF\\winusb.inf", windows);
            params.Flags |= DI_ENUMSINGLEINF;
            params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
            if (!SetupDiSetDeviceInstallParamsW(set, &dev, &params))
            {
                error = lastError("SetupDiSetDeviceInstallParams");
                return false;
            }
            if (!SetupDiBuildDriverInfoList(set, &dev, SPDIT_CLASSDRIVER))
            {
                error = lastError("SetupDiBuildDriverInfoList");
                return false;
            }
            for (DWORD i = 0;; ++i)
            {
                SP_DRVINFO_DATA_W drv = {};
                drv.cbSize = sizeof drv;
                if (!SetupDiEnumDriverInfoW(set, &dev, SPDIT_CLASSDRIVER, i, &drv))
                    break;
                std::vector<BYTE> detailBuffer(8192);
                auto *detail = reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W *>(detailBuffer.data());
                detail->cbSize = sizeof(SP_DRVINFO_DETAIL_DATA_W);
                if (!SetupDiGetDriverInfoDetailW(set, &dev, &drv, detail, static_cast<DWORD>(detailBuffer.size()),
                                                 nullptr))
                    continue;
                if (startsWith(detail->HardwareID, L"USB\\MS_COMP_WINUSB"))
                {
                    if (!SetupDiSetSelectedDriverW(set, &dev, &drv))
                    {
                        error = lastError("SetupDiSetSelectedDriver");
                        return false;
                    }
                    chosen = drv;
                    return true;
                }
            }
            error = "winusb.inf offered no WinUsb Device for the camera";
            return false;
        }
    } // namespace

    const char *name(Status s)
    {
        switch (s)
        {
        case Status::Absent: return "no EyeToy plugged in";
        case Status::NoDriver: return "plugged in, no driver on its camera";
        case Status::WinUsb: return "ready (WinUSB)";
        case Status::Other: return "bound to another driver";
        }
        return "?";
    }

    Status status(std::string *detail)
    {
        SP_DEVINFO_DATA dev;
        std::wstring instance;
        HDEVINFO set = findCamera(dev, instance);
        if (!set)
            return Status::Absent;
        const std::wstring service = stringProperty(set, dev, SPDRP_SERVICE);
        SetupDiDestroyDeviceInfoList(set);
        if (detail)
            *detail = narrow(instance) + ", driver service \"" + narrow(service) + "\"";
        if (service.empty())
            return Status::NoDriver;
        return _wcsicmp(service.c_str(), L"WinUSB") == 0 ? Status::WinUsb : Status::Other;
    }

    bool install(std::string &error)
    {
        SP_DEVINFO_DATA dev;
        std::wstring instance;
        HDEVINFO set = findCamera(dev, instance);
        if (!set)
        {
            error = "no EyeToy plugged in";
            return false;
        }
        bool ok = writeInterfaceGuid(set, dev, error);
        SP_DRVINFO_DATA_W drv = {};
        if (ok && !selectWinUsb(set, dev, drv, error))
        {
            // A device that never installed has no class: list winusb.inf's class (USBDevice) for it and try again.
            SetupDiDestroyDriverInfoList(set, &dev, SPDIT_CLASSDRIVER);
            static const wchar_t kClass[] = L"{88BAE032-5A81-49f0-BC3D-A4FF138216D6}";
            if (!SetupDiSetDeviceRegistryPropertyW(set, &dev, SPDRP_CLASSGUID, reinterpret_cast<const BYTE *>(kClass),
                                                   sizeof kClass))
            {
                error += "; " + lastError("setting the USBDevice class");
                ok = false;
            }
            else
            {
                dev.ClassGuid = kUsbDeviceClass;
                error.clear();
                ok = selectWinUsb(set, dev, drv, error);
            }
        }
        if (ok)
        {
            BOOL reboot = FALSE;
            if (!DiInstallDevice(nullptr, set, &dev, &drv, 0, &reboot))
            {
                error = lastError("DiInstallDevice");
                ok = false;
            }
        }
        SetupDiDestroyDeviceInfoList(set);
        return ok;
    }

    int runElevated(const std::wstring &argument)
    {
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        SHELLEXECUTEINFOW info = {};
        info.cbSize = sizeof info;
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        info.lpVerb = L"runas";
        info.lpFile = self;
        info.lpParameters = argument.c_str();
        info.nShow = SW_HIDE;
        if (!ShellExecuteExW(&info) || !info.hProcess)
            return -1;
        WaitForSingleObject(info.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(info.hProcess, &code);
        CloseHandle(info.hProcess);
        return static_cast<int>(code);
    }

    bool askAndInstall()
    {
        const int answer = MessageBoxW(
            nullptr,
            L"Your EyeToy is plugged in, but Windows has no driver for its camera.\n\n"
            L"EyeToy: Play can set it up with Windows' own USB driver (WinUSB). Nothing is downloaded, and the "
            L"EyeToy's microphone is not changed.\n\n"
            L"Windows will ask for permission next. This is needed only once.",
            L"EyeToy: Play - set up the EyeToy", MB_OKCANCEL | MB_ICONINFORMATION | MB_TOPMOST);
        if (answer != IDOK)
        {
            std::fprintf(stderr, "[eyetoy:camera] the EyeToy's set-up was declined\n");
            return false;
        }
        const int code = runElevated(L"--setup-eyetoy-camera");
        std::string detail;
        const Status s = status(&detail);
        std::fprintf(stderr, "[eyetoy:camera] the EyeToy's set-up: exit %d, %s (%s)\n", code, name(s), detail.c_str());
        if (s != Status::WinUsb)
            MessageBoxW(nullptr,
                        L"The EyeToy could not be set up, so the game will run without its picture.\n\n"
                        L"You can try again the next time you start the game.",
                        L"EyeToy: Play - set up the EyeToy", MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return s == Status::WinUsb;
    }

    int setupCommand()
    {
        if (status() == Status::WinUsb)
            return 0;
        std::string error;
        if (!install(error))
        {
            std::fprintf(stderr, "[eyetoy:camera] the EyeToy's set-up failed: %s\n", error.c_str());
            return 1;
        }
        return 0;
    }
} // namespace eyetoy::winusb
#endif
