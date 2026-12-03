// The EyeToy through WinUSB (runtime/eyetoy_ov519.h). Every register write below is the game's own driver's
// (OV519.IRX, by function), with its order; docs/RECOMP_NOTES.md, "The EyeToy itself", lists where each comes from.
#ifdef _WIN32
#ifndef UNICODE
#define UNICODE
#endif
#include "eyetoy_ov519.h"
#include "eyetoy_winusb_setup.h"
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <usb.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace eyetoy::ov519
{
    namespace
    {
        // 8 ms of the full-speed stream a transfer, 16 kept queued (128 ms). A frame is handed over when the transfer
        // holding its end completes, and the game takes only the newest: with 64 ms transfers it saw a new picture
        // every 64 ms (15 a second), too few for its motion buttons to see a wave.
        constexpr ULONG kPacketsPerTransfer = 8;
        constexpr int kTransfers = 16;

        struct Device
        {
            HANDLE file = INVALID_HANDLE_VALUE;
            WINUSB_INTERFACE_HANDLE usb = nullptr;
            UCHAR pipe = 0;
            ULONG packetBytes = 0;
            UCHAR alternate = 0;
            int width = 0, height = 0; // the picture the camera was set to
            std::vector<uint8_t> buffer;
            WINUSB_ISOCH_BUFFER_HANDLE isoch = nullptr;
            std::thread reader;
            std::atomic<bool> stop{false};
        };
        Device g_dev;
        bool g_open = false;

        std::mutex g_lock;            // the newest packet and the counters
        std::vector<uint8_t> g_ready; // the newest whole packet
        ipum::Picture g_readyPicture; // the newest picture decoded
        bool g_havePicture = false;
        uint32_t g_readySequence = 0;
        bool g_readyNew = false;
        Stats g_stats;

        std::string lastError(const char *what)
        {
            char buffer[160];
            std::snprintf(buffer, sizeof buffer, "%s failed (error %lu)", what, static_cast<unsigned long>(GetLastError()));
            return buffer;
        }

        GUID interfaceGuid()
        {
            GUID g = {};
            unsigned long a = 0;
            unsigned b = 0, c = 0, d[8] = {};
            std::sscanf(winusb::kInterfaceGuid, "{%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}", &a, &b, &c, &d[0], &d[1], &d[2],
                        &d[3], &d[4], &d[5], &d[6], &d[7]);
            g.Data1 = a;
            g.Data2 = static_cast<unsigned short>(b);
            g.Data3 = static_cast<unsigned short>(c);
            for (int i = 0; i < 8; ++i)
                g.Data4[i] = static_cast<unsigned char>(d[i]);
            return g;
        }

        // The path of the camera's WinUSB interface, or empty.
        std::wstring devicePath()
        {
            const GUID guid = interfaceGuid();
            HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
            if (set == INVALID_HANDLE_VALUE)
                return {};
            std::wstring path;
            SP_DEVICE_INTERFACE_DATA data = {};
            data.cbSize = sizeof data;
            if (SetupDiEnumDeviceInterfaces(set, nullptr, &guid, 0, &data))
            {
                std::vector<BYTE> detailBuffer(1024);
                auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(detailBuffer.data());
                detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
                if (SetupDiGetDeviceInterfaceDetailW(set, &data, detail, static_cast<DWORD>(detailBuffer.size()), nullptr,
                                                     nullptr))
                    path = detail->DevicePath;
            }
            SetupDiDestroyDeviceInfoList(set);
            return path;
        }

        // register_write / register_read: vendor requests 1 to the OV519, the register in wIndex.
        bool reg(uint8_t r, uint8_t value)
        {
            WINUSB_SETUP_PACKET s = {0x40, 1, 0, r, 1};
            ULONG done = 0;
            return WinUsb_ControlTransfer(g_dev.usb, s, &value, 1, &done, nullptr) != FALSE;
        }
        int regRead(uint8_t r)
        {
            WINUSB_SETUP_PACKET s = {0xc0, 1, 0, r, 1};
            UCHAR value = 0;
            ULONG done = 0;
            return WinUsb_ControlTransfer(g_dev.usb, s, &value, 1, &done, nullptr) && done == 1 ? value : -1;
        }
        bool regMasked(uint8_t r, uint8_t value, uint8_t mask)
        {
            const int old = regRead(r);
            return old >= 0 && reg(r, static_cast<uint8_t>((old & ~mask) | (value & mask)));
        }
        // i2c_register_write / i2c_register_read: the sensor (OV7648) behind the OV519's I2C master.
        bool i2c(uint8_t r, uint8_t value) { return reg(0x42, r) && reg(0x45, value) && reg(0x47, 1); }
        int i2cRead(uint8_t r)
        {
            if (!reg(0x43, r) || !reg(0x47, 3) || !reg(0x47, 5))
                return -1;
            return regRead(0x45);
        }
        bool i2cMasked(uint8_t r, uint8_t value, uint8_t mask)
        {
            const int old = i2cRead(r);
            return old >= 0 && i2c(r, static_cast<uint8_t>((old & ~mask) | (value & mask)));
        }

        struct Write
        {
            uint8_t r, v;
        };

        // set_auto_compression, at compression level 0 (the driver's until the game sets one).
        bool autoCompression(int fps, int level = 0)
        {
            const int q = level * 2 + 4;
            const int floor = fps >= 31 ? 0x20 : 0x1c;
            return reg(0xa4, static_cast<uint8_t>(q)) && reg(0xa5, static_cast<uint8_t>(q < floor ? floor : q));
        }

        // set_frame_rate (and camera_set_mode, which it ends with), for the driver's width, height and frame rate.
        bool frameRate(int width, int height, int fps)
        {
            bool ok = reg(0x16, width <= 160 ? static_cast<uint8_t>((160 / width) * 17) : 0);
            for (Write w : {Write{0x24, 0x30}, {0x25, 0x7a}, {0x67, 0x14}, {0x74, 0x20}})
                ok = ok && i2c(w.r, w.v);
            if (fps == 60 && width >= 320)
                ok = ok && reg(0x59, 0) && i2c(0x28, 0x20) && i2c(0x2d, 0x01);
            else
                ok = ok && reg(0x59, 2) && i2c(0x28, 0x00) && i2c(0x2d, 0x41);
            ok = ok && i2c(0x11, fps >= 31 ? 0 : 1);
            for (Write w : {Write{0xa2, 0x20}, {0xa3, 0x20}, {0xe1, 0x30}, {0xe2, 0x78}})
                ok = ok && reg(w.r, w.v);
            ok = ok && autoCompression(fps);
            for (Write w : {Write{0xe0, 0x00}, {0xe3, 0xef}, {0xe4, 0x82}, {0xe5, 0x82}, {0xe7, 0x04}, {0xe8, 0x04}})
                ok = ok && reg(w.r, w.v);
            const bool fifty = fps == 25 || fps == 50;
            for (int i = 0; i < 2; ++i)
                ok = ok && i2c(0x2a, fifty ? 0x92 : 0x12) && i2c(0x2b, fifty ? 0x98 : 0x00);
            ok = ok && reg(0x51, 0);
            // camera_set_mode
            ok = ok && reg(0x10, static_cast<uint8_t>(width / 16)) && reg(0x11, static_cast<uint8_t>(height / 8));
            for (uint8_t r : {0x12, 0x13, 0x14, 0x15})
                ok = ok && reg(r, 0);
            return ok && reg(0x25, 1);
        }

        // camera_init: the bridge, then the sensor (checked by its manufacturer id, 0x7f 0xa2), then the mode.
        bool cameraInit(int width, int height, int fps, std::string &error)
        {
            static const Write bridge[] = {
                {0x5a, 0x6d}, {0x53, 0xff}, {0x54, 0xff}, {0x5d, 0x03}, {0x51, 0x0f}, {0x51, 0x00}, {0x5d, 0x03},
                {0x53, 0x9f}, {0x54, 0x0f}, {0x37, 0x00}, {0x20, 0x0d}, {0x21, 0x38}, {0x55, 0x02}, {0x22, 0x1d},
                {0x17, 0x50}, {0x37, 0x01}, {0x40, 0xff}, {0x46, 0x00}, {0x48, 0x00}, {0x72, 0xee}, {0x71, 0x00},
                {0x26, 0x00}, {0x23, 0xff}, {0x23, 0xff}, {0x41, 0x42}, {0x44, 0x43},
            };
            for (Write w : bridge)
                if (!reg(w.r, w.v))
                {
                    error = lastError("writing the OV519's registers");
                    return false;
                }
            i2c(0x12, 0x80); // the sensor's reset
            Sleep(10);
            const int mid0 = i2cRead(0x1c), mid1 = i2cRead(0x1d);
            if (mid0 != 0x7f || mid1 != 0xa2)
            {
                char text[96];
                std::snprintf(text, sizeof text, "the camera's sensor did not answer (id %02x %02x)", mid0 & 0xff,
                              mid1 & 0xff);
                error = text;
                return false;
            }
            for (int i = 0; i < 3; ++i)
                i2c(0x12, 0x80);
            Sleep(10);
            static const Write sensor1[] = {{0x03, 0xa4}, {0x04, 0x30}, {0x05, 0x88}, {0x06, 0x60}, {0x11, 0x00},
                                            {0x12, 0x05}};
            static const Write sensor2[] = {
                {0x10, 0x82}, {0x13, 0xa3}, {0x14, 0x24}, {0x15, 0x14}, {0x1f, 0x41}, {0x23, 0xde}, {0x26, 0xa2},
                {0x27, 0xe2}, {0x28, 0x20}, {0x2f, 0x9d}, {0x30, 0x00}, {0x31, 0xc4}, {0x60, 0xa6}, {0x61, 0xe0},
                {0x62, 0x88}, {0x63, 0x11}, {0x64, 0x89}, {0x65, 0x00}, {0x67, 0x94}, {0x68, 0x7a}, {0x69, 0x08},
                {0x6c, 0x11}, {0x6d, 0x33}, {0x6e, 0x22}, {0x6f, 0x00}, {0x74, 0x20}, {0x75, 0x06}, {0x77, 0xc4},
                {0x14, 0x24}, {0x26, 0xa2}, {0x17, 0x1c}, {0x18, 0xbc}, {0x12, 0x45}, {0x20, 0xd2}, {0x15, 0x00},
            };
            bool ok = true;
            for (Write w : sensor1)
                ok = ok && i2c(w.r, w.v);
            ok = ok && i2cMasked(0x00, 0x00, 0x3f);
            for (Write w : sensor2)
                ok = ok && i2c(w.r, w.v);
            ok = ok && frameRate(width, height, fps) && reg(0xa0, 0x42) && reg(0x51, 0x00);
            if (!ok)
                error = lastError("setting up the camera's sensor");
            return ok;
        }

        // usb_data_ready, one isochronous packet: 16-byte chunks; "ff ff ff 50" starts a frame, "ff ff ff 51" ends it
        // (whole when its byte 9 is 0), chunks of ff ff ff ff are padding.
        // A padding chunk: its first word all ones (the driver's test), or with EYETOY_OV519_PADDING=all, all 16 bytes.
        bool padding(const uint8_t *c)
        {
            static const bool whole = [] { const char *v = std::getenv("EYETOY_OV519_PADDING"); return v && v[0] == 'a'; }();
            const int n = whole ? 16 : 4;
            for (int i = 0; i < n; ++i)
                if (c[i] != 0xff)
                    return false;
            return true;
        }

        struct Assembler
        {
            std::vector<uint8_t> frame;
            bool started = false;
            uint32_t sequence = 0;

            void packet(const uint8_t *p, ULONG length)
            {
                {
                    std::lock_guard<std::mutex> lock(g_lock);
                    ++g_stats.packets;
                    g_stats.unevenPackets += (length % 16) != 0;
                    g_stats.longestPacket = std::max<uint64_t>(g_stats.longestPacket, length);
                }
                ULONG at = 0;
                if (length >= 16 && p[0] == 0xff && p[1] == 0xff && p[2] == 0xff && p[3] == 0x50)
                {
                    if (started)
                    {
                        std::lock_guard<std::mutex> lock(g_lock);
                        ++g_stats.dropped;
                    }
                    started = true;
                    frame.clear();
                    at = 16;
                }
                else if (length >= 16 && p[0] == 0xff && p[1] == 0xff && p[2] == 0xff && p[3] == 0x51)
                {
                    if (started)
                    {
                        frame.insert(frame.end(), 16, 0);
                        finish(p[9] == 0);
                    }
                    started = false;
                    return;
                }
                if (!started)
                    return;
                for (; at + 16 <= length; at += 16)
                    if (!padding(p + at))
                        frame.insert(frame.end(), p + at, p + at + 16);
                    else
                    {
                        std::lock_guard<std::mutex> lock(g_lock);
                        ++g_stats.paddingChunks;
                    }
            }

            ipum::Picture work; // decoded here, on the reader's thread: the game's thread only takes the picture

            void finish(bool whole)
            {
                if (!whole || frame.size() < 16)
                {
                    std::lock_guard<std::mutex> lock(g_lock);
                    ++g_stats.dropped;
                    return;
                }
                // send_frame_to_ee: the packet's length at +4.
                const uint32_t n = static_cast<uint32_t>(frame.size());
                std::memcpy(frame.data() + 4, &n, 4);
                // The picture: a packet that does not decode keeps the last one (macroblocks it skips keep theirs).
                if (work.width != g_dev.width || work.height != g_dev.height)
                    work.resize(g_dev.width, g_dev.height);
                const bool decoded = ipum::decode(frame.data() + 16, frame.size() - 16, work);
                std::lock_guard<std::mutex> lock(g_lock);
                g_ready.swap(frame);
                if (decoded)
                {
                    g_readyPicture.width = work.width;
                    g_readyPicture.height = work.height;
                    g_readyPicture.y = work.y;
                    g_readyPicture.cb = work.cb;
                    g_readyPicture.cr = work.cr;
                    g_havePicture = true;
                }
                else
                    ++g_stats.undecoded;
                g_readySequence = ++sequence;
                g_readyNew = true;
                ++g_stats.frames;
                g_stats.bytes += n;
            }
        };

        void readerThread()
        {
            Device &d = g_dev;
            const ULONG transferBytes = kPacketsPerTransfer * d.packetBytes;
            OVERLAPPED ov[kTransfers] = {};
            std::vector<USBD_ISO_PACKET_DESCRIPTOR> descriptors(kTransfers * kPacketsPerTransfer);
            Assembler assembler;
            for (auto &o : ov)
                o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            auto submit = [&](int i, bool continueStream) {
                ResetEvent(ov[i].hEvent);
                if (!WinUsb_ReadIsochPipeAsap(d.isoch, i * transferBytes, transferBytes, continueStream,
                                              kPacketsPerTransfer, &descriptors[i * kPacketsPerTransfer], &ov[i]) &&
                    GetLastError() != ERROR_IO_PENDING)
                    return false;
                return true;
            };
            bool ok = true;
            for (int i = 0; i < kTransfers && ok; ++i)
                ok = submit(i, i > 0);
            for (int i = 0; ok && !d.stop; i = (i + 1) % kTransfers)
            {
                ULONG done = 0;
                const bool got = WinUsb_GetOverlappedResult(d.usb, &ov[i], &done, TRUE) != FALSE;
                if (std::getenv("EYETOY_OV519_DEBUG"))
                {
                    static int shown = 0;
                    if (shown < 8)
                    {
                        ++shown;
                        const USBD_ISO_PACKET_DESCRIPTOR *pd = &descriptors[i * kPacketsPerTransfer];
                        std::fprintf(stderr, "[ov519] transfer %d: got %d done %lu, sizeof descriptor %zu; offset/length:", i,
                                     got, done, sizeof(USBD_ISO_PACKET_DESCRIPTOR));
                        for (ULONG k = 0; k < kPacketsPerTransfer; ++k)
                            std::fprintf(stderr, " %lu/%lu", pd[k].Offset, pd[k].Length);
                        std::fprintf(stderr, "\n");
                    }
                    if (!got)
                        std::fprintf(stderr, "[ov519] transfer %d failed: error %lu\n", i, GetLastError());
                }
                if (d.stop)
                    break;
                if (got)
                    for (ULONG k = 0; k < kPacketsPerTransfer; ++k)
                    {
                        const USBD_ISO_PACKET_DESCRIPTOR &pd = descriptors[i * kPacketsPerTransfer + k];
                        if (pd.Status != 0)
                        {
                            std::lock_guard<std::mutex> lock(g_lock);
                            ++g_stats.badPackets;
                            continue;
                        }
                        if (!pd.Length)
                        {
                            std::lock_guard<std::mutex> lock(g_lock);
                            ++g_stats.emptyPackets;
                        }
                        else
                            // Packet k is at k * the interval's bytes: the descriptors' Offset fields wrap to 0 after
                            // 50 packets on this machine's WinUSB (packets 50-63 would be read from 0-13), so they are
                            // not used.
                            assembler.packet(d.buffer.data() + i * transferBytes + k * d.packetBytes,
                                             std::min<ULONG>(pd.Length, d.packetBytes));
                    }
                // A gap (an error, or a late resubmit) restarts the stream instead of continuing it.
                if (!submit(i, got) && !submit(i, false))
                {
                    std::fprintf(stderr, "[eyetoy:camera] the EyeToy's stream stopped (error %lu)\n",
                                 static_cast<unsigned long>(GetLastError()));
                    ok = false;
                }
            }
            WinUsb_AbortPipe(d.usb, d.pipe);
            for (auto &o : ov)
            {
                ULONG done = 0;
                WinUsb_GetOverlappedResult(d.usb, &o, &done, TRUE);
                CloseHandle(o.hEvent);
            }
        }
    } // namespace

    bool open(int width, int height, int fps, std::string &error)
    {
        close();
        Device &d = g_dev;
        const std::wstring path = devicePath();
        if (path.empty())
        {
            error = "no EyeToy with WinUSB (" + std::string(winusb::name(winusb::status())) + ")";
            return false;
        }
        d.file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        if (d.file == INVALID_HANDLE_VALUE || !WinUsb_Initialize(d.file, &d.usb))
        {
            error = lastError("opening the EyeToy");
            close();
            return false;
        }
        // attach: the first alternate setting whose isochronous IN endpoint carries 896 bytes or more.
        d.packetBytes = 0;
        for (UCHAR alt = 0; alt < 16 && !d.packetBytes; ++alt)
        {
            USB_INTERFACE_DESCRIPTOR desc = {};
            if (!WinUsb_QueryInterfaceSettings(d.usb, alt, &desc))
                break;
            for (UCHAR e = 0; e < desc.bNumEndpoints; ++e)
            {
                WINUSB_PIPE_INFORMATION_EX pipe = {};
                if (WinUsb_QueryPipeEx(d.usb, alt, e, &pipe) && pipe.PipeType == UsbdPipeTypeIsochronous &&
                    (pipe.PipeId & 0x80) && pipe.MaximumPacketSize >= 0x380)
                {
                    d.alternate = alt;
                    d.pipe = pipe.PipeId;
                    d.packetBytes = pipe.MaximumBytesPerInterval ? pipe.MaximumBytesPerInterval : pipe.MaximumPacketSize;
                }
            }
        }
        if (!d.packetBytes)
        {
            error = "the EyeToy has no isochronous setting of 896 bytes";
            close();
            return false;
        }
        if (!WinUsb_SetCurrentAlternateSetting(d.usb, d.alternate))
        {
            error = lastError("choosing the EyeToy's interface setting");
            close();
            return false;
        }
        d.width = width;
        d.height = height;
        if (!cameraInit(width, height, fps, error))
        {
            close();
            return false;
        }
        regMasked(0x71, 1, 1); // the LED on (the driver's flash command, lit)
        d.buffer.assign(static_cast<size_t>(kTransfers) * kPacketsPerTransfer * d.packetBytes, 0);
        if (!WinUsb_RegisterIsochBuffer(d.usb, d.pipe, d.buffer.data(), static_cast<ULONG>(d.buffer.size()), &d.isoch))
        {
            error = lastError("WinUsb_RegisterIsochBuffer");
            close();
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g_stats = {};
            g_readyNew = false;
            g_havePicture = false;
        }
        d.stop = false;
        d.reader = std::thread(readerThread);
        g_open = true;
        return true;
    }

    void close()
    {
        Device &d = g_dev;
        d.stop = true;
        if (d.usb)
            WinUsb_AbortPipe(d.usb, d.pipe);
        if (d.reader.joinable())
            d.reader.join();
        if (d.isoch)
            WinUsb_UnregisterIsochBuffer(d.isoch);
        d.isoch = nullptr;
        if (d.usb)
        {
            regMasked(0x71, 0, 1); // the LED off
            WinUsb_SetCurrentAlternateSetting(d.usb, 0);
            WinUsb_Free(d.usb);
        }
        d.usb = nullptr;
        if (d.file != INVALID_HANDLE_VALUE)
            CloseHandle(d.file);
        d.file = INVALID_HANDLE_VALUE;
        g_open = false;
    }

    bool isOpen() { return g_open; }

    bool latestPacket(std::vector<uint8_t> &packet, ipum::Picture *picture, uint32_t *sequence)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_readyNew)
            return false;
        packet = g_ready;
        if (picture && g_havePicture)
        {
            picture->width = g_readyPicture.width;
            picture->height = g_readyPicture.height;
            picture->y = g_readyPicture.y;
            picture->cb = g_readyPicture.cb;
            picture->cr = g_readyPicture.cr;
        }
        if (sequence)
            *sequence = g_readySequence;
        g_readyNew = false;
        return true;
    }

    Stats stats()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_stats;
    }
} // namespace eyetoy::ov519
#endif
