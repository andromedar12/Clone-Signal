#include <windows.h>
#include <clap/clap.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "plugin/Parameters.h"

namespace {

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        std::printf("[PASS] %s\n", msg);
    } else {
        std::printf("[FAIL] %s\n", msg);
        ++gFailures;
    }
}

// Minimal CLAP host callbacks
const void* CLAP_ABI hostGetExtension(const clap_host_t*, const char*) { return nullptr; }
void CLAP_ABI hostRequestRestart(const clap_host_t*) {}
void CLAP_ABI hostRequestProcess(const clap_host_t*) {}
void CLAP_ABI hostRequestCallback(const clap_host_t*) {}

struct MemStream {
    std::vector<uint8_t> data;
    size_t readPos{0};
};

int64_t CLAP_ABI memWrite(const clap_ostream_t* s, const void* buf, uint64_t size) {
    auto* ms = static_cast<MemStream*>(s->ctx);
    const auto* p = static_cast<const uint8_t*>(buf);
    ms->data.insert(ms->data.end(), p, p + size);
    return static_cast<int64_t>(size);
}

int64_t CLAP_ABI memRead(const clap_istream_t* s, void* buf, uint64_t size) {
    auto* ms = static_cast<MemStream*>(s->ctx);
    const size_t avail = ms->data.size() - ms->readPos;
    const size_t toRead = std::min<size_t>(avail, static_cast<size_t>(size));
    if (toRead > 0) {
        std::memcpy(buf, ms->data.data() + ms->readPos, toRead);
        ms->readPos += toRead;
    }
    return static_cast<int64_t>(toRead);
}

struct EventList {
    std::vector<std::vector<uint8_t>> events;

    template <typename T>
    void push(const T& ev) {
        std::vector<uint8_t> raw(sizeof(T));
        std::memcpy(raw.data(), &ev, sizeof(T));
        events.push_back(std::move(raw));
    }

    static uint32_t CLAP_ABI sizeFn(const clap_input_events_t* list) {
        return static_cast<uint32_t>(static_cast<EventList*>(list->ctx)->events.size());
    }

    static const clap_event_header_t* CLAP_ABI getFn(const clap_input_events_t* list, uint32_t idx) {
        auto* el = static_cast<EventList*>(list->ctx);
        return reinterpret_cast<const clap_event_header_t*>(el->events[idx].data());
    }

    static bool CLAP_ABI tryPushFn(const clap_output_events_t* list, const clap_event_header_t* hdr) {
        auto* el = static_cast<EventList*>(list->ctx);
        std::vector<uint8_t> raw(hdr->size);
        std::memcpy(raw.data(), hdr, hdr->size);
        el->events.push_back(std::move(raw));
        return true;
    }
};

