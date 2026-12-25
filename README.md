# Dual Box

A small Windows app that arranges two World of Warcraft windows for manual dualboxing.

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
  affects every program while Dual Box is open. Your old setting is put back when you close it.

## How to use it

1. Open `dualbox.exe`.
2. Click **Launch both WoW clients** and log in. WoW must run in windowed mode.
3. Pick a layout, or drag the windows where you want them.
4. To keep a layout, type a name and click **Save current layout**.

The cogwheel opens the settings. If Dual Box can't find WoW, choose `Wow.exe` there. Other monitors
are off until you switch them on there too.

**Main** and **Alt** are places on your screen. **Client 1** is the WoW you started first, and
**client 2** is the other one; the numbers stay the same when you swap.

## Good to know

- Check Blizzard's current rules before you use it. Swap keys only move windows, but
  [wowboxer.com](https://wowboxer.com/rules/) advises against them. No key is set by default.
- If a key can't be set, another program is already using it.
- If Windows says `VCRUNTIME140.dll` is missing, install the Microsoft Visual C++ Redistributable (x64).
- Settings are saved in `%APPDATA%\dualbox.txt` and `%APPDATA%\dualbox-layouts.txt`.

## Build it yourself

You need 64-bit Windows, [Blood](https://github.com/anomalyco/blood), LLVM, and the Visual Studio
Build Tools with the Windows SDK.

```
blood test
blood build -o dualbox.exe
```

Before you build, close Dual Box and any WoW client you launched from it. Until then Windows won't let
you replace `dualbox.exe`.
