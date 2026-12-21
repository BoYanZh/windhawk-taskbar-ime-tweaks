# Taskbar IME Left of Chevron (Windhawk Mod)

A [Windhawk](https://windhawk.net/) mod for Windows 11 that moves the system tray IME / language indicator (`NonActivatableStack`, e.g. `中` / `拼` / `ENG`) to the left of the tray overflow chevron (`^`) and pinned icons (`NotifyIconStack`).

## Features

- **Reposition IME indicator**: Moves `NonActivatableStack` before `NotifyIconStack` on both primary and secondary taskbars. Supports both `StackPanel`-based (Windows 11 24H2+ / `SystemTray.dll`) and `Grid`-based `SystemTrayFrameGrid` layouts.
- **Uniform compact icon width**: Normalizes the oversized default language button width (44 DIP) and centers glyphs cleanly inside the hover highlight box.
- **Anti-jitter fixed width**: Locks the IME container minimum width to 2 icons (`2 × imeIconWidth`) with configurable alignment (`center` / `right` / `left`) so switching between 2-icon IME (e.g. Chinese `中` + `拼`) and 1-icon IME (e.g. `ENG`) causes zero horizontal shifting on the taskbar.
- **Baseline alignment**: Optional top offset (in DIPs) for the main language icon (`拼` / `ENG`) to align its vertical baseline with the IME mode icon (`中`).
- **Clean unload**: Restores original order, widths, margins, and alignment when disabled or unloaded without restarting `explorer.exe`.

## Settings

| Setting | Default | Description |
| --- | --- | --- |
| `imeIconWidth` | `30` | Width (in DIPs) of each IME icon. Set to `0` to keep Windows default. |
| `imeMarginLeft` | `6` | Left margin (in DIPs) of the IME container. |
| `imeMarginRight` | `0` | Right margin (in DIPs) of the IME container. |
| `imeLangTopOffset` | `1` | Top margin offset (in DIPs) for the main language indicator (`拼` / `ENG`). |
| `lockTwoIconWidth` | `true` | Keep minimum width locked to 2 icons to prevent layout shift when switching IMEs. |
| `lockedWidthAlignment` | `center` | Horizontal alignment inside the locked 2-icon container (`center`, `right`, `left`). |

## Installation

1. Install [Windhawk](https://windhawk.net/) (standard installation with service recommended on Windows 11).
2. In Windhawk, click **Create a new mod** (or enable Developer Mode).
3. Replace the template code with the contents of [`taskbar-ime-left.wh.cpp`](./taskbar-ime-left.wh.cpp).
4. Click **Compile mod**, then **Exit editing mode**.
5. Adjust spacing or alignment anytime under the mod's **Settings** tab (live hot-reload, no Explorer restart needed).

## Compatibility

- Tested on Windows 11 24H2 (Build 26100, `SystemTray.dll` + `StackPanel`-based `SystemTrayFrameGrid`).
- Also supports older Windows 11 builds using `Taskbar.View.dll` / `ExplorerExtensions.dll` and `Grid`-based `SystemTrayFrameGrid`.
