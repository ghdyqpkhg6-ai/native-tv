---
description: "Replace LG’s screen saver on a rooted webOS TV with a clock, starfield, fireworks or the TV’s own readings."
---

# Screen savers

The **Screen savers** tab of the **Display** section, `/?tab=screensaver`, provides sixteen alternatives to LG's default:

* Clock
* Clock with date, with seconds, the weekday and the date in the TV's menu language. It follows Native Tv Home's [Clock format](home.md), 24-hour by default
* Black screen, nothing on screen (on an OLED the pixels are off)
* Starfield
* Fireworks
* Bokeh, soft circles of light drifting in and out
* Harmonograph, pendulum ribbons of light weaving and fading on black
* Filament, swarms of light circling and trailing across black
* Currents, streams of light flowing along a slowly changing wind
* Veils, translucent ribbons of light rippling slowly
* Incense, thin streams of coloured smoke rising and curling
* Murmuration, flocks of light swooping after their leaders
* Vortex, whirlwinds of light spiralling up swaying funnels
* Neo, columns of falling glyphs
* Tesseract, a four-dimensional cube turning in fine lines of light
* Panel vitals, showing the TV's own panel hours and refresher countdown

Each mode but the black screen offers dim and bright variants, and visual elements continuously drift across the screen to prevent OLED burn-in or image retention.

**Start after** is shown on TVs that report LG's screen-saver timer. The **3 minutes**, **10 minutes**, **20 minutes** and **30 minutes** choices use LG's timer. Where Native Tv can watch remote input, the menu also offers **1 minute** and **2 minutes**. These choices ask the TV to start its screen saver after idle time with no playback, and skip HDMI and live TV. The same choices appear under **Options** on the TV app's Screen Saver page.

A firmware update restores the LG default.

A new menu language reaches **Clock with date** when the server next starts or the screen saver is picked again.

On webOS 12 and later they are experimental: the tab shows a switch above the list that turns them on, after a warning, and until then only LG's default can be chosen. See [Experimental features](../administration/experimental.md) for why.

## Live wallpaper screen saver

Live wallpapers are off unless `config.json` has `"liveWallpapers": {"enabled": true}`, read when the server starts. While they are off, the setting below and Home's live wallpaper and music settings are not shown, and none plays; the choices made before are kept.

The TV app's **System** section, under **Timers**, has **Live wallpaper screen saver**: Off (the default), 1, 2, 3, 5, 10, 15 or 30 minutes. After the TV has sat idle that long, Native Tv Home comes to the front and plays one of the TV's own live wallpapers full screen on the TV's video decoder, silent, with the time and date small in a corner. The time and date move a few pixels each minute. Any key on the remote, or a click, closes it, and the app that was open before comes back; Home and other apps opened from the remote end it too.

Idle means what it does for [Switch off when idle](advanced.md#switch-off-when-idle): no key pressed and no app, input or volume changed. It never starts while anything is playing, on an HDMI input or on Live TV, or over LG's own screen saver; a film paused for good gets it within half a minute of the time. It needs Native Tv Home and `allowControl`. The saver's own video does not keep the TV on: Switch off when idle still switches it off.

What it shows is `screenTime.saverSource`: `video`, a live wallpaper (the default), `gallery`, the pictures of the wallpaper gallery, or `aurelle`, only the photographs sent from Aurelle. Without sent photographs the gallery stands in, and without a gallery the live wallpaper, or the time alone while live wallpapers are off. Photographs need no live wallpapers.

The video is `screenTime.saverVideo` in `config.json`, the name of one of the videos in the live wallpaper list (for example `black-hole.mp4`); without one, or when it is missing, the first of the TV's own videos plays, never one from a USB drive. The time is `screenTime.saverMinutes`.

## Photo screen saver

The TV app's **Screen Saver** section has a **Photos** page once the TV's [wallpaper gallery](home.md) holds pictures:

* **Photo screen saver**: Off (the default) or after 1 to 30 minutes of idle time. Idle means the same as for the live wallpaper screen saver above, and it has the same limits; only one of the two is in use. It does not need live wallpapers to be on.
* **Pictures**: the ones sent from Aurelle, or every picture of the gallery.
* **Each photo stays**: how long a photo shows.
* **Show it now**: the same page straight away. While the photo screen saver is in use, **Screensaver** in Quick settings opens it too.

Each photo fills the screen, moves very slowly and gives way to the next in a soft change. Every photo comes once before any comes again, in a new order each time. A portrait or square photo is shown whole. The time and date stand at the foot with the photo's name, if it has one, across from them; they move a few pixels each minute and change sides every ten minutes. From ten in the evening to six in the morning the photos are shown darker. Any key on the remote, or a click, closes it, and the app that was open before comes back.

## Starting it from the dashboard

**Start screen saver** asks the TV for its screen saver. It is greyed out, with the reason, on an HDMI input or Live TV, and while the screen is off, the TV is in standby or the panel is being compensated, where the TV refuses it. Some TVs accept the request and then refuse it; a G3 on webOS 9.2.2 refused every one, its own idle screen saver included. There the dashboard opens the screen saver itself, unless something is playing full screen or playback cannot be checked. Any key on the remote, including Home and the coloured buttons, or a second press of the button closes it. A failed close leaves it tracked so another press can retry. The TV does not know about a screen saver opened this way: its power state stays On, in the dashboards and in Home Assistant, and watch time counts the app beneath it. The Screen Saver sensor does show it.

![Quick controls with the screen off: the Screensaver button greyed out](../screenshots/quick-controls-screen-off.png){ width="280" }

![Screen savers tab: the list of screen savers with LG default marked In use, and Start screen saver beside it](../screenshots/screen-savers.png)

*The Screen savers tab; the list continues below the fold.*

