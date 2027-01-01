#include "plugin/PluginInstance.h"
#include "plugin/PluginEntry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace clone_signal {

namespace {

constexpr uint32_t kStateMagic = 0x47495343u; // "CSIG"
constexpr uint32_t kStateVersion = 1u;

const char* const kPluginFeatures[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_CHORUS,
    CLAP_PLUGIN_FEATURE_FLANGER,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr,
};

const clap_plugin_descriptor_t kPluginDescriptor = {
    CLAP_VERSION,
    "com.clonesignal.chorus",
    "Clone-Signal",
    "Clone-Signal Audio",
    "https://github.com/Clone-Signal",
    "https://github.com/Clone-Signal",
    "https://github.com/Clone-Signal",
    "1.0.0",
    "Precision Analog BBD Chorus / Stereo Chorus / Ensemble",
    kPluginFeatures,
};

inline PluginInstance* fromClap(const clap_plugin_t* p) noexcept {
    return p ? static_cast<PluginInstance*>(p->plugin_data) : nullptr;
}

// ---------------------------------------------------------------------------
// CLAP Core Plugin Callbacks
// ---------------------------------------------------------------------------
bool CLAP_ABI cbInit(const clap_plugin_t* p) { return fromClap(p)->init(); }
void CLAP_ABI cbDestroy(const clap_plugin_t* p) { delete fromClap(p); }
bool CLAP_ABI cbActivate(const clap_plugin_t* p, double sr, uint32_t minF, uint32_t maxF) {
    return fromClap(p)->activate(sr, minF, maxF);
}
void CLAP_ABI cbDeactivate(const clap_plugin_t* p) { fromClap(p)->deactivate(); }
bool CLAP_ABI cbStartProcessing(const clap_plugin_t* p) { return fromClap(p)->startProcessing(); }
void CLAP_ABI cbStopProcessing(const clap_plugin_t* p) { fromClap(p)->stopProcessing(); }
void CLAP_ABI cbReset(const clap_plugin_t* p) { fromClap(p)->reset(); }
clap_process_status CLAP_ABI cbProcess(const clap_plugin_t* p, const clap_process_t* proc) {
    return fromClap(p)->process(proc);
}
void CLAP_ABI cbOnMainThread(const clap_plugin_t*) {}

// ---------------------------------------------------------------------------
// CLAP Audio Ports Extension
// ---------------------------------------------------------------------------
uint32_t CLAP_ABI cbAudioPortsCount(const clap_plugin_t*, bool) { return 1; }

bool CLAP_ABI cbAudioPortsGet(const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info) {
    if (index != 0 || !info) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = isInput ? 0 : 1;
    std::snprintf(info->name, sizeof(info->name), "%s", isInput ? "Stereo In" : "Stereo Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = isInput ? 1 : 0;
    return true;
}

const clap_plugin_audio_ports_t kAudioPortsExt = {
    cbAudioPortsCount,
    cbAudioPortsGet,
};

// ---------------------------------------------------------------------------
// CLAP Parameters Extension (with native CLAP_PARAM_IS_MODULATABLE support!)
// ---------------------------------------------------------------------------
uint32_t CLAP_ABI cbParamsCount(const clap_plugin_t*) { return kParamCount; }

bool CLAP_ABI cbParamsGetInfo(const clap_plugin_t* p, uint32_t paramIndex, clap_param_info_t* info) {
    if (!info || paramIndex >= kParamCount) return false;
    auto* inst = fromClap(p);
    const auto& s = kParamSpecs[paramIndex];
    std::memset(info, 0, sizeof(*info));

    info->id = s.id;
    info->cookie = reinterpret_cast<void*>(static_cast<uintptr_t>(paramIndex + 1u));
    (void)inst;

    clap_param_info_flags flags = CLAP_PARAM_IS_AUTOMATABLE;
    if (s.isStepped) flags |= CLAP_PARAM_IS_STEPPED;
    if (s.isEnum) flags |= CLAP_PARAM_IS_ENUM;
    if (s.isModulatable) flags |= CLAP_PARAM_IS_MODULATABLE;
    if (s.isPeriodic) flags |= CLAP_PARAM_IS_PERIODIC;
    info->flags = flags;

    std::snprintf(info->name, sizeof(info->name), "%s", s.name);
    std::snprintf(info->module, sizeof(info->module), "%s", s.module);
    info->min_value = s.minVal;
    info->max_value = s.maxVal;
    info->default_value = s.defaultVal;
    return true;
}

bool CLAP_ABI cbParamsGetValue(const clap_plugin_t* p, clap_id paramId, double* outValue) {
    if (!outValue) return false;
    const int idx = findParamIndexById(paramId);
    if (idx < 0) return false;
    *outValue = fromClap(p)->getParamValue(static_cast<uint32_t>(idx));
    return true;
}

bool CLAP_ABI cbParamsValueToText(const clap_plugin_t*, clap_id paramId, double value, char* outBuf, uint32_t outCap) {
    const int idx = findParamIndexById(paramId);
    if (idx < 0) return false;
    return formatParamValue(static_cast<uint32_t>(idx), value, outBuf, outCap);
}

bool CLAP_ABI cbParamsTextToValue(const clap_plugin_t*, clap_id paramId, const char* text, double* outValue) {
    const int idx = findParamIndexById(paramId);
    if (idx < 0) return false;
    return parseParamText(static_cast<uint32_t>(idx), text, outValue);
}

void CLAP_ABI cbParamsFlush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out) {
    fromClap(p)->flushParams(in, out);
}

const clap_plugin_params_t kParamsExt = {
    cbParamsCount,
    cbParamsGetInfo,
    cbParamsGetValue,
    cbParamsValueToText,
    cbParamsTextToValue,
    cbParamsFlush,
};

// ---------------------------------------------------------------------------
// CLAP State Extension
// ---------------------------------------------------------------------------
bool CLAP_ABI cbStateSave(const clap_plugin_t* p, const clap_ostream_t* stream) {
    return fromClap(p)->saveState(stream);
}

bool CLAP_ABI cbStateLoad(const clap_plugin_t* p, const clap_istream_t* stream) {
    return fromClap(p)->loadState(stream);
}

const clap_plugin_state_t kStateExt = {
    cbStateSave,
    cbStateLoad,
};

// ---------------------------------------------------------------------------
// CLAP Latency & Tail Extensions
// ---------------------------------------------------------------------------
uint32_t CLAP_ABI cbLatencyGet(const clap_plugin_t*) { return 0u; }
const clap_plugin_latency_t kLatencyExt = { cbLatencyGet };

uint32_t CLAP_ABI cbTailGet(const clap_plugin_t* p) { return fromClap(p)->getTailSamples(); }
const clap_plugin_tail_t kTailExt = { cbTailGet };

// ---------------------------------------------------------------------------
// CLAP GUI Extension
// ---------------------------------------------------------------------------
bool CLAP_ABI cbGuiIsApiSupported(const clap_plugin_t*, const char* api, bool isFloating) {
#if defined(_WIN32)
    return !isFloating && api && std::strcmp(api, CLAP_WINDOW_API_WIN32) == 0;
#else
    (void)api; (void)isFloating;
    return false;
#endif
}

bool CLAP_ABI cbGuiGetPreferredApi(const clap_plugin_t*, const char** api, bool* isFloating) {
#if defined(_WIN32)
    if (api) *api = CLAP_WINDOW_API_WIN32;
    if (isFloating) *isFloating = false;
    return true;
#else
    (void)api; (void)isFloating;
    return false;
#endif
}

bool CLAP_ABI cbGuiCreate(const clap_plugin_t* p, const char* api, bool isFloating) {
    return fromClap(p)->ensureGui().create(api, isFloating);
}

void CLAP_ABI cbGuiDestroy(const clap_plugin_t* p) {
    fromClap(p)->destroyGui();
}

bool CLAP_ABI cbGuiSetScale(const clap_plugin_t* p, double scale) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->setScale(scale) : false;
}

