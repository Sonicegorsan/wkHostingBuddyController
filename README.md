# wkHostingBuddyController

WormKit module written by Codex that brings the usual lobby controls
to HostingBuddy games in Worms Armageddon 3.8.1.

Change game settings, weapons, teams and maps, or import a local scheme.
HBC translates your actions into HostingBuddy chat commands.

[Download](https://github.com/Sonicegorsan/wkHostingBuddyController/releases/latest) · [Watch the demo](https://youtu.be/0Row6P3vA8w)

[![Watch the wkHBC demonstration](https://github.com/Sonicegorsan/wkHostingBuddyController/releases/download/v0.1.1/wkHBC-preview.png)](https://youtu.be/0Row6P3vA8w)

Place the DLL next to `WA.exe`, with WormKit module loading enabled.

## Chat commands

| Command | Action |
|---|---|
| `/hbc` | Status and help. |
| `/hbc on` | Enable HBC in the current lobby. |
| `/hbc off` | Disable HBC. |
| `/hbc cancel` | Cancel queued changes. |
| `/hbc draft` | Put commands in chat without sending them. |
| `/hbc import Example.wsc` | Load a scheme from `User/Schemes`. |

The release ZIP includes `wkHostingBuddyController.ini` with the default settings.
Edit it next to the DLL to override defaults, for example:

```ini
[General]
OptimisticUI=0
NativeHostButtons=1
[Debug]
LogToFile=1
```

`NativeHostButtons=0` uses the interactive host lamp (default); `1` uses native Start and Next Round buttons.

File logging is off by default. When enabled, `Data/hbc.log` rotates at 4 MiB,
keeping one backup; scheme import details go to `Data/scheme-import.txt`.

## Known issues

- Applying a generated map thumbnail can load a different WMDB map in HB modes
  such as Battle Race.
- Hotseat delay and rope retreat are limited to 127 seconds by HostingBuddy,
  while W:A supports up to 255. Values above 127 require support in HostingBuddy.

## Building

Requires CMake 3.21+, Ninja and a 32-bit MinGW-w64 C/C++ toolchain on PATH.
Set `MINGW32_ROOT` to select a specific toolchain.

```powershell
cmake --preset release
cmake --build --preset release
ctest --preset release
cmake --build --preset release --target package
```

The DLL and release ZIP are written to `build/release`. Use the `debug`
preset for debugging. Tests do not require W:A.

GitHub Actions builds and tests each push. Version tags (`v*`) also create a draft
release with the ZIP attached.

Code style: `.clang-format`.
For CMake, install `gersemi` with pipx and run
`gersemi -i --definitions CMakeLists.txt -- CMakeLists.txt`.

## Thanks

Thanks to everyone who tested the module, reported bugs and helped
compare its behaviour with the original game.

## Development history

[Development builds and notes](https://github.com/Sonicegorsan/wkHostingBuddyController/releases/download/v0.1.1/wkHostingBuddyController-development-history.7z) · [Screenshots from development](https://github.com/Sonicegorsan/wkHostingBuddyController/releases/download/v0.1.1/wkHostingBuddyController-development-screenshots.zip).

Licensed under [WTFPL](LICENSE).

Uses [MinHook](third_party/minhook/UPSTREAM.md), with its
[license](third_party/minhook/LICENSE.txt) included in the source and DLL.
