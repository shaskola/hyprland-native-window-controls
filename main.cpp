// native-window-controls: let floating apps drive their own maximize, restore
// and minimize buttons, the way they do on Windows or GNOME.
//
// Hyprland tells every Wayland window it is maximized (so apps skip drawing
// client-side decorations), treats any maximize request as a toggle, and drops
// minimize requests. A floating Chrome therefore shows "restore" forever and its
// buttons do nothing useful. For windows opted in with the window rule
// `native_controls:enable`, this plugin:
//   * reports the real maximized state to the client while the window floats,
//   * applies set_maximized / unset_maximized as asked, even under Omarchy's
//     global `suppress_event = "maximize"` rule,
//   * runs `plugin:native_controls:minimize_command` on set_minimized.

#define WLR_USE_UNSTABLE

#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowBackend.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleEffectContainer.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/protocols/XDGShell.hpp>
#include <hyprland/src/protocols/core/Compositor.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/config/values/types/StringValue.hpp>

#include <hyprutils/os/Process.hpp>

#include <format>
#include <functional>
#include <optional>
#include <unordered_map>

using namespace Desktop::View;

static HANDLE                           PHANDLE      = nullptr;
static uint32_t                         g_enableRule = 0;
static SP<Config::Values::CStringValue> g_minimizeCmd;

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

static bool truthy(const std::string& v) {
    return v == "1" || v == "true" || v == "yes" || v == "on";
}

static bool enabledFor(const PHLWINDOW& w) {
    if (!w || !w->m_ruleApplicator)
        return false;
    const auto& PROPS = w->m_ruleApplicator->m_otherProps.props;
    if (!PROPS.contains(g_enableRule))
        return false;
    return truthy(PROPS.at(g_enableRule)->effect);
}

static SP<CXDGToplevelResource> toplevelOf(const PHLWINDOW& w) {
    if (!w || w->backend().type() != eBackendType::WINDOW_BACKEND_WAYLAND)
        return nullptr;
    const auto SURFACE = w->backend().surface();
    if (!SURFACE || !SURFACE->m_role || SURFACE->m_role->role() != SURFACE_ROLE_XDG_SHELL)
        return nullptr;
    const auto XDG = static_cast<CXDGSurfaceRole*>(SURFACE->m_role.get())->m_xdgSurface.lock();
    return XDG ? XDG->m_toplevel.lock() : nullptr;
}

static bool isMaximized(const PHLWINDOW& w) {
    return Fullscreen::controller()->getFullscreenModes(w).internal == Fullscreen::FSMODE_MAXIMIZED;
}

// What the client should believe. Tiled windows keep Hyprland's "maximized" so
// they stay undecorated; floating ones hear the truth.
static void syncState(const PHLWINDOW& w) {
    if (!enabledFor(w))
        return;
    if (const auto TL = toplevelOf(w))
        TL->setMaximized(!w->isFloating() || isMaximized(w));
}

static void runMinimize(const PHLWINDOW& w) {
    std::string cmd = g_minimizeCmd->value();
    if (cmd.empty())
        return;
    const auto ADDR = std::format("0x{:x}", reinterpret_cast<uintptr_t>(w.get()));
    for (size_t pos = cmd.find("{address}"); pos != std::string::npos; pos = cmd.find("{address}", pos + ADDR.size()))
        cmd.replace(pos, 9, ADDR);
    Hyprutils::OS::CProcess proc("/bin/sh", {"-c", cmd});
    proc.runAsync();
}

// Hyprland handles state requests in a listener it attaches to each toplevel,
// and CWindow::onUpdateState is inlined into it, so there is nothing to hook.
// Our own listener is attached after Hyprland's: it runs once Hyprland is done
// with the request, while the raw direction is still on the toplevel.
struct SWatched {
    PHLWINDOWREF             window;
    WP<CXDGToplevelResource> toplevel;
    CHyprSignalListener      listener;
};
static std::unordered_map<CWindow*, SWatched> g_watched;

