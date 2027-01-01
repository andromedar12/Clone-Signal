#include <clap/clap.h>
#include "plugin/PluginEntry.h"

namespace {

bool CLAP_ABI clapEntryInit(const char* pluginPath) {
    return clone_signal::entryInit(pluginPath);
}

void CLAP_ABI clapEntryDeinit() {
    clone_signal::entryDeinit();
}

const void* CLAP_ABI clapEntryGetFactory(const char* factoryId) {
    return clone_signal::entryGetFactory(factoryId);
}

} // namespace

extern "C" {

#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#endif

const CLAP_EXPORT struct clap_plugin_entry clap_entry = {
    CLAP_VERSION,
    clapEntryInit,
    clapEntryDeinit,
    clapEntryGetFactory,
};

#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

} // extern "C"

