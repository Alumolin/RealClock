# RealClock

**English** · [Русский](README.ru.md)

RealClock is a portable clock for **Windows 11 x64**. It displays the current date and time even if you intentionally set your Windows clock to a different date or time. It doesn't change the Windows clock.

## Download and run

1. Download [`RealClock.exe`](../../releases/download/v0.1.0/RealClock.exe) from [Releases](../../releases). Use the executable under **Assets**, not the source code archive.
2. Save it in a folder where you want to keep it and double-click it. No installer or administrator rights are required.
3. Click the tray icon or double-click the floating clock to open settings. The app interface is in Russian.

## Tray icon and floating clock

- **Tray icon:** Hours appear above minutes. Hover over it to see the date, time, UTC offset and time source. If Windows hides the icon, drag it out of the hidden-icons area to keep it visible.
- **Floating clock:** On first launch it appears near the Windows clock on the primary display. Drag it into place; RealClock remembers its position. Turn off **Окно поверх системных часов** to use only the tray icon.
- **Settings:** Choose the Windows time zone or a region, use the taskbar theme or select dark/light mode, and optionally show seconds or start RealClock when you sign in. Click **Сохранить** to save.
- **Right-click menu:** Sync now, enter the time manually, reset the window position or exit.

## Where the time comes from

RealClock gets UTC over NTP, trying `time.cloudflare.com` and then `time.windows.com` by default. You can specify your own server. NTP uses UDP port 123. After a sync, a Windows monotonic timer keeps the clock running independently of changes to the system clock. RealClock applies the selected time zone using Windows time-zone rules.

The app resyncs every 30 minutes and after wake from sleep. If a sync fails, it keeps counting from the last known time and retries after a minute. If it hasn't synced since launch, it shows dashes. To start offline, right-click and choose **Ввести время вручную…**, then enter the date and time in the selected zone.

## Build from source

Install **Desktop development with C++** and a Windows SDK with Visual Studio 2022 or Build Tools 2022. Open **x64 Native Tools Command Prompt for VS 2022** at the repository root and run:

```bat
src\build.cmd
```

The C++17/Win32 build outputs `src\build\RealClock.exe`.
