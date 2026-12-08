# AI Notes for ESP-Mosaico

A pocket voice notebook for Espressif's ESP-Mosaico (ESP32-S31). Press a button,
talk, and get your own words back as a note with a to-do list.

**Author:** MOO ([Moo93Egy](https://github.com/Moo93egy))  
**Co-author:** Claude (Anthropic)

## Screenshots

Captured from the board. Note titles, the address and the PIN were replaced with sample text. The last two screens are renders with sample data.

| Notes | Note | Done |
|---|---|---|
| ![Notes](docs/screenshots/home.png) | ![A note](docs/screenshots/note.png) | ![Done](docs/screenshots/done.png) |

| Setup warning | Add a to-do | Settings |
|---|---|---|
| ![Setup](docs/screenshots/setup.png) | ![Add a to-do](docs/screenshots/add-todo.png) | ![Settings](docs/screenshots/settings.png) |

## Features

- Record up to 2 minutes with the **Talk** button or the AI button.
- Transcription in your own words, with a short title, to-dos and a priority.
- Review each note, then **Save** or **Discard** it.
- Notes ordered by date or by priority (P1 urgent, P2 normal, P3 low).
- **To do** and **Done** tabs; add a to-do by keyboard or by voice.
- **Archive** a note from its screen to clear it off the Notes tab. Switch the Notes
  tab to **Archived** to read it or **Restore** it. Archiving hides the note's open
  to-dos; completed to-dos stay in the Done tab as a history.
- Settings on the device: accent colour, background colour and screen rotation.
- A web page served by the board for your API key, your name and reading notes.

## What you need

- An ESP-Mosaico board with Wi-Fi set up in Vibe Mode.
- An API key for **Google Gemini** (Google AI Studio) or **OpenRouter**, with a
  model that accepts audio. The default is `gemini-3.8-flash`.

## First use

1. Start the app. Without a key it opens the setup page and shows an address and
   a PIN. Later: **Settings > Web setup**, or hold the AI button.
2. Open the address from a device on the same Wi-Fi, enter the PIN and your key.
3. Press **Talk**.

## Privacy and security

- Your recordings are sent to the provider you choose (Google or OpenRouter).
  Their terms apply, and free models may keep or train on what you send.
- The API key is stored **unencrypted** in the board's flash (no flash or NVS
  encryption). Anyone who gets the board and reads its flash could use your API
  quota or run up charges on your account. Use a key made only for this board,
  with a spending limit, and revoke it if the board is lost. **Remove the key**
  on the setup page deletes it from the board.
- The setup page uses plain **HTTP**. The PIN only limits who can use the page;
  it does **not** encrypt the key on its way to the board. Use it only on a
  network you trust. The board shows a warning on screen and the page shows one
  before you enter a key.
- Calls from the board to Google or OpenRouter use HTTPS with certificate checks.
- Notes are kept on the board (up to 150). Installing another app may overwrite
  them.

## Build from source

This project lives inside Espressif's
[esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) workspace,
which provides the board support package, tools and the pinned ESP-IDF version.

1. Clone the workspace and initialise its submodules as its README describes.
2. Clone this repository into `projects/ai_notes`.
3. With the pinned ESP-IDF activated, from the workspace root:

```sh
python mosaico.py iris system-update --project projects/ai_notes
```

The board must be in Vibe Mode and connected by USB.

The screen layout is generated: edit `components/app_notes_ui/ui/make_scene.py`
and run it with Python to rewrite `main.json`.

## Layout

| Folder | Contents |
| --- | --- |
| `main` | Start-up only |
| `components/app_flow` | Screens and what happens between them |
| `components/app_notes_ui` | Screen layout and drawing |
| `components/app_recorder` | Microphone, Wi-Fi and the cloud request |
| `components/app_store` | Settings and saved notes |
| `components/app_web` | Setup web page |
| `components/app_display` | Panel and touch, from the Mosaico template |
| `components/app_config` | Saved Wi-Fi from Vibe Mode, from the template |

## Credits and licence

Apache License 2.0, see `LICENSE`. Built from the ESP-Mosaico application
template by Espressif Systems; their copyright notices remain in those files.
The record, review and follow-up flow was inspired by Followup by ALXV Labs and
its fork Chroninkle; none of their code is used. DejaVu fonts are under their own
licence in `components/app_notes_ui/ui/fonts/LICENSE`. ESP-GSP and other
components downloaded at build time keep their own licences.
