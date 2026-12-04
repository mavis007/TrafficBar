# TrafficBar

**Network speed, CPU/GPU temperature & power, and battery status — right on your Windows 11 taskbar.**

A lightweight C++/MFC taskbar monitoring strip. Transparent background with per-pixel
antialiasing, docked to the left of the system tray. Built specifically for Windows 11's
XAML-composited taskbar, no WebView2 involved, ~60–80 MB memory footprint.

English | [中文](README.md)

![Screenshot](docs/screenshot.png)

```
↑7K/s     CPU 37W    GPU 22W    59W (total)
↓14K/s    CPU 53°C   GPU 41°C   BAT AC
```

---

## Why this exists

Plenty of taskbar monitors on Windows 11 either freeze at a stale value or fail to
show anything at all. The root cause is that **the Windows 11 taskbar is composited
with XAML (`Windows.UI.Composition`)**. A plain GDI window can `SetParent` to
`Shell_TrayWnd` successfully, `WM_PAINT` fires as usual, and yet nothing appears on
screen — the content is buried under the XAML layer.

This project verified and documented every trap along the way:

- `WS_EX_LAYERED` is mandatory, otherwise the window gets swallowed;
- color-key transparency leaves a magenta fringe around antialiased text — switched to
  `UpdateLayeredWindow` with per-pixel alpha;
- the repositioning test must compare the tray area's **width**, not its left edge —
  using the left edge creates a feedback loop where the window chases itself;
- `CDialogEx::Create` already triggers `OnInitDialog` internally, so the window must
  never be repositioned afterwards.

The details live in the source comments — search for 「踩过」 or 「坑」.

---

## Features

| Item | Notes |
|---|---|
| Upload / download speed | Auto scaling K/M/G, filters WFP/QoS/virtual adapters to avoid double counting |
| CPU power / temperature | From LibreHardwareMonitor via MSR |
| GPU power / temperature | NVIDIA / AMD / Intel |
| Total power draw | Battery discharge rate when unplugged; CPU+GPU sum as an approximation when charging |
| Battery | `AC` when plugged in, remaining runtime (e.g. `2h15`) otherwise |

- Temperature color scale: orange at `≥70°C`, red at `≥85°C`
- Per-pixel transparent background — the real taskbar color and wallpaper show through
  (adapts to light/dark theme automatically)
- Tray icon context menu: autostart toggle, exit
- Single instance

---

## Requirements

- Windows 11 (Windows 10 probably works, untested)
- **Administrator privileges** — required both for taskbar embedding and sensor access
- **PawnIO driver**: LibreHardwareMonitor 0.9.5+ uses PawnIO for MSR access.
  **The driver ships with this package** (`PawnIO.sys`, 83 KB); on first launch the app
  offers to install it automatically — just click Yes. You can also run
  `winget install -e --id namazso.PawnIO` manually.
- No extra runtime needed beyond .NET Framework 4.7.2 (bundled with Windows)

---

## Quick start

`dist/` contains a ready-to-run build:

```
dist/
├── TrafficBar.exe
├── TrafficBar.exe.config
└── bin/                    ← 24 dependency DLLs, don't delete
```

Double-click `TrafficBar.exe` (one UAC prompt).

The tray icon may be tucked into the `^` overflow area — to pin it:
**Settings → Personalization → Taskbar → Other system tray icons → enable TrafficBar**.

### Autostart without UAC prompts

A scheduled task is the clean way — it starts at logon with no confirmation:

```bat
schtasks /Create /TN "TrafficBar" /TR "\"full\path\to\TrafficBar.exe\"" /SC ONLOGON /RL HIGHEST /F
```

---

## Building from source

Requires **Visual Studio 2022/2026** with the Desktop C++ workload and **MFC**.

