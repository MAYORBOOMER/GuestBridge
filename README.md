# GuestBridge

**Bring each person in your Discord call into OBS Studio as a separate source.**

[Español](README.es.md) · [Manual](docs/manual.en.md) · [Download](https://github.com/MAYORBOOMER/GuestBridge/releases)

> **Beta.** Windows only for now. Tested on OBS Studio 32.2 and 33.0, with two guests at the same time. Please report anything that fails in [Issues](https://github.com/MAYORBOOMER/GuestBridge/issues).

![OBS Studio with two Discord guests, each one as a separate source](docs/img/overview.png)

You use Discord as usual, in a window that opens from OBS. When someone joins the call, their source appears in OBS by itself, with their name, their video and their own audio.

## Please read before installing

- **This is not an official Discord product.** GuestBridge opens the Discord web app inside OBS and adds its own scripts to it. Discord's Terms of Service do not allow modified clients, so in theory Discord could take action against your account. Use it at your own risk.
- **It was made with AI.** I designed it, made the decisions and tested it on real equipment. Almost all of the code was written by an AI assistant (Claude, by Anthropic). The code is open so that anyone can review it. If you know C++ or JavaScript, a review is very welcome.

## What it does

- **One source per person**, with their name, camera and voice. If their camera is off, their profile picture is shown.
- **Shared screens** as separate sources, with their audio.
- **Your camera, microphone and screen, from OBS to Discord.** No virtual camera or virtual cable needed.
- **Automatic layouts**: grid, large speaker with a row below, or large speaker with a side column.
- **Active speaker** source and a border around whoever is speaking.
- **Name labels**, always visible or shown when someone starts speaking.
- **Waiting room**: decide who goes on air.
- **Quick mutes with hotkeys**: mute yourself only in Discord, or silence the whole call.
- **Separate audio**: one OBS track per person (up to 5), and one audio file per person when you record (WAV, FLAC or MP3).
- **NDI® or OMT output per person.** OMT is included. NDI requires [DistroAV](https://github.com/DistroAV/DistroAV) and the NDI Runtime.

| Active speaker, name labels and border | A shared screen with the cameras below |
|---|---|
| ![A large speaker with a name label and two guests in a row below](docs/img/speaker.png) | ![A large shared screen with two guests below](docs/img/screen.png) |

The [manual](docs/manual.en.md) explains each one.

## Install

You need 64-bit Windows and OBS Studio 31.1 or later.

1. Download the **Setup.exe** from [Releases](https://github.com/MAYORBOOMER/GuestBridge/releases) and close OBS.
2. Run it. The installer is not digitally signed, so Windows may show a warning: *More info → Run anyway*.
3. Open OBS. The **GuestBridge** panel appears. If it doesn't, enable it in the **Docks** menu.

If you use a portable copy of OBS, choose **Portable OBS** in the installer and select its folder. There is also a ZIP file, if you prefer to copy the files yourself.

## First steps

1. In the GuestBridge panel, click **Open Discord** and sign in.
2. In **Settings → Send**, choose your camera and microphone from your OBS sources.
3. Join a voice channel or a call. The sources appear in the **GuestBridge** scene.

## Privacy

GuestBridge has no servers of its own and collects no data. The video and audio move between Discord's window and OBS inside your computer. You sign in on Discord's own page: the plugin does not read or save your password.

If you turn on NDI or OMT, each person's video and audio become available to other computers on your local network.

## Build it yourself

You need Visual Studio 2022 with C++. The first run downloads the OBS files it needs.

```
cmake --preset windows-x64
cmake --build --preset windows-x64
```

macOS and Linux are planned, but not ready.

## License

GuestBridge is free software under the [GPL, version 2 or later](LICENSE). It includes:

- [shine](https://github.com/toots/shine), MP3 encoder (LGPL-2)
- [Open Media Transport](https://github.com/openmediatransport) libraries (MIT)
- The [obs-websocket](https://github.com/obsproject/obs-websocket) API header (GPL-2.0-or-later)

Built from the [OBS plugin template](https://github.com/obsproject/obs-plugintemplate). NDI® is a registered trademark of Vizrt NDI AB. Discord is a trademark of Discord Inc. This project is not affiliated with Discord or the OBS Project.