bool CLAP_ABI cbGuiGetSize(const clap_plugin_t* p, uint32_t* w, uint32_t* h) {
    auto* g = fromClap(p)->guiOrNull();
    if (g) return g->getSize(w, h);
    if (w) *w = PluginGui::kDefaultWidth;
    if (h) *h = PluginGui::kDefaultHeight;
    return true;
}

bool CLAP_ABI cbGuiCanResize(const clap_plugin_t* p) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->canResize() : true;
}

bool CLAP_ABI cbGuiGetResizeHints(const clap_plugin_t* p, clap_gui_resize_hints_t* hints) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->getResizeHints(hints) : false;
}

bool CLAP_ABI cbGuiAdjustSize(const clap_plugin_t* p, uint32_t* w, uint32_t* h) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->adjustSize(w, h) : false;
}

bool CLAP_ABI cbGuiSetSize(const clap_plugin_t* p, uint32_t w, uint32_t h) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->setSize(w, h) : false;
}

bool CLAP_ABI cbGuiSetParent(const clap_plugin_t* p, const clap_window_t* window) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->setParent(window) : false;
}

bool CLAP_ABI cbGuiSetTransient(const clap_plugin_t* p, const clap_window_t* window) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->setTransient(window) : false;
}

void CLAP_ABI cbGuiSuggestTitle(const clap_plugin_t* p, const char* title) {
    if (auto* g = fromClap(p)->guiOrNull()) g->suggestTitle(title);
}