1. Open `TrafficBar.vcxproj`
2. Select `Release | x64` and build
3. Output lands in `Bin\x64\Release\`

Before publishing, replace `<YOUR NAME>` in the copyright headers under `src/`
(GPL requires the author be identified).

---

## Project layout

```
src/                     source
├── TrafficBar.cpp/h     entry point: single instance, dependency dir, main window
├── TaskBarDlg.cpp/h     the core: docking, per-pixel alpha drawing, reposition debounce, tray
├── NetSampler.cpp/h     network sampling (GetIfTable2, 64-bit counters)
├── BatterySampler.cpp/h battery state, charge/discharge power, runtime
└── HardwareSampler.cpp/h CPU/GPU temp & power (loads OpenHardwareMonitorApi)
res/trafficbar.ico       app and tray icon
docs/screenshot.png      screenshot
dist/                    prebuilt binaries
dist/PawnIO.sys         driver (GPL-2.0, auto-installable on first run)
```

### Why dependencies live in `bin/`

The app needs 24 DLLs; flattening them into the main folder is messy, so the layout is
"executable + dependency folder". Two things are required, and both are mandatory:

1. **Native DLLs** — call `SetDllDirectory("<exe dir>\bin")` at process start
2. **Managed assemblies** — `LibreHardwareMonitorLib` and friends ignore the native
   search path; you must add `<probing privatePath="bin"/>` to `TrafficBar.exe.config`

---

## Troubleshooting

### Nothing shows on the taskbar

Check whether the executable has been tagged with a low integrity label:

```bat
icacls "TrafficBar.exe" | findstr /i Mandatory
```

If it prints `Mandatory Label\Low Mandatory Level`, the file was tagged —
**cloud sync clients such as OneDrive will do this**. The resulting process runs at low
integrity and `SetParent` is refused with `err=5`.

Fix:

```bat
icacls "." /setintegritylevel Medium /T /C
```

Best cure is to keep the app off synced folders, or repair the label at startup the way
`trafficbar.bat` does.

### Temperature/power shows `--`

**The most common cause is a missing PawnIO driver.** Check with:

```bat
sc query PawnIO
```

If it reports the service is not installed, the app will offer to install it
automatically on next launch (the driver ships with the package). To install manually:

```bat
winget install -e --id namazso.PawnIO
```

Then restart the app.

> If antivirus blocks the automatic install (registering a kernel driver is a
> sensitive action), use the `winget` command above instead — same result. Symptom of a missing driver: `HW cpu=0.0C/0.0W gpu=-1.0C/-1.0W`
in the log — no error is raised, but the values are zero because
LibreHardwareMonitor can't get MSR access.

Other possibilities:

- Make sure the DLLs in `bin\` weren't quarantined by antivirus
  (`RAMSPDToolkit-NDD.dll` and `DiskInfoToolkit.dll` are commonly flagged).
- Check `debug.log` next to the executable — hardware init failures and sensor readings
  are logged there.

### Total power shows `--`

When plugged in with a full battery, the pack neither charges nor discharges, so this
value simply isn't measurable. Expected behavior.

---

## Changelog

Latest builds on [Releases](https://github.com/mavis007/TrafficBar/releases).

### v1.0.7 — Driver renamed to dodge OneDrive false positives

- The bundled driver is now `PawnIO.dat` instead of `PawnIO.sys`. OneDrive classifies a `.sys`
  kernel driver as malicious, refuses to sync it, and in practice removes neighbouring files too
  (the project's `src` directory was lost this way once). Only the extension changed; the installer
  copies it to `PawnIO.sys`
- Still accepts the old layout: a plain `.sys` next to the executable works too

### v1.0.6 — Adjustable font and spacing

- **Font size**: enter a numeric font size (8–24) from the context menu; label follows at 72%,
  network text at 93%
- **Row gap**: enter a pixel value (−12 to 20); 0 is standard, negative tightens, positive spreads
- Column widths scale with the font, so no column collisions at any size
- Both settings persisted to `config.ini`

### v1.0.5 — Stability and configurability

- **Sampling moved off the UI thread**: walking the `LibreHardwareMonitor` hardware tree can take
  an unpredictable amount of time. It used to run inside the message loop, so a misbehaving
  driver would freeze the window. Now a dedicated thread samples and the UI only reads a snapshot
- **SEH guard around hardware sampling**: three consecutive faults disable the hardware portion
  and fall back to network-only, instead of taking the process down
- **Full context menu**: toggle each display item independently (net / CPU / GPU / total / battery),
  refresh interval (1 / 2 / 5 s), and an About dialog
- **Self-fitting layout**: disabled items take no space, so the width follows the content
  (136 px with net+CPU only, 274 px with everything on)
- Settings persisted to `config.ini`
- GitHub Actions build pipeline

### v1.0.4 — Hardware tree diagnostics

- On first sample, the hardware tree enumerated by LibreHardwareMonitor is written to `debug.log`,
  to diagnose platforms that report no data
- Fixed the diagnostic misclassifying frequency sensors as temperature (it printed bogus values
  such as 4756 °C)

### v1.0.3 — Driver bundled

- The driver ships as `dist/PawnIO.dat` (83 KB, GPL-2.0) — see the note on the extension below
- On first launch, if the driver is missing, the app asks and then installs it automatically:
  copy driver → register kernel service → write uninstall info
- Ships 2.0.1 rather than the newer 2.2.0: the latter's signature lives in a `.cat` file, so
  distributing the bare `.sys` makes Windows refuse to load it

### v1.0.2 — PawnIO detection

- Detects the PawnIO driver at startup and prints the install command in the log when missing
- Readings ≤ 0 are treated as invalid, so a missing driver no longer shows misleading `0°C / 0W`

### v1.0.1 — AMD APU support

- Fixed a `null` sensor value throwing an exception that **aborted the whole collection pass**
  (common on AMD platforms)
- Walk `SubHardware` to find the APU integrated GPU, which hangs off the CPU node
- Added a diagnostic reading line every 30 s (`HW cpu=..C/..W gpu=..C/..W`)
- New icon: whale plus ascending bar chart

### v1.0.0 — Initial release

- Taskbar docking with per-pixel transparent background
- Five readings: upload/download speed, CPU and GPU temperature & power, total power, battery
- Tray icon, single instance

---

## Third-party components

| Component | License | Purpose |
|---|---|---|
| [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor) | MPL-2.0 | CPU/GPU temperature and power sensors |
| [OpenHardwareMonitorApi](https://github.com/zhongyang219/TrafficMonitor) | GPL-3.0 | C++ wrapper around LibreHardwareMonitor (from the TrafficMonitor project; power-reset bug fixed) |

The DLLs under `bin/` are runtime redistributables of the components above.

---

## License

[GPL-3.0](LICENSE)

This program is free software: you can redistribute it and/or modify it under the terms
of the GNU General Public License as published by the Free Software Foundation, either
version 3 of the License, or (at your option) any later version. No warranty.
