// The camera's pictures from Windows' Media Foundation: a video file (any format Windows plays: MP4, AVI, WMV...) or,
// in the window build only, the PC's webcam (runtime/eyetoy_camera.cpp chooses; docs/RECOMP_NOTES.md, "The camera").
// Both go through a source reader that hands out RGB32 frames, converted here to Y, Cb and Cr (BT.601, video range,
// as the clips' YUV4MPEG2 is).
//
// A file is read on demand, in the game's time: each acquire reads on to the frame due at that time, and the file
// loops. The webcam runs at its own rate: a thread reads its frames as they come and keeps the newest. It is opened
// only when the game starts the camera, and never by a headless or hidden run (the headless build has no webcam code).
#include "eyetoy_camera_mf.h"
#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace eyetoy::cameramf
{
    namespace
    {
        template <class T>
        void release(T *&p)
        {
            if (p)
                p->Release();
            p = nullptr;
        }

        struct Reader
        {
            IMFSourceReader *reader = nullptr;
            IMFMediaSource *device = nullptr;
            uint32_t width = 0, height = 0;
            LONG stride = 0;
            bool started = false;
        } g_reader;

        Frame g_latest;                // the webcam's newest frame (the thread's), or the file's current one
        std::mutex g_lock;
        std::thread g_thread;
        std::atomic<bool> g_stop{false};
        bool g_webcam = false;
        int64_t g_fileTime = -1;       // the file's current frame's time (100 ns), -1: none read yet
        int64_t g_previousTime = -1;
        int64_t g_fileLength = 0;      // known at the file's first end
        int64_t g_firstStamp = -1;     // the first frame's time in the file

        bool start()
        {
            if (g_reader.started)
                return true;
            CoInitializeEx(nullptr, COINIT_MULTITHREADED); // or already initialised by the window, as it may be
            if (FAILED(MFStartup(MF_VERSION)))
            {
                std::fprintf(stderr, "[eyetoy:camera] Media Foundation does not start\n");
                return false;
            }
            g_reader.started = true;
            return true;
        }

        // The reader's output: RGB32, its size and row stride (negative: bottom-up).
        bool configure()
        {
            IMFMediaType *type = nullptr;
            MFCreateMediaType(&type);
            type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            HRESULT hr = g_reader.reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
            release(type);
            if (FAILED(hr))
            {
                std::fprintf(stderr, "[eyetoy:camera] the video gives no RGB32 frames (0x%08lx)\n", static_cast<unsigned long>(hr));
                return false;
            }
            g_reader.reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
            g_reader.reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
            if (FAILED(g_reader.reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &type)))
                return false;
            UINT32 w = 0, h = 0;
            MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &w, &h);
            UINT32 stride = 0;
            if (FAILED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)))
            {
                LONG s = 0;
                MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, w, &s);
                stride = static_cast<UINT32>(s);
            }
            release(type);
            g_reader.width = w;
            g_reader.height = h;
            g_reader.stride = static_cast<LONG>(stride);
            return w && h && w <= 4096 && h <= 4096;
        }

        // A sample's picture into `out` (Y, Cb, Cr at full size).
        bool convert(IMFSample *sample, Frame &out)
        {
            IMFMediaBuffer *buffer = nullptr;
            if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
                return false;
            BYTE *data = nullptr;
            DWORD length = 0;
            bool ok = false;
            const uint32_t w = g_reader.width, h = g_reader.height;
            const LONG stride = g_reader.stride ? g_reader.stride : static_cast<LONG>(w * 4);
            const size_t rowBytes = static_cast<size_t>(stride < 0 ? -stride : stride);
            if (SUCCEEDED(buffer->Lock(&data, nullptr, &length)) && length >= rowBytes * h && rowBytes >= w * 4)
            {
                out.width = w;
                out.height = h;
                out.y.resize(size_t(w) * h);
                out.cb.resize(size_t(w) * h);
                out.cr.resize(size_t(w) * h);
                for (uint32_t row = 0; row < h; ++row)
                {
                    const BYTE *p = data + (stride < 0 ? size_t(h - 1 - row) : size_t(row)) * rowBytes;
                    for (uint32_t x = 0; x < w; ++x, p += 4)
                    {
                        const int b = p[0], g = p[1], r = p[2];
                        const size_t i = size_t(row) * w + x;
                        out.y[i] = static_cast<uint8_t>(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
                        out.cb[i] = static_cast<uint8_t>(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
                        out.cr[i] = static_cast<uint8_t>(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
                    }
                }
                ++out.serial;
                ok = true;
                buffer->Unlock();
            }
            release(buffer);
            return ok;
        }

        void webcamThread()
        {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            Frame frame;
            while (!g_stop.load())
            {
                DWORD flags = 0;
                IMFSample *sample = nullptr;
                const HRESULT hr = g_reader.reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, nullptr, &sample);
                if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)))
                {
                    std::fprintf(stderr, "[eyetoy:camera] the webcam stopped (0x%08lx)\n", static_cast<unsigned long>(hr));
                    release(sample);
                    break;
                }
                if (sample && convert(sample, frame))
                {
                    std::lock_guard<std::mutex> l(g_lock);
                    frame.serial = g_latest.serial + 1;
                    std::swap(g_latest, frame);
                }
                release(sample);
            }
            CoUninitialize();
        }
    } // namespace

    bool openFile(const std::string &path)
    {
        if (!start())
            return false;
        IMFAttributes *attributes = nullptr;
        MFCreateAttributes(&attributes, 1);
        attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE); // the conversion to RGB32
        const std::wstring wide(path.begin(), path.end());
        const HRESULT hr = MFCreateSourceReaderFromURL(wide.c_str(), attributes, &g_reader.reader);
        release(attributes);
        if (FAILED(hr))
        {
            std::fprintf(stderr, "[eyetoy:camera] video %s: Windows cannot read it (0x%08lx)\n", path.c_str(), static_cast<unsigned long>(hr));
            return false;
        }
        if (!configure())
            return false;
        std::printf("[eyetoy:camera] video %s: %ux%u (Media Foundation)\n", path.c_str(), g_reader.width, g_reader.height);
        return true;
    }

    void fileRestart()
    {
        PROPVARIANT start;
        PropVariantInit(&start);
        start.vt = VT_I8;
        start.hVal.QuadPart = 0;
        g_reader.reader->SetCurrentPosition(GUID_NULL, start);
        PropVariantClear(&start);
        g_fileTime = -1;
    }

    const Frame *fileFrameAt(int64_t time100ns)
    {
        if (!g_reader.reader || g_webcam)
            return nullptr;
        // Looping: the time within the file, once its length is known (at its first end). A time behind the frame read
        // (the loop, or the game starting the camera again: its time starts again) reads the file from its start.
        if (g_fileLength > 0)
            time100ns %= g_fileLength;
        if (g_fileTime > time100ns + 2000000) // more than 0.2 s back
            fileRestart();
        // Read on to the first frame at or after `time`.
        for (int guard = 0; guard < 600 && g_fileTime < time100ns; ++guard)
        {
            DWORD flags = 0;
            LONGLONG stamp = 0;
            IMFSample *sample = nullptr;
            const HRESULT hr = g_reader.reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &stamp, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR))
            {
                release(sample);
                break;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            {
                release(sample);
                if (g_fileTime <= 0)
                    break; // nothing in it
                // Its length: the last frame's start and one frame more (that frame's distance from the one before).
                g_fileLength = g_fileTime + std::max<int64_t>(g_fileTime - g_previousTime, 1);
                time100ns %= g_fileLength;
                fileRestart();
                continue;
            }
            if (sample && convert(sample, g_latest))
            {
                // Times from the file's first frame (an MP4's first frame may start later than 0: its decoder's delay).
                if (g_firstStamp < 0)
                    g_firstStamp = stamp;
                g_previousTime = g_fileTime;
                g_fileTime = stamp - g_firstStamp;
            }
            release(sample);
        }
        return g_latest.serial ? &g_latest : nullptr;
    }