bool CLAP_ABI cbGuiShow(const clap_plugin_t* p) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->show() : false;
}

bool CLAP_ABI cbGuiHide(const clap_plugin_t* p) {
    auto* g = fromClap(p)->guiOrNull();
    return g ? g->hide() : false;
}

const clap_plugin_gui_t kGuiExt = {
    cbGuiIsApiSupported,
    cbGuiGetPreferredApi,
    cbGuiCreate,
    cbGuiDestroy,
    cbGuiSetScale,
    cbGuiGetSize,
    cbGuiCanResize,
    cbGuiGetResizeHints,
    cbGuiAdjustSize,
    cbGuiSetSize,
    cbGuiSetParent,
    cbGuiSetTransient,
    cbGuiSuggestTitle,
    cbGuiShow,
    cbGuiHide,
};

const void* CLAP_ABI cbGetExtension(const clap_plugin_t*, const char* id) {
    if (!id) return nullptr;
    if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0) return &kAudioPortsExt;
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0)      return &kParamsExt;
    if (std::strcmp(id, CLAP_EXT_STATE) == 0)       return &kStateExt;
    if (std::strcmp(id, CLAP_EXT_LATENCY) == 0)     return &kLatencyExt;
    if (std::strcmp(id, CLAP_EXT_TAIL) == 0)        return &kTailExt;
#if defined(_WIN32)
    if (std::strcmp(id, CLAP_EXT_GUI) == 0)         return &kGuiExt;
#endif
    return nullptr;
}

// ---------------------------------------------------------------------------
// CLAP Plugin Factory
// ---------------------------------------------------------------------------
uint32_t CLAP_ABI factoryGetPluginCount(const clap_plugin_factory_t*) { return 1; }

const clap_plugin_descriptor_t* CLAP_ABI factoryGetPluginDescriptor(const clap_plugin_factory_t*, uint32_t index) {
    return (index == 0) ? &kPluginDescriptor : nullptr;
}

const clap_plugin_t* CLAP_ABI factoryCreatePlugin(const clap_plugin_factory_t*,
                                                  const clap_host_t* host,
                                                  const char* pluginId) {
    if (!host || !pluginId || std::strcmp(pluginId, kPluginDescriptor.id) != 0) return nullptr;
    auto* inst = new (std::nothrow) PluginInstance(host);
    return inst ? inst->clapPlugin() : nullptr;
}

const clap_plugin_factory_t kPluginFactory = {
    factoryGetPluginCount,
    factoryGetPluginDescriptor,
    factoryCreatePlugin,
};

// Stream helpers
bool writeAll(const clap_ostream_t* s, const void* buf, uint64_t bytes) {
    const auto* ptr = static_cast<const uint8_t*>(buf);
    uint64_t written = 0;
    while (written < bytes) {
        const int64_t n = s->write(s, ptr + written, bytes - written);
        if (n <= 0) return false;
        written += static_cast<uint64_t>(n);
    }
    return true;
}

