# QontrolPanel

[![CI](https://github.com/ChrisLauinger77/QontrolPanel/actions/workflows/ci.yml/badge.svg)](https://github.com/ChrisLauinger77/QontrolPanel/actions/workflows/ci.yml)
[![Version](https://img.shields.io/github/v/release/ChrisLauinger77/qontrolpanel)](<>)
[![Github All Releases](https://img.shields.io/github/downloads/ChrisLauinger77/qontrolpanel/total.svg)](<>)
[![license](https://img.shields.io/github/license/ChrisLauinger77/qontrolpanel)](<>)

<img src="resources/icons/icon.png" alt="QontrolPanel icon" width="128" height="128">

QontrolPanel is an enhanced audio panel for Windows. It provides output and input volume / device / mute control as well as application volume mixer and [headsetcontrol](https://github.com/Sapd/HeadsetControl) integration.

![image](.assets/screenshot.png)

## HeadsetControl integration

![image](.assets/screenshot_hsc.png)
For a list of supported headsets visit [here](https://github.com/Sapd/HeadsetControl?tab=readme-ov-file#supported-devices).

If you like my work, please consider supporting me ! <br><br>
<a href="https://ko-fi.com/ChrisLauinger77" target="_blank">
<img src="https://cdn.prod.website-files.com/5c14e387dab576fe667689cf/670f5a01cf2da94a032117b9_support_me_on_kofi_red-p-500.png" alt="Support me on Ko-fi" width="30%">
</a>
<a href="https://www.buymeacoffee.com/christianlz" target="_blank"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" style="height: 60px !important;width: 217px !important;" ></a>

## Usage

Left click on the tray icon to reveal the panel.<br>
Click anywhere or left again on the tray icon to close the panel.<br>
Double click on tray icon will open the settings pane. Turn this off in the General section to open the panel without the double-click delay.<br>
Default section of settings pane is configurable in General section.

Right-click the tray icon to open the tray menu, where you can switch the output and input device.

## Highlights

- **Tray-first controls:** Open the compact panel instantly from the Windows system tray.
- **Output audio:** Adjust volume, mute audio, and switch between playback devices.
- **Input audio:** Control microphone volume, mute state, and the active recording device.
- **Per-application mixer:** Manage individual app volumes, names, icons, locks, and background muting.
- **ChatMix:** Keep communication apps at a dedicated volume and restore their original levels afterward.
- **Media controls:** View artwork and track details, switch media sources, control playback, and seek through supported media.
- **Display controls:** Adjust internal and external monitor brightness and control Windows Night Light.
- **HeadsetControl integration:** Monitor supported headsets and configure battery alerts, sidetone, lighting and light color, equalizer presets, and more.
- **Keyboard shortcuts:** Configure global controls and per-application volume hotkeys.
- **Power and personalization:** Access Windows power actions from the panel or tray menu and customize the panel layout, appearance, language, and behavior.

## Translations

Translators should have a look [here](TRANSLATIONS.md).

## Installation / Upgrade

### Windows 11 Smart App Control

The QontrolPanel installer and `QontrolPanel.exe` are currently unsigned. The SignPath Foundation declined the project's application for free open-source signing, and paid signing is outside the project's budget. See [issue #280](https://github.com/ChrisLauinger77/QontrolPanel/issues/280) for details.

Smart App Control can block the installer or prevent QontrolPanel from launching, even after a successful WinGet installation. See [Microsoft's Smart App Control FAQ](https://support.microsoft.com/en-us/windows/security/threat-malware-protection/smart-app-control-frequently-asked-questions).

In the 2.11.0 portable release, Smart App Control can also cause a `Bad Image` error (`0xc0e90002`) when QontrolPanel loads `hidapi.dll`. The 2.11.1 release build links hidapi statically and omits that DLL.

### Winget

#### Install

```pwsh
winget install ChrisLauinger77.QontrolPanel
```

#### Upgrade

```pwsh
winget upgrade ChrisLauinger77.QontrolPanel
```

### Scoop

More information about scoop can be found [here](https://scoop.sh/).

#### Install

```powershell
scoop bucket add chrislauinger77 https://github.com/ChrisLauinger77/scoop-bucket
scoop install qontrolpanel
```

#### Update

```powershell
scoop update
scoop update qontrolpanel
```

### Manual

Download latest version [here](https://github.com/ChrisLauinger77/QontrolPanel/releases/latest).
Use the provided installer or download the archive, extract it, and run `bin/QontrolPanel.exe`.

## Build the project

See [here](BUILDING.md).

## Credits

- [Odizinne](https://github.com/Odizinne) for [this great tool I forked](https://github.com/Odizinne/QontrolPanel) and try to keep alive
- Used OCEAN sound effects from KDE
- Used icons from FlatIcon and VeryIcon
- Application icon from [Yogi Aprelliyanto](https://www.flaticon.com/authors/yogi-aprelliyanto)
- [Sapd](https://github.com/sapd/) for [HeadsetControl](https://github.com/Sapd/HeadsetControl)