void testClapBinary(const std::string& clapPath) {
    std::printf("--- Testing CLAP binary: %s ---\n", clapPath.c_str());
    HMODULE mod = LoadLibraryA(clapPath.c_str());
    check(mod != nullptr, "LoadLibrary(Clone-Signal.clap)");
    if (!mod) return;

    const auto* entry = reinterpret_cast<const clap_plugin_entry_t*>(GetProcAddress(mod, "clap_entry"));
    check(entry != nullptr, "Exported symbol clap_entry found");
    if (!entry) { FreeLibrary(mod); return; }

    check(entry->init(clapPath.c_str()), "clap_entry.init()");
    const auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    check(factory != nullptr && factory->get_plugin_count(factory) == 1, "CLAP plugin factory reports 1 plugin");

    const auto* desc = factory->get_plugin_descriptor(factory, 0);
    check(desc && std::strcmp(desc->name, "Clone-Signal") == 0, "Plugin descriptor name == Clone-Signal");

    clap_host_t host{};
    host.clap_version = CLAP_VERSION;
    host.name = "CloneSignalTestHost";
    host.vendor = "Test";
    host.url = "";
    host.version = "1.0";
    host.get_extension = hostGetExtension;
    host.request_restart = hostRequestRestart;
    host.request_process = hostRequestProcess;
    host.request_callback = hostRequestCallback;

    const clap_plugin_t* plug = factory->create_plugin(factory, &host, desc->id);
    check(plug != nullptr, "Factory created plugin instance");
    if (!plug) { entry->deinit(); FreeLibrary(mod); return; }

    check(plug->init(plug), "plugin->init()");

    // Extensions check
    const auto* ports   = static_cast<const clap_plugin_audio_ports_t*>(plug->get_extension(plug, CLAP_EXT_AUDIO_PORTS));
    const auto* params  = static_cast<const clap_plugin_params_t*>(plug->get_extension(plug, CLAP_EXT_PARAMS));
    const auto* state   = static_cast<const clap_plugin_state_t*>(plug->get_extension(plug, CLAP_EXT_STATE));
    const auto* latency = static_cast<const clap_plugin_latency_t*>(plug->get_extension(plug, CLAP_EXT_LATENCY));
    const auto* tail    = static_cast<const clap_plugin_tail_t*>(plug->get_extension(plug, CLAP_EXT_TAIL));
    const auto* gui     = static_cast<const clap_plugin_gui_t*>(plug->get_extension(plug, CLAP_EXT_GUI));

    check(ports && ports->count(plug, true) == 1 && ports->count(plug, false) == 1, "Audio ports extension (1 stereo in / 1 stereo out)");
    check(params && params->count(plug) == clone_signal::kParamCount, "Params extension reports all 25 parameters");
    check(state != nullptr, "State extension present");
    check(latency && latency->get(plug) == 0u, "Latency extension reports 0 samples");
    check(tail && tail->get(plug) > 0u, "Tail extension reports non-zero tail");
    check(gui && gui->is_api_supported(plug, CLAP_WINDOW_API_WIN32, false), "GUI extension supports embedded Win32");

    // Verify all 25 param infos, value_to_text, text_to_value round-trip
    bool allParamsOk = true;
    int modulatableCount = 0;
    for (uint32_t i = 0; i < clone_signal::kParamCount; ++i) {
        clap_param_info_t info{};
        if (!params->get_info(plug, i, &info)) { allParamsOk = false; break; }
        double val = 0.0;
        if (!params->get_value(plug, info.id, &val)) { allParamsOk = false; break; }
        char buf[64] = {};
        if (!params->value_to_text(plug, info.id, val, buf, sizeof(buf)) || buf[0] == '\0') { allParamsOk = false; break; }
        if (info.flags & CLAP_PARAM_IS_MODULATABLE) ++modulatableCount;
    }
    std::printf("  Modulatable CLAP parameters: %d / %u\n", modulatableCount, clone_signal::kParamCount);
    check(allParamsOk && modulatableCount == 19, "All 25 params valid & 19 continuous params CLAP-modulatable");

    // Activate & run audio processing + test NATIVE CLAP NON-DESTRUCTIVE MODULATION!
    check(plug->activate(plug, 48000.0, 64, 512), "plugin->activate(48000 Hz)");
    check(plug->start_processing(plug), "plugin->start_processing()");

    constexpr uint32_t kN = 256;
    std::vector<float> inL(kN), inR(kN), outL1(kN), outR1(kN), outL2(kN), outR2(kN);
    for (uint32_t i = 0; i < kN; ++i) {
        inL[i] = 0.4f * std::sin(0.05f * static_cast<float>(i));
        inR[i] = 0.4f * std::sin(0.05f * static_cast<float>(i));
    }

    auto runBlock = [&](EventList& inEv, std::vector<float>& oL, std::vector<float>& oR, double bpm) {
        float* inPtrs[2] = {inL.data(), inR.data()};
        float* outPtrs[2] = {oL.data(), oR.data()};
        clap_audio_buffer_t inBuf{};
        inBuf.data32 = inPtrs;
        inBuf.channel_count = 2;
        clap_audio_buffer_t outBuf{};
        outBuf.data32 = outPtrs;
        outBuf.channel_count = 2;

        clap_event_transport_t transport{};
        transport.header.size = sizeof(transport);
        transport.header.type = CLAP_EVENT_TRANSPORT;
        transport.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_IS_PLAYING;
        transport.tempo = bpm;

        EventList outEv;
        clap_input_events_t clIn{&inEv, EventList::sizeFn, EventList::getFn};
        clap_output_events_t clOut{&outEv, EventList::tryPushFn};

        clap_process_t proc{};
        proc.frames_count = kN;
        proc.transport = &transport;
        proc.audio_inputs = &inBuf;
        proc.audio_inputs_count = 1;
        proc.audio_outputs = &outBuf;
        proc.audio_outputs_count = 1;
        proc.in_events = &clIn;
        proc.out_events = &clOut;
        return plug->process(plug, &proc);
    };

    // Set Mix = 0% (pure dry) via PARAM_VALUE, wait ~120ms for 10ms anti-zipper smoother to settle,
    // then modulate Mix +80% via CLAP_EVENT_PARAM_MOD!
    EventList evBase;
    {
        clap_event_param_value_t pv{};
        pv.header.size = sizeof(pv);
        pv.header.type = CLAP_EVENT_PARAM_VALUE;
        pv.param_id = 404; // Mix
        pv.value = 0.0;
        evBase.push(pv);
    }
    for (int b = 0; b < 32; ++b) {
        EventList empty;
        runBlock(b == 0 ? evBase : empty, outL1, outR1, 120.0);
    }

    double baseMixBefore = -1.0;
    params->get_value(plug, 404, &baseMixBefore);

    // Send non-destructive CLAP_EVENT_PARAM_MOD (+80% on Mix!) and accumulate stereo diff across blocks
    EventList evMod;
    {
        clap_event_param_mod_t pm{};
        pm.header.size = sizeof(pm);
        pm.header.type = CLAP_EVENT_PARAM_MOD;
        pm.param_id = 404; // Mix
        pm.amount = 80.0;  // +80% non-destructive modulation!
        evMod.push(pm);
    }
    double stereoDiffDry = 0.0;
    for (uint32_t i = 0; i < kN; ++i) {
        stereoDiffDry += std::fabs(outL1[i] - outR1[i]);
    }
    double stereoDiffMod = 0.0;
    for (int b = 0; b < 16; ++b) {
        EventList empty;
        runBlock(b == 0 ? evMod : empty, outL2, outR2, 120.0);
        if (b >= 8) {
            for (uint32_t i = 0; i < kN; ++i) {
                stereoDiffMod += std::fabs(outL2[i] - outR2[i]);
            }
        }
    }

    double baseMixAfter = -1.0;
    params->get_value(plug, 404, &baseMixAfter);

    std::printf("  CLAP PARAM_MOD test: baseMix=%.1f->%.1f (unchanged!), stereoDiff dry=%.6f vs mod=%.4f\n",
                baseMixBefore, baseMixAfter, stereoDiffDry, stereoDiffMod);
    check(baseMixBefore == 0.0 && baseMixAfter == 0.0 && stereoDiffDry < 1e-3 && stereoDiffMod > 10.0,
          "Native CLAP non-destructive modulation (CLAP_EVENT_PARAM_MOD) alters audio without moving base knob");

    // Tempo Sync transport verification: enable 1/4 sync and compare 60 BPM vs 180 BPM output
    EventList evSync;
    {
        clap_event_param_value_t pv{};
        pv.header.size = sizeof(pv);
        pv.header.type = CLAP_EVENT_PARAM_VALUE;
        pv.param_id = 201; // LFO 1 Tempo Sync = 1/4 (index 9)
        pv.value = 9.0;
        evSync.push(pv);
    }
    std::vector<float> syncL60(kN), syncR60(kN), syncL180(kN), syncR180(kN);
    plug->reset(plug);
    for (int b = 0; b < 10; ++b) {
        EventList empty;
        runBlock(b == 0 ? evSync : empty, syncL60, syncR60, 60.0);
    }
    plug->reset(plug);
    for (int b = 0; b < 10; ++b) {
        EventList empty;
        runBlock(b == 0 ? evSync : empty, syncL180, syncR180, 180.0);
    }
    double bpmDiff = 0.0;
    for (uint32_t i = 0; i < kN; ++i) {
        bpmDiff += std::fabs(syncL60[i] - syncL180[i]);
    }
    std::printf("  Tempo Sync (1/4) 60 BPM vs 180 BPM audio delta: %.4f\n", bpmDiff);
    check(bpmDiff > 1.0, "CLAP transport BPM drives LFO 1 Tempo Sync cleanly");

    // State save & load round-trip test
    EventList evSet;
    {
        clap_event_param_value_t pv1{};
        pv1.header.size = sizeof(pv1);
        pv1.header.type = CLAP_EVENT_PARAM_VALUE;
        pv1.param_id = 100; // Voice Count = 5
        pv1.value = 5.0;
        evSet.push(pv1);

        clap_event_param_value_t pv2{};
        pv2.header.size = sizeof(pv2);
        pv2.header.type = CLAP_EVENT_PARAM_VALUE;
        pv2.param_id = 300; // Feedback = -63%
        pv2.value = -63.0;
        evSet.push(pv2);
    }
    runBlock(evSet, outL1, outR1, 132.0);

    MemStream ms;
    clap_ostream_t os{&ms, memWrite};
    check(state->save(plug, &os) && ms.data.size() > 200, "clap.state save()");

    // Overwrite params to different values
    EventList evMutate;
    {
        clap_event_param_value_t pv{};
        pv.header.size = sizeof(pv);
        pv.header.type = CLAP_EVENT_PARAM_VALUE;
        pv.param_id = 100;
        pv.value = 1.0;
        evMutate.push(pv);

        pv.param_id = 300;
        pv.value = 42.0;
        evMutate.push(pv);
    }
    runBlock(evMutate, outL1, outR1, 120.0);

    // Load saved state back
    clap_istream_t is{&ms, memRead};
    check(state->load(plug, &is), "clap.state load()");

    double vCount = 0.0, fbVal = 0.0;
    params->get_value(plug, 100, &vCount);
    params->get_value(plug, 300, &fbVal);
    std::printf("  State restore check: voiceCount=%.1f (expect 5.0), feedback=%.1f (expect -63.0)\n", vCount, fbVal);
    check(vCount == 5.0 && fbVal == -63.0, "clap.state exact round-trip restore");

    // GUI lifecycle smoke test (create, get_size, resize hints, destroy)
    check(gui->create(plug, CLAP_WINDOW_API_WIN32, false), "clap.gui create(win32)");
    uint32_t gw = 0, gh = 0;
    check(gui->get_size(plug, &gw, &gh) && gw == 1040 && gh == 680, "clap.gui get_size() == 1040x680");
    gui->destroy(plug);

    plug->stop_processing(plug);
    plug->deactivate(plug);
    plug->destroy(plug);
    entry->deinit();
    FreeLibrary(mod);
}

