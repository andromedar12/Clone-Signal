#pragma once

#include <cstdint>
#include <clap/clap.h>

namespace clone_signal {

class PluginInstance;

// Platform-abstract GUI controller owned by PluginInstance (implemented in PluginGuiWin32.cpp on Windows)
class PluginGui {
public:
    static constexpr uint32_t kDefaultWidth = 1040;
    static constexpr uint32_t kDefaultHeight = 680;

    explicit PluginGui(PluginInstance& plugin);
    ~PluginGui();

    PluginGui(const PluginGui&) = delete;
    PluginGui& operator=(const PluginGui&) = delete;

    bool create(const char* api, bool isFloating);
    void destroy();
    bool setScale(double scale);
    bool getSize(uint32_t* width, uint32_t* height) const;
    bool canResize() const;
    bool getResizeHints(clap_gui_resize_hints_t* hints) const;
    bool adjustSize(uint32_t* width, uint32_t* height) const;
    bool setSize(uint32_t width, uint32_t height);
    bool setParent(const clap_window_t* window);
    bool setTransient(const clap_window_t* window);
    void suggestTitle(const char* title);
    bool show();
    bool hide();

private:
    struct Impl;
    Impl* impl_{nullptr};
};

} // namespace clone_signal

