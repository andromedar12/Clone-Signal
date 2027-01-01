#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <clap/clap.h>

#include "dsp/ChorusEngine.h"
#include "gui/PluginGui.h"
#include "plugin/Parameters.h"
#include "plugin/Presets.h"

namespace clone_signal {

// Wait-free single-producer / single-consumer ring buffer for lock-free UI -> Audio messaging.
template <typename T, uint32_t Capacity>
class SpscRingBuffer {
    static_assert((Capacity & (Capacity - 1u)) == 0u, "Capacity must be a power of 2");
public:
    bool push(const T& item) noexcept {
        const uint32_t w = write_.load(std::memory_order_relaxed);
        const uint32_t next = (w + 1u) & (Capacity - 1u);
        if (next == read_.load(std::memory_order_acquire)) {
            return false;
        }
        data_[w] = item;
        write_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(T& out) noexcept {
        const uint32_t r = read_.load(std::memory_order_relaxed);
        if (r == write_.load(std::memory_order_acquire)) {
            return false;
        }
        out = data_[r];
        read_.store((r + 1u) & (Capacity - 1u), std::memory_order_release);
        return true;
    }

    void clear() noexcept {
        read_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
    }

private:
    std::array<T, Capacity> data_{};
    std::atomic<uint32_t> write_{0u};
    std::atomic<uint32_t> read_{0u};
};

struct UiEvent {
    enum class Kind : uint8_t {
        GestureBegin,
        ParamValue,
        GestureEnd,
        SnapAll
    };
    Kind kind{Kind::ParamValue};
    uint32_t paramIndex{0};
    double value{0.0};
};

struct GuiTelemetrySnapshot {
    std::array<double, kParamCount> values{};
    std::array<double, kParamCount> modOffsets{};
    std::array<float, dsp::kMaxVoices> voiceMod{};
    std::array<float, dsp::kMaxVoices> voiceDelayMs{};
    float wetPeakL{0.0f};
    float wetPeakR{0.0f};
    float outPeakL{0.0f};
    float outPeakR{0.0f};
    int32_t activePreset{0};
};

class PluginInstance {
public:
    explicit PluginInstance(const clap_host_t* host);
    ~PluginInstance();

    clap_plugin_t* clapPlugin() noexcept { return &plugin_; }
    const clap_host_t* host() const noexcept { return host_; }

    // CLAP lifecycle
    bool init();
    bool activate(double sampleRate, uint32_t minFrames, uint32_t maxFrames);
    void deactivate();
    bool startProcessing();
    void stopProcessing();
    void reset();
    clap_process_status process(const clap_process_t* process);
    void flushParams(const clap_input_events_t* in, const clap_output_events_t* out);

    // State save/load
    bool saveState(const clap_ostream_t* stream);
    bool loadState(const clap_istream_t* stream);

    // Tail length in samples
    uint32_t getTailSamples() const noexcept;

    // Main-thread parameter access & GUI interaction (thread-safe & lock-free)
    double getParamValue(uint32_t idx) const noexcept;
    double getParamModOffset(uint32_t idx) const noexcept;
    int32_t getActivePresetIndex() const noexcept { return activePresetIndex_.load(std::memory_order_relaxed); }

    void uiBeginGesture(uint32_t idx);
    void uiSetParamValue(uint32_t idx, double plainValue);
    void uiEndGesture(uint32_t idx);
    void loadFactoryPreset(uint32_t presetIndex);

    void readGuiTelemetry(GuiTelemetrySnapshot& out) const noexcept;

    PluginGui& ensureGui();
    PluginGui* guiOrNull() noexcept { return gui_.get(); }
    void destroyGui();

private:
    void drainUiEvents(const clap_output_events_t* outEvents, bool emitToHost) noexcept;
    void applyIncomingEvent(const clap_event_header_t* hdr) noexcept;
    void requestHostFlushOrProcess() noexcept;
    void publishTelemetryToAtomics() noexcept;

    clap_plugin_t plugin_{};
    const clap_host_t* host_{nullptr};
    const clap_host_params_t* hostParams_{nullptr};
    const clap_host_state_t* hostState_{nullptr};

    dsp::ChorusEngine engine_{};
    double sampleRate_{48000.0};
    double hostTempoBpm_{120.0};
    bool isActive_{false};

    // Audio-thread authoritative parameter base values & CLAP non-destructive mod offsets
    std::array<double, kParamCount> audioValues_{};
    std::array<double, kParamCount> audioModOffsets_{};

    // Lock-free atomic mirrors read by main-thread / GUI & get_value()
    std::array<std::atomic<double>, kParamCount> sharedValues_{};
    std::array<std::atomic<double>, kParamCount> sharedModOffsets_{};
    std::array<std::atomic<float>, dsp::kMaxVoices> sharedVoiceMod_{};
    std::array<std::atomic<float>, dsp::kMaxVoices> sharedVoiceDelayMs_{};
    std::atomic<float> sharedWetPeakL_{0.0f};
    std::atomic<float> sharedWetPeakR_{0.0f};
    std::atomic<float> sharedOutPeakL_{0.0f};
    std::atomic<float> sharedOutPeakR_{0.0f};
    std::atomic<int32_t> activePresetIndex_{0};

    // Lock-free SPSC queue from UI/Main thread -> Audio thread
    SpscRingBuffer<UiEvent, 1024u> uiToAudioQueue_{};

    // Stable per-parameter cookie indices (0 .. kParamCount-1)
    std::array<uint32_t, kParamCount> paramCookies_{};

    std::unique_ptr<PluginGui> gui_;
};

} // namespace clone_signal

