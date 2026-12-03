// The camera's pictures from Windows' Media Foundation: a video file, or the webcam in the window build
// (runtime/eyetoy_camera_mf.cpp).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace eyetoy::cameramf
{
    // A picture as Y, Cb and Cr planes of width x height bytes each; serial counts the pictures.
    struct Frame
    {
        uint32_t width = 0, height = 0;
        uint64_t serial = 0;
        std::vector<uint8_t> y, cb, cr;
    };

#ifdef _WIN32
    // A video file Windows can play. Its pictures in the game's time: the one at `time100ns` from the start, looping.
    bool openFile(const std::string &path);
    const Frame *fileFrameAt(int64_t time100ns);
    void fileRestart();
#ifdef EYETOY_WITH_WINDOW
    // The webcam (its index among Windows' video capture devices), read by a thread; its newest picture into `out`
    // when there is a new one. False while there is none yet.
    bool openWebcam(int index);
    bool webcamFrame(Frame &out);
#endif
    void close();
#endif
} // namespace eyetoy::cameramf
