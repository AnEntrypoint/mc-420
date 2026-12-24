#ifndef ALOOP_USB_RECORDER_H
#define ALOOP_USB_RECORDER_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace aloop {

class UsbRecorder {
public:
    static constexpr std::chrono::milliseconds kDrainPeriod{1000};
    static constexpr int kDrainNice = 10;

    UsbRecorder(std::string mountPoint, int sampleRate, int chunkMinutes, int chunkCount);
    ~UsbRecorder();

    UsbRecorder(const UsbRecorder&) = delete;
    UsbRecorder& operator=(const UsbRecorder&) = delete;

    void pushBlock(const float* samples, int n);
    void start();
    void poll() { start(); }
    void requestDrain();

    bool recording() const { return m_recording.load(std::memory_order_relaxed); }
    uint64_t overruns() const { return m_droppedBlocks.load(std::memory_order_relaxed); }
    uint64_t droppedSamples() const { return m_droppedSamples.load(std::memory_order_relaxed); }
    uint64_t drains() const { return m_drains.load(std::memory_order_relaxed); }
    uint64_t bufferedSamples() const {
        return m_writeCount.load(std::memory_order_acquire) - m_readCount.load(std::memory_order_acquire);
    }
    uint64_t ringCapacity() const { return m_ringCapacity; }

private:
    static constexpr std::chrono::milliseconds kMountCheckPeriod{1000};
    bool isMounted() const;
    bool mountedNow();
    int effectiveChunkCount() const;
    bool beginRecording();
    void endRecording(const char* reason);
    bool openChunk(int index);
    void finalizeChunk();
    bool drainToFile();
    void serviceDrive();
    void drainLoop();
    void writeWavHeader(int fd, uint32_t dataBytes) const;

    std::string m_mountPoint;
    std::string m_recordDir;
    int m_sampleRate;
    int m_chunkCount;
    uint64_t m_chunkMaxSamples;

    int16_t* m_ring;
    uint64_t m_ringCapacity;
    std::atomic<uint64_t> m_writeCount{0};
    std::atomic<uint64_t> m_readCount{0};
    std::atomic<uint64_t> m_droppedBlocks{0};
    std::atomic<uint64_t> m_droppedSamples{0};
    std::atomic<uint64_t> m_drains{0};

    std::atomic<bool> m_recording{false};
    bool m_mounted = false;
    std::chrono::steady_clock::time_point m_nextMountCheck{};
    int m_fd = -1;
    int m_chunkIndex = 0;
    int m_effectiveChunkCount = 0;
    uint64_t m_chunkSamplesWritten = 0;

    std::mutex m_wakeLock;
    std::condition_variable m_wake;
    bool m_stopping = false;
    bool m_drainRequested = false;
    std::once_flag m_started;
    std::thread m_drainer;
};

}
#endif
