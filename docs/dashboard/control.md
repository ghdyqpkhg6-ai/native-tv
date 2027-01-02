---
title: Control an LG webOS TV from a browser
description: "Control an LG webOS TV from a browser: D-pad, volume, playback keys, picture presets, sound output, apps and power."
---

# Control

The **Control** tab, `/?tab=control`, is the top of the **Overview** section, above the [Metrics](metrics.md) readings. It turns the TV into a locally controlled device over the home network, operating directly with webOS without relying on LG's cloud services or mobile applications.

## Navigation and playback

* **D-pad navigation:** the **Remote** button, bottom right on every screen, opens a sheet with the directional arrows (Up, Down, Left, Right), OK/Select, Back, Home and Settings (LG's quick settings) to navigate webOS menus and built-in interfaces.
* **Keyboard:** while the Remote sheet is open, a computer's keyboard works as the remote: the arrow keys, Enter for OK, Esc or Backspace for Back, H for Home, M for Settings, Space for play or pause and K for mute. Keys typed into a field, or pressed with Ctrl, Alt or Cmd, are left to the page.
* **Typing on the TV:** under the arrows, the Remote sheet has a box that types into the text field the TV has open, such as an app's search or a sign-in. **Send** types the text at the cursor, **Delete** removes the last character and **Enter** presses Enter, so a long title or a password need not be spelled with the arrows. Text is up to 256 characters, with no line breaks. When no text field is open the TV refuses, and the box keeps the text and says so. It needs `allowControl`, and goes through `POST /api/keyboard` for other tools.
* **Media playback:** Dedicated transport controls (Play/Pause, Stop, Rewind, Fast Forward) under the picture preview.
* **Volume and mute:** Volume slider, precision step buttons beside it where the sound output takes only steps, and a one-click mute toggle.
* **Source selection:** One-click switching across active TV inputs, including HDMI ports and Live TV, with a tick marking the current display source. The preview above it names what is on screen, with its signal.

## Picture and sound

* **Picture mode presets:** Instant switching between calibrated picture modes (such as Cinema, Filmmaker, ISF Expert, Game Optimizer). The presets offered adapt dynamically to what is currently playing, displaying Dolby Vision presets for Dolby Vision content and HDR presets for HDR signals.
* **OLED light and backlight:** Live slider adjusting the panel luminance level for the active picture mode.
* **Energy saving:** Quick toggles for Auto, Off, Minimum, Medium, Maximum, and Screen off energy-saving states.
* **Picture profiles:** The picture settings kept under a name, such as Day or Night; see [below](#picture-profiles).
* **Sound output routing:** Switch audio output between TV Speaker, HDMI ARC, Optical, Headphone, and Bluetooth.

### Picture profiles

The **Picture** card on the Overview keeps up to 20 picture profiles, each named in up to 40 characters.

* **Save current settings** asks for a name and keeps the picture mode and the settings LG's menu offers in it, such as OLED light, contrast, colour, sharpness, motion and white balance. Settings greyed out or hidden for what is on screen are left out. A name already in the list replaces that profile, after asking.
* **Use** switches to the profile's picture mode and writes only the settings that differ, for the input on screen. LG keeps picture settings apart for each input and for SDR, HDR and Dolby Vision, so a profile is used only in the dynamic range it was saved in; in another it reads **Only for SDR**, or the range it is for.
* **In use** marks a profile whose mode and settings are the ones on screen.
* **Undo last change** puts back the settings that were there before a profile was used, once, on the input they were changed on. Going from one saved profile to another keeps the undo of the last settings that were not saved.
* **Rename** and **Delete** leave the picture as it is.

Nothing is written when the TV's picture settings cannot be read, or when the settings about to change could not be kept for undo. When the TV refuses a setting, the others are still written and the message names it. The picture cannot be saved or changed while LG's Gallery is on screen. The buttons need `allowControl`.

Profiles stay on the TV, in `/var/lib/tvweb/picture-profiles.json`, and are not part of **Settings backup**, as picture settings suit one panel. In Home Assistant they are the [Picture Profile](../integrations/home-assistant-entities.md) select, which an automation can use to switch by time of day; Native Tv has no schedule of its own.

The way profiles are read and written comes from [Glasshouse](https://github.com/rorygallagher2024/glasshouse), which measured it on a C2 and a B8. Native Tv's has been tried against a stand-in for the TV, not on a TV.

![The Picture card with two profiles, Day in use and Night with Use, Rename and Delete, above Save current settings and Undo last change](../screenshots/picture-profiles.png){ width="460" }

*The Picture card, from the emulator.*

## Panel, timers and power

* **Screen blanking:** **Screen off** turns off the OLED or LCD panel immediately while audio and background services continue running. **Screen on** or any remote interaction restores the picture.
* **Screensaver:** Triggers the configured screensaver directly on the TV.
* **Sleep timer:** Starts or cancels LG's own sleep timer, the one the TV's quick settings show (Off, 10, 30, 60, 90, or 120 minutes). A running timer shows as the smallest of these that covers the time left, so one started for longer from LG's menu shows as 120.
* **Power and reboot:** Switches the TV between standby and on, or performs a full operating system reboot.

## Apps and remote tools

* **App launcher:** Launch installed webOS applications directly from the dashboard grid.
* **Remote tools & utilities:** Collapsible section grouping quick on-screen actions:
  * **Screen notifications:** Send instant on-screen toast notifications (up to 120 characters) to display messages on the TV.
  * **Open a web page:** Enter any HTTP or HTTPS URL to launch it immediately in the TV's native web browser.

![Control, at the top of the Overview: the picture preview with the transport controls and the source, and Quick controls with the volume, the panel buttons and power](../screenshots/dashboard.png)

*The controls at the top of the Overview, with the Metrics readings starting under them.*

