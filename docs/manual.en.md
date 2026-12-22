# GuestBridge manual

[Español](manual.es.md) · [Back to the main page](../README.md)

- [The panel](#the-panel)
- [Send: your camera, microphone and screen](#send-your-camera-microphone-and-screen)
- [Receive: how you hear and see the call](#receive-how-you-hear-and-see-the-call)
- [Outputs: tracks, NDI and OMT](#outputs-tracks-ndi-and-omt)
- [Audio recording](#audio-recording)
- [Production: layouts, active speaker and waiting room](#production-layouts-active-speaker-and-waiting-room)
- [Name labels](#name-labels)
- [Guests panel and quick mutes](#guests-panel-and-quick-mutes)
- [If something fails](#if-something-fails)

## The panel

- **Open Discord** opens the Discord window. Sign in there and use it as usual.
- The window's **X only minimizes it**, so the call goes on. To leave, use **Close Discord**.
- **Guests** opens the list of people in the call.
- **Settings** has all the options below.
- **Clean up Discord sources** deletes every "Discord – Name" source and creates again those of the people in the call. **Undo cleanup** brings them back.

Each person's source is remembered. If you move it, resize it or add filters, it will be the same next time that person joins.

## Send: your camera, microphone and screen

Choose any OBS source or scene:

- **My camera**: a source or a whole scene.
- **My microphone**: an OBS audio source, with its filters. If your source already reduces noise, turn that off in Discord so it isn't applied twice.
- **My screen** and **My screen's audio**: what others see when you press *Share Your Screen* in Discord.

In Discord, the only camera and microphone listed are **OBS – GuestBridge**.

## Receive: how you hear and see the call

- **Mute the Discord window**: the call is then heard only through OBS. To hear it yourself, turn on monitoring for the sources in *Edit → Advanced Audio Properties*.
- **Orange warning**: if Discord plays on your computer and OBS is also capturing the desktop audio, guests may be heard twice in your stream. Mute one of the two.
- **Guest audio**: separate for each person (recommended), or a single mix in *Active speaker*. With the single mix, per-person tracks and recordings do not work.
- **Shared screens**: in the GuestBridge scene or in a scene of their own. To see one, click *Watch Stream* in the Discord window. GuestBridge can notify you when someone starts sharing.
- **Arrange sources automatically**: turn it off to keep your own layout.

## Outputs: tracks, NDI and OMT

- **Audio track per person**: each person also goes to their own OBS track, from 2 to 6. Everyone is still on track 1. To record them, check those tracks in *Settings → Output → Advanced → Recording*.
- **NDI**: requires DistroAV and the NDI Runtime, both installed.
- **OMT**: included. It only uses resources while someone is receiving it.

## Audio recording

When you record in OBS, GuestBridge can save **one audio file per person**, with no limit on the number of people. It does not record video per person.

- Formats: WAV 24-bit, WAV 32-bit float, FLAC and MP3.
- The files go to a folder next to your recording, with a `markers.txt` file that says where each one starts.
- WAV files carry a time stamp, so a compatible DAW or editor can place them in sync.

## Production: layouts, active speaker and waiting room

![The Production tab in the settings window](img/settings.png)

- **Layouts**: grid, large speaker with a row below, or large speaker with a side column. A shared screen takes the large spot.
- **Active speaker**: a source that always shows who is speaking. You can add it to any scene.
- **Border**: surrounds whoever is speaking. You can change the color and the sensitivity.
- **Waiting room**: new people stay on hold until you put them on air. While on hold they are not seen or heard in OBS, but in Discord everything stays the same.

## Name labels

They can be always visible or appear when someone starts speaking. You can choose the font, colors, position and a second line of text for each person. You can also use an OBS source or scene of your own as the label.

Choose where they appear: the GuestBridge scene, other scenes, NDI or OMT.

## Guests panel and quick mutes

![The guests panel, with one person on air and another on hold](img/guests.png)

- **On air / On hold** for each person.
- **My voice reaches Discord**: mutes you only in Discord. Your stream still hears you.
- **Call audio**: silences the whole call for you, your stream and your recording. The others don't notice.

Both mutes have hotkeys in *OBS Settings → Hotkeys*.

## If something fails

- **The panel is missing**: enable it in the *Docks* menu.
- **Someone is frozen or missing**: use *Clean up Discord sources*.
- **Video is choppy**: every camera uses the processor. Close other programs, or ask someone to turn off their camera.
- **Still failing**: open an [issue](https://github.com/MAYORBOOMER/GuestBridge/issues) with your OBS version, what you did and the OBS log (*Help → Log Files*). **The log may contain names of people in your call and of your computer: check it first.**

GuestBridge depends on Discord's web app. If Discord changes it, something may stop working until there is an update.