static void onStateRequest(const PHLWINDOWREF& ref) {
    const auto WINDOW = ref.lock();
    if (!WINDOW || !WINDOW->mapped() || !enabledFor(WINDOW) || !WINDOW->isFloating())
        return;
    const auto TL = toplevelOf(WINDOW);
    if (!TL)
        return;

    const auto WANTMX = TL->m_state.requestsMaximize;
    const auto WANTMN = TL->m_state.requestsMinimize;

    // Apply the request as asked. If Hyprland already acted on it (no
    // suppress_event rule), the state already matches and this does nothing.
    if (WANTMX.has_value()) {
        const bool MAXED = isMaximized(WINDOW);
        if (*WANTMX && !MAXED)
            Fullscreen::controller()->setFullscreenMode(WINDOW, Fullscreen::FSMODE_MAXIMIZED, Fullscreen::FSMODE_MAXIMIZED);
        else if (!*WANTMX && MAXED)
            Fullscreen::controller()->setFullscreenMode(WINDOW, Fullscreen::FSMODE_NONE, Fullscreen::FSMODE_NONE);
    }

    if (WANTMN.value_or(false))
        runMinimize(WINDOW);

    syncState(WINDOW);
}

static void watch(const PHLWINDOW& w) {
    if (!w || !enabledFor(w))
        return;
    const auto TL = toplevelOf(w);
    if (!TL)
        return;
    // A closed window's slot can be reused by the next one at the same address,
    // so an entry only counts if it is still this window and this toplevel.
    if (const auto IT = g_watched.find(w.get()); IT != g_watched.end() && IT->second.window.lock() == w && IT->second.toplevel.lock() == TL)
        return;
    PHLWINDOWREF ref = w;
    g_watched[w.get()] = {ref, TL, TL->m_events.stateChanged.listen([ref] { onStateRequest(ref); })};
}

static void onWindowChanged(const PHLWINDOW& w) {
    watch(w);
    syncState(w);
}

static void forEachEnabled(const std::function<void(const PHLWINDOW&)>& fn) {
    for (const auto& w : Desktop::windowState()->windows())
        if (w && w->mapped() && enabledFor(w))
            fn(w);
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    PHANDLE = handle;

    if (std::string(__hyprland_api_get_hash()) != std::string(__hyprland_api_get_client_hash())) {
        HyprlandAPI::addNotification(PHANDLE, "[native-window-controls] Built for a different Hyprland version; not loading.", CHyprColor{1.0, 0.2, 0.2, 1.0}, 5000);
        throw std::runtime_error("[native-window-controls] version mismatch");
    }

    g_enableRule  = Desktop::Rule::windowEffects()->registerEffect("native_controls:enable");
    g_minimizeCmd = makeShared<Config::Values::CStringValue>("plugin:native_controls:minimize_command",
                                                             "Command run when an app asks to minimize; {address} is the window address",
                                                             "omarchy-hyprland-window-minimize {address}");
    HyprlandAPI::addConfigValueV2(PHANDLE, g_minimizeCmd);

    static auto P1 = Event::bus()->m_events.window.open.listen([](PHLWINDOW w) { onWindowChanged(w); });
    static auto P2 = Event::bus()->m_events.window.updateRules.listen([](PHLWINDOW w) { onWindowChanged(w); });
    static auto P3 = Event::bus()->m_events.window.fullscreen.listen([](PHLWINDOW w) { syncState(w); });
    static auto P4 = Event::bus()->m_events.window.floating.listen([](PHLWINDOW w) { syncState(w); });
    static auto P5 = Event::bus()->m_events.window.destroy.listen([](PHLWINDOWREF) { std::erase_if(g_watched, [](const auto& e) { return !e.second.window; }); });

    HyprlandAPI::reloadConfig();
    forEachEnabled(onWindowChanged);

    return {"native-window-controls", "Apps' own maximize, restore and minimize buttons work on floating windows", "shaskola", "0.1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    // Hand the windows back to Hyprland's default: every client "maximized".
    forEachEnabled([](const PHLWINDOW& w) {
        if (const auto TL = toplevelOf(w))
            TL->setMaximized(true);
    });
    g_watched.clear();
    Desktop::Rule::windowEffects()->unregisterEffect(g_enableRule);
}