bool readAll(const clap_istream_t* s, void* buf, uint64_t bytes) {
    auto* ptr = static_cast<uint8_t*>(buf);
    uint64_t total = 0;
    while (total < bytes) {
        const int64_t n = s->read(s, ptr + total, bytes - total);
        if (n <= 0) return false;
        total += static_cast<uint64_t>(n);
    }
    return true;
}

} // namespace

// ===========================================================================
// PluginInstance implementation
// ===========================================================================
PluginInstance::PluginInstance(const clap_host_t* host) : host_(host) {
    plugin_.desc = &kPluginDescriptor;
    plugin_.plugin_data = this;
    plugin_.init = cbInit;
    plugin_.destroy = cbDestroy;
    plugin_.activate = cbActivate;
    plugin_.deactivate = cbDeactivate;
    plugin_.start_processing = cbStartProcessing;
    plugin_.stop_processing = cbStopProcessing;
    plugin_.reset = cbReset;
    plugin_.process = cbProcess;
    plugin_.get_extension = cbGetExtension;
    plugin_.on_main_thread = cbOnMainThread;

    // Initialize to Factory Preset 0 (Juno-106 Mode I) or spec defaults?
    // Initialize to spec defaults (matching Init / warm default stereo chorus) and preset -1 (or Preset 0!)
    // Actually starting on Preset 0 ("Juno-106 Mode I") gives an immediately magical first impression!
    const auto& initialVals = kFactoryPresets[0].values;
    activePresetIndex_.store(0, std::memory_order_relaxed);
    for (uint32_t i = 0; i < kParamCount; ++i) {
        paramCookies_[i] = i;
        audioValues_[i] = initialVals[i];
        audioModOffsets_[i] = 0.0;
        sharedValues_[i].store(initialVals[i], std::memory_order_relaxed);
        sharedModOffsets_[i].store(0.0, std::memory_order_relaxed);
    }
    for (int v = 0; v < dsp::kMaxVoices; ++v) {
        sharedVoiceMod_[v].store(0.5f, std::memory_order_relaxed);
        sharedVoiceDelayMs_[v].store(6.0f, std::memory_order_relaxed);
    }
}

PluginInstance::~PluginInstance() {
    destroyGui();
}

bool PluginInstance::init() {
    if (host_ && host_->get_extension) {
        hostParams_ = static_cast<const clap_host_params_t*>(host_->get_extension(host_, CLAP_EXT_PARAMS));
        hostState_  = static_cast<const clap_host_state_t*>(host_->get_extension(host_, CLAP_EXT_STATE));
    }
    return true;
}

bool PluginInstance::activate(double sampleRate, uint32_t, uint32_t) {
    sampleRate_ = std::max(8000.0, sampleRate);
    // Sync audio values from sharedValues_ in case state/presets were loaded before activate()
    for (uint32_t i = 0; i < kParamCount; ++i) {
        audioValues_[i] = sharedValues_[i].load(std::memory_order_relaxed);
        audioModOffsets_[i] = 0.0;
        sharedModOffsets_[i].store(0.0, std::memory_order_relaxed);
    }
    uiToAudioQueue_.clear();

    // Allocate all delay lines ONCE here in activate() — never inside process()!
    engine_.prepare(sampleRate_);
    const auto cp = buildChorusParams(audioValues_, audioModOffsets_, hostTempoBpm_);
    engine_.snapParameters(cp);
    isActive_ = true;
    return true;
}

void PluginInstance::deactivate() {
    isActive_ = false;
}

bool PluginInstance::startProcessing() { return true; }
void PluginInstance::stopProcessing() {}

void PluginInstance::reset() {
    engine_.reset();
    const auto cp = buildChorusParams(audioValues_, audioModOffsets_, hostTempoBpm_);
    engine_.snapParameters(cp);
}

