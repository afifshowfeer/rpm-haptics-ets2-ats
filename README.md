<div align="center">
  <h1>🎮 TruckSim Realistic Engine Rumble V3</h1>
  <p><strong>Native SCS Plugin • C++</strong><br>
  Realistic diesel-engine controller vibration for ETS2 & ATS</p>

  <img src="https://img.shields.io/badge/C++-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++"/>
  <img src="https://img.shields.io/badge/ETS2-232F3E?style=for-the-badge&logo=steam&logoColor=white" alt="ETS2"/>
  <img src="https://img.shields.io/badge/ATS-232F3E?style=for-the-badge&logo=steam&logoColor=white" alt="ATS"/>
  <img src="https://img.shields.io/badge/XInput-Rumble-green?style=for-the-badge" alt="Rumble"/>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-blue?style=for-the-badge" alt="MIT License"/></a>

  <p><strong>⭐ Enjoying it? <a href="#-support-the-project">Give the repo a star</a> — it helps other truckers find it!</strong></p>
</div>

<br>

## ✨ What's New in V3

V3 makes the pad feel like a real diesel truck instead of a generic buzz.
Each motor has a job: the **left (heavy) motor is the engine block**, the **right (light) motor is combustion and the road**.
The vibration changes with what the engine is doing — idling, pulling uphill, lugging, coasting, engine braking or bouncing off the rev limiter — and every effect has its own rhythm, so you can tell them apart in your hand.

A settings file lets you set the overall strength for your controller and tune every effect while you drive.

## 🎯 Features

| Effect | Motor | How it feels |
|---|---|---|
| Idle | Both | Steady diesel chug on the left (never drops out), a small combustion knock on the right after each beat |
| Rising RPM | Both | Beats get faster and shallower into a drone; the right motor's clatter climbs with the revs |
| Heavy load / uphill | Both | Stronger base and deeper beats when you pull hard without gaining speed |
| Lugging | Both | Low rpm at full throttle: slower, uneven, heavy beats with a hard knock |
| Coasting | Both | Throttle closed: lighter and smoother (fuel cut) |
| Engine brake | Both | Fast staccato bark on the right over a steady left |
| Rev limiter | Both | Hard on/off chop on both motors together |
| Engine start / stop | Both | Starter whirr and compression pulses, a catch thump, then idle / beats slow down, fade, last rock |
| Brake | Left | Press while the truck is moving; fades as it slows, small rock when it stops, nothing at a standstill |
| Road | Right | Grainy texture that grows with speed |
| Bumps | Right | Short tick when a wheel's suspension jolts |
| Gear shift | Both | Clunk on the left, then a tick on the right |

Also: stops instantly when the game is paused or in menus, timing is independent of FPS, and the first connected controller is picked automatically.

## 📥 Installation

1. Download **`Truck_Controller_rumble_v3.dll`** from the [latest release](../../releases/latest)
2. Copy it to:
   - **ETS2**: `...\Euro Truck Simulator 2\bin\win_x64\plugins\`
   - **ATS**: `...\American Truck Simulator\bin\win_x64\plugins\`
3. (Create the `plugins` folder if it doesn't exist)
4. **Upgrading from V2?** Delete the old `Truck_Controller_rumble.dll` from the `plugins` folder.
   Also remove any other rumble plugin (for example Lavendy's XInput driver) — two plugins will fight over the controller.
5. Start the game and accept the "advanced SDK features" prompt

**No Python, no extra programs needed.**

## ⚙️ Settings

On first start the plugin creates **`Truck_Controller_rumble_v3.ini`** next to the DLL. Edit it while you play — changes apply within a second.

- **Too strong or too weak?** Change `master` under `[output]` (0.0 – 1.0). Third-party pads are often much stronger than Xbox pads.
- **Want to learn each effect?** Set `solo=engine` (or `limiter`, `jake`, `brake`, `startstop`, `road`, `bumps`, `gear`) under `[debug]` to feel one layer at a time.
- **Something not triggering?** Set `log=1` and look in `Documents\Euro Truck Simulator 2\game.log.txt` (or the ATS folder) — once a second it shows the engine state, rpm, throttle and what each motor is doing.
- Every effect has its own section with comments explaining each value.

## 🎮 How to Use

- Just drive normally
- Vibration starts with the engine and stops when the game is paused
- Works with any XInput-compatible controller (primarily Xbox controllers)

## 📋 Requirements

- ETS2 or ATS (latest version recommended)
- Windows 10/11 (64-bit)
- Controller with vibration support

## 📦 Older Versions

Prefer the previous feel? Older versions stay available on the [Releases page](../../releases):
- [V2.0](../../releases/tag/v2.0) — `Truck_Controller_rumble.dll`
- [V1.0](../../releases/tag/v1.0) — Python script

Only install **one** version at a time.

## 🔧 For Developers

Source code is in [`src/`](src/) (`src/truck_rumble_v3.cpp`, SCS Telemetry SDK headers in `src/include`).
Build with Visual Studio (any x64 DLL project, add the `.cpp` and `src/include`) or with [Zig](https://ziglang.org):

```
zig c++ -target x86_64-windows-gnu -shared -O2 -std=c++17 -fno-exceptions -Wno-dll-attribute-on-redeclaration -Isrc/include src/truck_rumble_v3.cpp -o build/Truck_Controller_rumble_v3.dll -s
```

Want to help? See [CONTRIBUTING.md](CONTRIBUTING.md). Found a bug? [Open an issue](../../issues/new/choose).

## 📝 Changelog

### V3.0 (Current)
- Diesel engine model that follows the driving condition: idle chug, rising rpm, load/uphill strain, lugging, coasting, engine brake, rev limiter
- Each motor has a role (left = engine block, right = combustion and road) and each effect its own rhythm
- New: bump ticks from wheel suspension, engine brake bark, rev limiter chop, start crank/catch, stop rock
- Brake vibration only while the truck is moving (no more vibration when stopped on the brake)
- Fixes the constant full-force rumble ([#1](../../issues/1)): mixer caps steady layers, ducks them during a shift or bump, and uses a soft top instead of a hard clip
- Settings file with master strength, per-effect values, solo mode and debug log; reloads live
- Timing in milliseconds, so the feel no longer changes with FPS
- Picks the first connected controller automatically

### V2.0
- Complete rewrite in C++
- Native plugin (no external Python script)
- Improved smoothing & timing
- Better engine start/stop behavior
- More accurate gear shift detection
- Optimized performance

### V1.0
- Original Python version

## ⭐ Support the Project

This plugin is free and made in my spare time. If you enjoy it, please help me out:

- **⭐ Star this repository** (top right of the page). It takes one click and helps other ETS2 and ATS players find the plugin
- **Share it** with your trucking friends, on Reddit, Discord or the SCS forums
- **Report bugs or share your favourite settings** in the [issues](../../issues)

Every star motivates me to keep improving it. Thank you! 🙏

## 📄 License

[MIT](LICENSE): free to use, change and share. The SCS Telemetry SDK headers in `src/include` belong to SCS Software and keep their own license.

---

**Made with ❤️ for the truck sim community**

Happy trucking & rumbling! 🚛💨
