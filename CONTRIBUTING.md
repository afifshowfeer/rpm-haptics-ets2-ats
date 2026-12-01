# Contributing

Thanks for wanting to help! Bug reports, feel reports ("the limiter is too weak on my pad") and code changes are all welcome.

## Reporting a problem

Open an [issue](../../issues/new/choose) and pick **Bug report**. The most useful things to include:

- Game (ETS2 / ATS) and game version
- Controller model (e.g. Xbox Series, Afterglow, 8BitDo)
- Plugin version, and any other plugins in your `plugins` folder
- A few lines from the log: set `log=1` under `[debug]` in `Truck_Controller_rumble_v3.ini`, drive for a bit, then copy the `TruckHaptics V3` lines from `Documents\Euro Truck Simulator 2\game.log.txt` (or the ATS folder)

## Suggesting a feel change

Most of the feel can be tuned in the `.ini` file without touching code.
If you found values that feel better, share them in an issue: say which controller you use and what you changed.

## Changing the code

The plugin is one file: `src/truck_rumble_v3.cpp`. The SCS Telemetry SDK headers are in `src/include`.

**Build** with Visual Studio (x64 DLL project, add the `.cpp` and `src/include` as an include folder), or with [Zig](https://ziglang.org):

```
zig c++ -target x86_64-windows-gnu -shared -O2 -std=c++17 -fno-exceptions -Wno-dll-attribute-on-redeclaration -Isrc/include src/truck_rumble_v3.cpp -o build/Truck_Controller_rumble_v3.dll -s
```

**Test** by copying the DLL into `bin\win_x64\plugins\` of ETS2 or ATS (remove other rumble plugins first) and driving through the situations you changed: idle, revving, uphill, coasting, braking, gear shifts.

**Pull requests:**
1. Fork the repo and create a branch
2. Keep changes focused: one fix or feature per pull request
3. New tuning values go into the `Settings` struct, the default `.ini` text and `load_settings()`, so users can adjust them
4. Describe what you changed and how it feels in game
5. Don't commit built files (`build/` is ignored); releases are built by the maintainer

By contributing, you agree that your contribution is licensed under the [MIT License](LICENSE).