void PluginInstance::applyIncomingEvent(const clap_event_header_t* hdr) noexcept {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;

    auto resolveIndex = [](clap_id paramId, void* cookie) -> int {
        const uintptr_t rawCookie = reinterpret_cast<uintptr_t>(cookie);
        if (rawCookie >= 1u && rawCookie <= kParamCount) {
            return static_cast<int>(rawCookie - 1u);
        }
        return findParamIndexById(paramId);
    };

    switch (hdr->type) {
        case CLAP_EVENT_PARAM_VALUE: {
            const auto* ev = reinterpret_cast<const clap_event_param_value_t*>(hdr);
            const int idx = resolveIndex(ev->param_id, ev->cookie);
            if (idx >= 0) {
                const double clamped = clampParamValue(static_cast<uint32_t>(idx), ev->value);
                audioValues_[idx] = clamped;
                sharedValues_[idx].store(clamped, std::memory_order_relaxed);
            }
            break;
        }
        case CLAP_EVENT_PARAM_MOD: {
            // Native CLAP non-destructive modulation: base value untouched, mod_offset updated live!
            const auto* ev = reinterpret_cast<const clap_event_param_mod_t*>(hdr);
            const int idx = resolveIndex(ev->param_id, ev->cookie);
            if (idx >= 0 && kParamSpecs[idx].isModulatable) {
                audioModOffsets_[idx] = ev->amount;
                sharedModOffsets_[idx].store(ev->amount, std::memory_order_relaxed);
            }
            break;
        }
        case CLAP_EVENT_TRANSPORT: {
            const auto* ev = reinterpret_cast<const clap_event_transport_t*>(hdr);
            if (ev->flags & CLAP_TRANSPORT_HAS_TEMPO) {
                if (ev->tempo >= 20.0 && ev->tempo <= 400.0) {
                    hostTempoBpm_ = ev->tempo;
                }
            }
            break;
        }
        default:
            break;
    }
}

void PluginInstance::drainUiEvents(const clap_output_events_t* outEvents, bool emitToHost) noexcept {
    UiEvent ev{};
    while (uiToAudioQueue_.pop(ev)) {
        switch (ev.kind) {
            case UiEvent::Kind::GestureBegin: {
                if (emitToHost && outEvents && outEvents->try_push && ev.paramIndex < kParamCount) {
                    clap_event_param_gesture_t g{};
                    g.header.size = sizeof(g);
                    g.header.time = 0;
                    g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                    g.header.type = CLAP_EVENT_PARAM_GESTURE_BEGIN;
                    g.header.flags = CLAP_EVENT_IS_LIVE;
                    g.param_id = kParamSpecs[ev.paramIndex].id;
                    outEvents->try_push(outEvents, &g.header);
                }
                break;
            }
            case UiEvent::Kind::ParamValue: {
                if (ev.paramIndex < kParamCount) {
                    const double clamped = clampParamValue(ev.paramIndex, ev.value);
                    audioValues_[ev.paramIndex] = clamped;
                    sharedValues_[ev.paramIndex].store(clamped, std::memory_order_relaxed);
                    if (emitToHost && outEvents && outEvents->try_push) {
                        clap_event_param_value_t pv{};
                        pv.header.size = sizeof(pv);
                        pv.header.time = 0;
                        pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                        pv.header.type = CLAP_EVENT_PARAM_VALUE;
                        pv.header.flags = CLAP_EVENT_IS_LIVE;
                        pv.param_id = kParamSpecs[ev.paramIndex].id;
                        pv.cookie = reinterpret_cast<void*>(static_cast<uintptr_t>(ev.paramIndex + 1u));
                        pv.note_id = -1;
                        pv.port_index = -1;
                        pv.channel = -1;
                        pv.key = -1;
                        pv.value = clamped;
                        outEvents->try_push(outEvents, &pv.header);
                    }
                }
                break;
            }
            case UiEvent::Kind::GestureEnd: {
                if (emitToHost && outEvents && outEvents->try_push && ev.paramIndex < kParamCount) {
                    clap_event_param_gesture_t g{};
                    g.header.size = sizeof(g);
                    g.header.time = 0;
                    g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                    g.header.type = CLAP_EVENT_PARAM_GESTURE_END;
                    g.header.flags = CLAP_EVENT_IS_LIVE;
                    g.param_id = kParamSpecs[ev.paramIndex].id;
                    outEvents->try_push(outEvents, &g.header);
                }
                break;
            }
            case UiEvent::Kind::SnapAll: {
                for (uint32_t i = 0; i < kParamCount; ++i) {
                    audioValues_[i] = sharedValues_[i].load(std::memory_order_relaxed);
                }
                break;
            }
        }
    }
}

