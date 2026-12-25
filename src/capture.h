#pragma once

#include "common.h"

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

class CaptureEngine {
public:
    CaptureEngine() = default;
    ~CaptureEngine();

    // Async screenshot (posts WM_APP_SHOT_FINISHED to hwnd)
    bool TakeScreenshotAsync(HWND notifyHwnd, const std::wstring& saveDir);

    // Start / Stop async MP4 screen recording (posts WM_APP_REC_FINISHED on completion/error)
    bool StartRecording(HWND notifyHwnd, const std::wstring& saveDir, int fps, bool recordAudio);
    void StopRecording();
    void StopRecordingAndWait();

    bool IsRecording() const { return m_recording.load(); }
    uint64_t GetRecordingElapsedSeconds() const;

    // Retrieves and clears the captured 16:9 BGRA thumbnail from the most recently finished recording
    bool TakeLastRecThumbnail(int& outW, int& outH, std::vector<uint8_t>& outBgra, uint64_t& outDurSecs);

private:
    void RecorderThreadProc(HWND notifyHwnd, std::wstring outPath, HMONITOR targetMon, int fps, bool recordAudio);

    std::atomic<bool>     m_shotBusy{false};
    std::atomic<bool>     m_recording{false};
    std::atomic<bool>     m_stopReq{false};
    std::atomic<uint64_t> m_recStartTick{0};
    std::thread           m_recThread;

    std::mutex            m_thumbMutex;
    int                   m_thumbW = 0;
    int                   m_thumbH = 0;
    uint64_t              m_lastRecDurSecs = 0;
    std::vector<uint8_t>  m_thumbBgra;
};
