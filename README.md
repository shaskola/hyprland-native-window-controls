# hyprland-native-window-controls

A Hyprland plugin that makes an app's **own** window buttons work on floating
windows, the way they do on Windows or GNOME: minimize, maximize, restore and
close, from Chrome's (or any client-side-decorated app's) title bar.

## Why

Hyprland tells every Wayland window it is maximized, so apps skip drawing
client-side decorations. It also treats every maximize request as a toggle and
ignores minimize requests. On a floating window this means:

- Chrome shows **restore** forever, because it believes it is maximized.
- Its maximize/restore button does nothing (or the opposite of what you asked).
- Its minimize button does nothing.

Omarchy adds a global `suppress_event = "maximize"` rule on top, so even the
toggle is dropped.

## What it does

For windows opted in with the `native_controls:enable` window rule, while they
float:

- reports the **real** maximized state to the client, so the button shows the
  right icon (tiled windows keep Hyprland's default and stay undecorated);
- applies `set_maximized` / `unset_maximized` **as asked**, not as a toggle,
  even under Omarchy's suppression rule;
- runs `plugin:native_controls:minimize_command` on `set_minimized`
  (default: `omarchy-hyprland-window-minimize {address}`, which sends the window
  to Omarchy's dock).

## Build

Needs the Hyprland headers for the exact version you run (`pkg-config hyprland`).

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Rebuild after every Hyprland update. A build for another version refuses to load
instead of crashing.

## Use (Lua config)

```lua
hl.plugin.load(os.getenv("HOME") .. "/.local/lib/hyprland-native-window-controls/native-window-controls.so")

hl.window_rule({ match = { class = o.chromium_browsers }, ["native_controls:enable"] = true })
hl.window_rule({ match = { class = "^chrome-.*" }, ["native_controls:enable"] = true })

-- Optional: what minimize does. {address} is the window address.
hl.config({ plugin = { native_controls = { minimize_command = "omarchy-hyprland-window-minimize {address}" } } })
```

For Chrome to draw all three buttons, ask GTK for them:

```sh
gsettings set org.gnome.desktop.wm.preferences button-layout ':minimize,maximize,close'
```

## Tested

Hyprland 0.57.2 (Omarchy), Google Chrome on Wayland, floating workspace mode.

## License

MIT