void PluginInstance::flushParams(const clap_input_events_t* in, const clap_output_events_t* out) {
    // Drain GUI changes to host first
    drainUiEvents(out, true);

    // Apply incoming host events
    if (in && in->size && in->get) {
        const uint32_t count = in->size(in);
        for (uint32_t i = 0; i < count; ++i) {
            applyIncomingEvent(in->get(in, i));
        }
    }

    const auto cp = buildChorusParams(audioValues_, audioModOffsets_, hostTempoBpm_);
    engine_.setTargets(cp);
}

void PluginInstance::publishTelemetryToAtomics() noexcept {
    const auto& t = engine_.telemetry();
    for (int v = 0; v < dsp::kMaxVoices; ++v) {
        sharedVoiceMod_[v].store(t.voiceMod[v], std::memory_order_relaxed);
        sharedVoiceDelayMs_[v].store(t.voiceDelayMs[v], std::memory_order_relaxed);
    }
    sharedWetPeakL_.store(t.wetPeakL, std::memory_order_relaxed);
    sharedWetPeakR_.store(t.wetPeakR, std::memory_order_relaxed);
    sharedOutPeakL_.store(t.outPeakL, std::memory_order_relaxed);
    sharedOutPeakR_.store(t.outPeakR, std::memory_order_relaxed);
}

clap_process_status PluginInstance::process(const clap_process_t* proc) {
    if (!proc) return CLAP_PROCESS_ERROR;

    // 1. Update host tempo if provided in transport
    if (proc->transport && (proc->transport->flags & CLAP_TRANSPORT_HAS_TEMPO)) {
        if (proc->transport->tempo >= 20.0 && proc->transport->tempo <= 400.0) {
            hostTempoBpm_ = proc->transport->tempo;
        }
    }

    // 2. Drain lock-free GUI parameter changes & forward live gestures/values to host
    drainUiEvents(proc->out_events, true);

    const uint32_t totalFrames = proc->frames_count;
    if (totalFrames == 0 || proc->audio_inputs_count == 0 || proc->audio_outputs_count == 0) {
        if (proc->in_events && proc->in_events->size && proc->in_events->get) {
            const uint32_t nEv = proc->in_events->size(proc->in_events);
            for (uint32_t e = 0; e < nEv; ++e) {
                applyIncomingEvent(proc->in_events->get(proc->in_events, e));
            }
        }
        return CLAP_PROCESS_CONTINUE;
    }

    const auto& inBuf = proc->audio_inputs[0];
    auto& outBuf = proc->audio_outputs[0];
    if (!inBuf.data32 || !outBuf.data32 || inBuf.channel_count == 0 || outBuf.channel_count == 0) {
        return CLAP_PROCESS_CONTINUE;
    }

    const float* inL = inBuf.data32[0];
    const float* inR = (inBuf.channel_count >= 2) ? inBuf.data32[1] : inBuf.data32[0];
    float* outL = outBuf.data32[0];
    float* outR = (outBuf.channel_count >= 2) ? outBuf.data32[1] : outBuf.data32[0];

    // 3. Process audio in sample-accurate event-delimited slices (zero allocations, zero locks!)
    const uint32_t numEvents = (proc->in_events && proc->in_events->size && proc->in_events->get)
        ? proc->in_events->size(proc->in_events)
        : 0u;
    uint32_t evIdx = 0u;
    uint32_t framePos = 0u;

    while (framePos < totalFrames) {
        // Apply all events at or before framePos
        while (evIdx < numEvents) {
            const auto* hdr = proc->in_events->get(proc->in_events, evIdx);
            if (!hdr || hdr->time > framePos) break;
            applyIncomingEvent(hdr);
            ++evIdx;
        }

        uint32_t nextEventFrame = totalFrames;
        if (evIdx < numEvents) {
            const auto* hdr = proc->in_events->get(proc->in_events, evIdx);
            if (hdr && hdr->time < nextEventFrame) {
                nextEventFrame = hdr->time;
            }
        }

        const uint32_t sliceLen = nextEventFrame - framePos;
        if (sliceLen > 0u) {
            const auto cp = buildChorusParams(audioValues_, audioModOffsets_, hostTempoBpm_);
            engine_.processBlock(inL + framePos, inR + framePos,
                                 outL + framePos, outR + framePos,
                                 sliceLen, cp);
            framePos += sliceLen;
        }
    }

    // Drain any trailing events timed >= totalFrames
    while (evIdx < numEvents) {
        applyIncomingEvent(proc->in_events->get(proc->in_events, evIdx));
        ++evIdx;
    }

    publishTelemetryToAtomics();
    return CLAP_PROCESS_CONTINUE;
}

