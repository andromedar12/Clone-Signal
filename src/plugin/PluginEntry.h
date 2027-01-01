#pragma once

namespace clone_signal {

bool entryInit(const char* pluginPath);
void entryDeinit();
const void* entryGetFactory(const char* factoryId);

} // namespace clone_signal