#ifdef EYETOY_WITH_WINDOW
    bool openWebcam(int index)
    {
        if (!start())
            return false;
        IMFAttributes *attributes = nullptr;
        MFCreateAttributes(&attributes, 1);
        attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        IMFActivate **devices = nullptr;
        UINT32 count = 0;
        HRESULT hr = MFEnumDeviceSources(attributes, &devices, &count);
        release(attributes);
        if (FAILED(hr) || count == 0)
        {
            std::fprintf(stderr, "[eyetoy:camera] no webcam found\n");
            return false;
        }
        const UINT32 pick = index >= 0 && static_cast<UINT32>(index) < count ? static_cast<UINT32>(index) : 0;
        wchar_t *name = nullptr;
        UINT32 nameLength = 0;
        devices[pick]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &nameLength);
        hr = devices[pick]->ActivateObject(IID_PPV_ARGS(&g_reader.device));
        std::printf("[eyetoy:camera] webcam %u of %u: %ls\n", pick, count, name ? name : L"?");
        CoTaskMemFree(name);
        for (UINT32 i = 0; i < count; ++i)
            devices[i]->Release();
        CoTaskMemFree(devices);
        if (FAILED(hr))
        {
            std::fprintf(stderr, "[eyetoy:camera] the webcam does not open (0x%08lx)\n", static_cast<unsigned long>(hr));
            return false;
        }
        MFCreateAttributes(&attributes, 1);
        attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        hr = MFCreateSourceReaderFromMediaSource(g_reader.device, attributes, &g_reader.reader);
        release(attributes);
        if (FAILED(hr) || !configure())
        {
            std::fprintf(stderr, "[eyetoy:camera] the webcam gives no pictures (0x%08lx)\n", static_cast<unsigned long>(hr));
            return false;
        }
        std::printf("[eyetoy:camera] webcam: %ux%u\n", g_reader.width, g_reader.height);
        g_webcam = true;
        g_stop = false;
        g_thread = std::thread(webcamThread);
        return true;
    }

    bool webcamFrame(Frame &out)
    {
        std::lock_guard<std::mutex> l(g_lock);
        if (!g_latest.serial || g_latest.serial == out.serial)
            return g_latest.serial != 0;
        out = g_latest;
        return true;
    }
#endif

    void close()
    {
        g_stop = true;
        if (g_thread.joinable())
            g_thread.join();
        release(g_reader.reader);
        if (g_reader.device)
        {
            g_reader.device->Shutdown();
            release(g_reader.device);
        }
        if (g_reader.started)
            MFShutdown();
        g_reader.started = false;
        g_webcam = false;
    }
} // namespace eyetoy::cameramf
#endif
