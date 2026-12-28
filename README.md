# <img src="icon.png" alt="" width="32"> dual-box

A small Windows app that arranges two World of Warcraft windows for manual dualboxing.

<img src="screenshot.png" alt="The dual-box window: a map with a large Main window and a small Alt on top, with layout buttons below" width="480">

It only manages windows and sound. It never sends keys or clicks to the game, never copies your
input to both clients, and never reads the game's memory. You play and log in to each account
yourself.

## What it does

- **Launch** both WoW clients, or just the missing one.
- **Layouts:** picture in picture (a small Alt over a full-screen Main), side by side, one per
  monitor, last used, or your own saved layouts.
- **Map:** drag a box to move its window, or its corner to resize. Right-click it for more.
- **Swap** Main and Alt with a button or a key. Two more keys make client 1 or client 2 Main.
- **Identify** shows each window's client number and whether it is Main or Alt.
- **Arrange** both windows by itself when the second client opens. The first time, it uses picture in
  picture with Alt always on top; after that, your last used layout.
- **Sound:** set the volume of each client, or only play sound on Main.
- **Always on top** for Main, Alt or both, and an option to hide title bars.
- **Hover to focus:** focus a window by moving the mouse over it. This is a Windows setting, so it
  affects every program while dual-box is open. Your old setting is put back when you close it.

## Set up

You need 64-bit Windows 10 or 11 and two WoW game accounts, each with its own game time.

1. Download `dualbox.exe` from the [latest release](https://github.com/mwyywm/dual-box/releases/latest) and put
   it in any folder. There is nothing to install.
2. Open it. The app isn't signed, so Windows may warn about an unknown publisher. If you trust it,
   click **More info**, then **Run anyway**.
3. If Windows says `VCRUNTIME140.dll` is missing, install the
   [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe) and try again.
4. In WoW's graphics settings, set the display mode to windowed on both clients.

## How to use it

1. Open `dualbox.exe`.
2. Click **Launch both WoW clients** and log in to each account.
3. Pick a layout, or drag the windows where you want them.
4. To keep a layout, type a name and click **Save current layout**.

While dual-box is open, its red icon sits near the clock. Click it to bring the window back.
Right-click it to make client 1 or 2 Main, pick a layout, or exit.

The cogwheel opens the settings. If dual-box can't find WoW, choose `Wow.exe` there. Other monitors
are off until you switch them on there too.

**Main** and **Alt** are places on your screen. **Client 1** is the WoW you started first, and
**client 2** is the other one; the numbers stay the same when you swap.

## Good to know

- Keys you type with need Ctrl or Alt, such as Ctrl+Shift+3. If a key still can't be set, dual-box or
  another program is already using it.
- If only Main plays sound, Alt is unmuted when you close dual-box.
- Settings are saved in `%APPDATA%\dualbox.txt` and `%APPDATA%\dualbox-layouts.txt`.

## Build it yourself

You need 64-bit Windows, [Blood](https://github.com/anomalyco/blood), LLVM, and the Visual Studio
Build Tools with the Windows SDK.

```
blood test
powershell -ExecutionPolicy Bypass -File build.ps1
```

Before you build, close dual-box and any WoW client you launched from it. Until then Windows won't let
you replace `dualbox.exe`.

## License

[MIT](LICENSE)