bool PluginInstance::saveState(const clap_ostream_t* stream) {
    if (!stream || !stream->write) return false;

    const uint32_t magic = kStateMagic;
    const uint32_t version = kStateVersion;
    const int32_t preset = activePresetIndex_.load(std::memory_order_relaxed);
    const uint32_t count = kParamCount;

    if (!writeAll(stream, &magic, sizeof(magic))) return false;
    if (!writeAll(stream, &version, sizeof(version))) return false;
    if (!writeAll(stream, &preset, sizeof(preset))) return false;
    if (!writeAll(stream, &count, sizeof(count))) return false;

    for (uint32_t i = 0; i < kParamCount; ++i) {
        const clap_id id = kParamSpecs[i].id;
        const double val = sharedValues_[i].load(std::memory_order_relaxed);
        if (!writeAll(stream, &id, sizeof(id))) return false;
        if (!writeAll(stream, &val, sizeof(val))) return false;
    }
    return true;
}

bool PluginInstance::loadState(const clap_istream_t* stream) {
    if (!stream || !stream->read) return false;

    uint32_t magic = 0;
    uint32_t version = 0;
    int32_t preset = -1;
    uint32_t count = 0;

    if (!readAll(stream, &magic, sizeof(magic)) || magic != kStateMagic) return false;
    if (!readAll(stream, &version, sizeof(version)) || version > kStateVersion) return false;
    if (!readAll(stream, &preset, sizeof(preset))) return false;
    if (!readAll(stream, &count, sizeof(count)) || count > 256u) return false;

    // Start from defaults in case an older state lacks new parameters
    std::array<double, kParamCount> loaded{};
    for (uint32_t i = 0; i < kParamCount; ++i) {
        loaded[i] = kParamSpecs[i].defaultVal;
    }

    for (uint32_t i = 0; i < count; ++i) {
        clap_id id = 0;
        double val = 0.0;
        if (!readAll(stream, &id, sizeof(id))) return false;
        if (!readAll(stream, &val, sizeof(val))) return false;
        const int idx = findParamIndexById(id);
        if (idx >= 0 && std::isfinite(val)) {
            loaded[idx] = clampParamValue(static_cast<uint32_t>(idx), val);
        }
    }

    for (uint32_t i = 0; i < kParamCount; ++i) {
        sharedValues_[i].store(loaded[i], std::memory_order_relaxed);
        if (!isActive_) {
            audioValues_[i] = loaded[i];
        }
    }
    activePresetIndex_.store((preset >= -1 && preset < static_cast<int32_t>(kFactoryPresetCount)) ? preset : -1,
                             std::memory_order_relaxed);

    if (isActive_) {
        uiToAudioQueue_.push({UiEvent::Kind::SnapAll, 0u, 0.0});
    }

    if (hostParams_ && hostParams_->rescan) {
        hostParams_->rescan(host_, CLAP_PARAM_RESCAN_VALUES);
    }
    return true;
}

uint32_t PluginInstance::getTailSamples() const noexcept {
    const double fb = std::fabs(sharedValues_[P_FEEDBACK].load(std::memory_order_relaxed)) * 0.01;
    const double xfb = sharedValues_[P_CROSS_FEEDBACK].load(std::memory_order_relaxed) * 0.01;
    const double totalFb = std::min(0.95, fb + xfb);
    const double baseSec = 0.15 + 3.8 * (totalFb * totalFb);
    return static_cast<uint32_t>(std::round(baseSec * sampleRate_));
}

double PluginInstance::getParamValue(uint32_t idx) const noexcept {
    if (idx >= kParamCount) return 0.0;
    return sharedValues_[idx].load(std::memory_order_relaxed);
}

double PluginInstance::getParamModOffset(uint32_t idx) const noexcept {
    if (idx >= kParamCount) return 0.0;
    return sharedModOffsets_[idx].load(std::memory_order_relaxed);
}