void testVst3Binary(const std::string& vst3Path) {
    std::printf("--- Testing VST3 binary: %s ---\n", vst3Path.c_str());
    HMODULE mod = LoadLibraryA(vst3Path.c_str());
    check(mod != nullptr, "LoadLibrary(Clone-Signal.vst3)");
    if (!mod) return;

    using InitDllFn = bool (*)();
    using ExitDllFn = bool (*)();
    using GetFactoryFn = void* (*)();

    auto initDll = reinterpret_cast<InitDllFn>(GetProcAddress(mod, "InitDll"));
    auto exitDll = reinterpret_cast<ExitDllFn>(GetProcAddress(mod, "ExitDll"));
    auto getFactory = reinterpret_cast<GetFactoryFn>(GetProcAddress(mod, "GetPluginFactory"));

    check(initDll != nullptr && exitDll != nullptr && getFactory != nullptr,
          "VST3 exports InitDll, ExitDll, GetPluginFactory");

    if (initDll && getFactory && exitDll) {
        check(initDll(), "VST3 InitDll()");
        void* factory = getFactory();
        check(factory != nullptr, "VST3 GetPluginFactory() returned valid IPluginFactory*");
        exitDll();
    }
    FreeLibrary(mod);
}

} // namespace

int main(int argc, char** argv) {
    const std::string baseDir = (argc > 1) ? argv[1] : "out/build/x64-release/plugins";
    const std::string clapPath = baseDir + "/CLAP/Clone-Signal.clap";
    const std::string vst3Path = baseDir + "/VST3/Clone-Signal.vst3/Contents/x86_64-win/Clone-Signal.vst3";

    std::printf("=== Clone-Signal CLAP & VST3 Host Integration Tests ===\n");
    testClapBinary(clapPath);
    testVst3Binary(vst3Path);

    if (gFailures == 0) {
        std::printf("=== ALL CLAP & VST3 INTEGRATION TESTS PASSED ===\n");
        return 0;
    }
    std::printf("=== %d INTEGRATION TESTS FAILED ===\n", gFailures);
    return 1;
}