void PluginInstance::requestHostFlushOrProcess() noexcept {
    if (hostParams_ && hostParams_->request_flush) {
        hostParams_->request_flush(host_);
    } else if (host_ && host_->request_process) {
        host_->request_process(host_);
    }
}

void PluginInstance::uiBeginGesture(uint32_t idx) {
    if (idx >= kParamCount) return;
    uiToAudioQueue_.push({UiEvent::Kind::GestureBegin, idx, 0.0});
    requestHostFlushOrProcess();
}

void PluginInstance::uiSetParamValue(uint32_t idx, double plainValue) {
    if (idx >= kParamCount) return;
    const double clamped = clampParamValue(idx, plainValue);
    sharedValues_[idx].store(clamped, std::memory_order_relaxed);
    activePresetIndex_.store(-1, std::memory_order_relaxed); // Custom modified state
    uiToAudioQueue_.push({UiEvent::Kind::ParamValue, idx, clamped});
    requestHostFlushOrProcess();
}

void PluginInstance::uiEndGesture(uint32_t idx) {
    if (idx >= kParamCount) return;
    uiToAudioQueue_.push({UiEvent::Kind::GestureEnd, idx, 0.0});
    requestHostFlushOrProcess();
}

void PluginInstance::loadFactoryPreset(uint32_t presetIndex) {
    if (presetIndex >= kFactoryPresetCount) return;
    const auto& preset = kFactoryPresets[presetIndex];
    for (uint32_t i = 0; i < kParamCount; ++i) {
        const double v = clampParamValue(i, preset.values[i]);
        sharedValues_[i].store(v, std::memory_order_relaxed);
        uiToAudioQueue_.push({UiEvent::Kind::GestureBegin, i, 0.0});
        uiToAudioQueue_.push({UiEvent::Kind::ParamValue, i, v});
        uiToAudioQueue_.push({UiEvent::Kind::GestureEnd, i, 0.0});
    }
    activePresetIndex_.store(static_cast<int32_t>(presetIndex), std::memory_order_relaxed);
    if (hostState_ && hostState_->mark_dirty) {
        hostState_->mark_dirty(host_);
    }
    if (hostParams_ && hostParams_->rescan) {
        hostParams_->rescan(host_, CLAP_PARAM_RESCAN_VALUES);
    }
    requestHostFlushOrProcess();
}

void PluginInstance::readGuiTelemetry(GuiTelemetrySnapshot& out) const noexcept {
    for (uint32_t i = 0; i < kParamCount; ++i) {
        out.values[i] = sharedValues_[i].load(std::memory_order_relaxed);
        out.modOffsets[i] = sharedModOffsets_[i].load(std::memory_order_relaxed);
    }
    for (int v = 0; v < dsp::kMaxVoices; ++v) {
        out.voiceMod[v] = sharedVoiceMod_[v].load(std::memory_order_relaxed);
        out.voiceDelayMs[v] = sharedVoiceDelayMs_[v].load(std::memory_order_relaxed);
    }
    out.wetPeakL = sharedWetPeakL_.load(std::memory_order_relaxed);
    out.wetPeakR = sharedWetPeakR_.load(std::memory_order_relaxed);
    out.outPeakL = sharedOutPeakL_.load(std::memory_order_relaxed);
    out.outPeakR = sharedOutPeakR_.load(std::memory_order_relaxed);
    out.activePreset = activePresetIndex_.load(std::memory_order_relaxed);
}

PluginGui& PluginInstance::ensureGui() {
    if (!gui_) {
        gui_ = std::make_unique<PluginGui>(*this);
    }
    return *gui_;
}

void PluginInstance::destroyGui() {
    if (gui_) {
        gui_->destroy();
        gui_.reset();
    }
}

// ===========================================================================
// CLAP Entry Points (exported by PluginEntry.cpp for both CLAP and VST3)
// ===========================================================================
bool entryInit(const char*) { return true; }
void entryDeinit() {}

const void* entryGetFactory(const char* factoryId) {
    if (factoryId && std::strcmp(factoryId, CLAP_PLUGIN_FACTORY_ID) == 0) {
        return &kPluginFactory;
    }
    return nullptr;
}

} // namespace clone_signal
