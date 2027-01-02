/* Written by Native Tv: the remote keys set on its Apps tab, read from the
 * configd value nativetv.remoteKeys. First in com.webos.surfacemanager.keyFilters,
 * so a key set there never reaches LG's filters. */
var nativeTvKeyIds = {};
// Native Tv Home: the toast for Home until it is in place, and whether it is.
var nativeTvStarting = "";
var nativeTvHomeReady = false;
var nativeTvHoldingHome = false;
var nativeTvHoldOver = false;
var nativeTvEarlyDone = false;
var nativeTvStartAnswered = false;
var nativeTvSplash = false;
var nativeTvSplashDone = false;
var nativeTvMediaCodes = {"ok":28,"play":207,"pause":119,"stop":128,"rewind":168,"fastForward":208,"volumeUp":115,"volumeDown":114,"mute":113};
// What the player in front is doing, for a Play / Pause key; followed only once a key is set to one.
var nativeTvPlayState = "";
var nativeTvPlayStateWatched = false;
var nativeTvMediaRepeats = {"volumeUp":true,"volumeDown":true};
// What holding a key does, the Linux code its short press is sent back to LG with, and the keys now
// down, by key code. Only a key with a hold set waits for its release. From upstream Glasshouse #2495.
var nativeTvHoldMs = 600;
var nativeTvHoldIds = {};
var nativeTvHoldCodes = {};
var nativeTvHoldDown = {};
// The same by the key a Magic Remote sends for a button it timed itself (nativeTvHeldCodes).
var nativeTvHeldIds = {};
var nativeTvHeldDown = {};
// The key whose next press and release are the ones sent back to LG.
var nativeTvPassKey = null;
var nativeTvPassCount = 0;

// Key code by name; a name this firmware lacks is left out.
function nativeTvKeyCodes() {
    var codes = {};
    try { codes["netflix"] = WebOS.Key_webOS_Netflix; } catch (e) {}
    try { codes["amazon"] = WebOS.Key_webOS_Amazon; } catch (e) {}
    try { codes["disneyplus"] = WebOS.Key_webOS_Disneyplus; } catch (e) {}
    try { codes["lgchannels"] = WebOS.Key_webOS_LGChannels; } catch (e) {}
    try { codes["rakutentv"] = WebOS.Key_webOS_RakutenTV; } catch (e) {}
    try { codes["movies"] = WebOS.Key_webOS_USP; } catch (e) {}
    try { codes["hulu"] = WebOS.Key_webOS_Hulu; } catch (e) {}
    try { codes["iplayer"] = WebOS.Key_webOS_IPlayer; } catch (e) {}
    try { codes["freeviewplay"] = WebOS.Key_webOS_FreeviewPlay; } catch (e) {}
    try { codes["slingtv"] = WebOS.Key_webOS_SlingTV; } catch (e) {}
    try { codes["globoplay"] = WebOS.Key_webOS_Globoplay; } catch (e) {}
    try { codes["shahid"] = WebOS.Key_webOS_Shahid; } catch (e) {}
    try { codes["alexa"] = WebOS.Key_webOS_ALEXA; } catch (e) {}
    try { codes["googleassistant"] = WebOS.Key_webOS_GoogleVoice; } catch (e) {}
    try { codes["voice"] = WebOS.Key_webOS_Voice; } catch (e) {}
    try { codes["apps"] = WebOS.Key_webOS_Apps; } catch (e) {}
    try { codes["guide"] = WebOS.Key_webOS_TVGuide; } catch (e) {}
    try { codes["input"] = WebOS.Key_webOS_InputSource; } catch (e) {}
    try { codes["livetv"] = WebOS.Key_webOS_InputTV; } catch (e) {}
    try { codes["search"] = Qt.Key_Search; } catch (e) {}
    try { codes["info"] = WebOS.Key_webOS_Info; } catch (e) {}
    try { codes["help"] = Qt.Key_Help; } catch (e) {}
    try { codes["red"] = WebOS.Key_webOS_Red; } catch (e) {}
    try { codes["green"] = WebOS.Key_webOS_Green; } catch (e) {}
    try { codes["yellow"] = WebOS.Key_webOS_Yellow; } catch (e) {}
    try { codes["blue"] = WebOS.Key_webOS_Blue; } catch (e) {}
    return codes;
}

// The key some Magic Remotes send, once, in place of a button held, by the button's name: an MR22N's
// Guide sends List, an MR21N's Input the Home Hub key. From upstream Glasshouse #2503 and #2550.
function nativeTvHeldCodes() {
    var codes = {};
    try { codes["guide"] = WebOS.Key_webOS_ProgramList; } catch (e) {}
    try { codes["input"] = Qt.Key_Video; } catch (e) {}
    return codes;
}

// Reads the holds in value; `ids` is what the presses do, changed only for a button the paired remote
// sends the other way round. An error leaves no holds and the presses as they were.
function nativeTvHoldsChanged(value, codes, ids) {
    var holdIds = {}, holdCodes = {}, heldIds = {}, presses = {};
    nativeTvHoldIds = {};
    nativeTvHoldCodes = {};
    nativeTvHeldIds = {};
    try {
        var holds = value.holds || {}, backs = value.holdCodes || {}, swapped = value.swapped || [];
        var sends = nativeTvHeldCodes();
        for (var name in holds) {
            if (!holds.hasOwnProperty(name) || codes[name] === undefined || typeof holds[name] !== "string" || !holds[name]) continue;
            var own = codes[name], sent = sends[name];
            if (swapped.indexOf(name) !== -1 && sent !== undefined) {
                // Pressed, this remote sends the other key; held, the button's own.
                heldIds[own] = holds[name];
                if (ids.hasOwnProperty(own)) presses[own] = sent;
                continue;
            }
            holdIds[own] = holds[name];
            if (typeof backs[name] === "number") holdCodes[own] = backs[name];
            if (sent !== undefined && !ids.hasOwnProperty(sent)) heldIds[sent] = holds[name];
        }
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; no holds");
        return;
    }
    for (var key in presses) {
        if (!presses.hasOwnProperty(key)) continue;
        ids[presses[key]] = ids[key];
        delete ids[key];
    }
    nativeTvHoldIds = holdIds;
    nativeTvHoldCodes = holdCodes;
    nativeTvHeldIds = heldIds;
}

function nativeTvKeysChanged(payload) {
    try {
        var r = typeof payload === "string" ? JSON.parse(payload) : payload;
        var value = (r && r.configs && r.configs["nativetv.remoteKeys"]) || {};
        var set = value.keys || {};
        var codes = nativeTvKeyCodes(), ids = {};
        for (var name in set) {
            if (set.hasOwnProperty(name) && codes[name] !== undefined && typeof set[name] === "string") ids[codes[name]] = set[name];
        }
        // Home, only while Native Tv Home sets it.
        if (typeof value.home === "string" && value.home) ids[Qt.Key_Super_L] = value.home;
        nativeTvHoldsChanged(value, codes, ids);
        nativeTvKeyIds = ids;
        [ids, nativeTvHoldIds, nativeTvHeldIds].forEach(function (set) {
            for (var code in set) {
                if (set.hasOwnProperty(code) && set[code] === "media:playPause") nativeTvWatchPlayState();
            }
        });
        nativeTvStarting = typeof value.starting === "string" ? value.starting : "";
        nativeTvSplash = value.splash === true;
        if (!nativeTvEarlyDone) {
            nativeTvEarlyDone = true;
            nativeTvEarlyStart();
            nativeTvSplashStart();
        }
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; keys left as they were");
    }
}

// The first config read of a compositor start, which is before anything of
// Native Tv's own runs: asks the Homebrew Channel's service to run its
// startup script now rather than when LG's launcher asks it for its preview,
// some 20 s later (docs/development/tv-research.md). The script runs once per
// boot whoever asks first, and the boot hook shows the starting notice: shown
// here too it came twice, and again on a compositor restart mid-session.
// The boot hook, early: calls a bus service of ours (assets/early-service) that starts it at about
// 22 s rather than 43-48 s, when the Homebrew Channel runs its startup script. Named under
// com.webos.*, the only names this filter's role may call, and allowing this caller,
// com.webos.starfish.keyfilters. The bus is not ready for the call at the first config read:
// the first to get through was the third, about 2 s on. One try a second until about 33 s;
// the service runs once per boot.
function nativeTvStartTry() {
    if (nativeTvStartAnswered) return;
    try {
        lunaCall.send("com.webos.nativetv.boot", "/start", "{}", function () { nativeTvStartAnswered = true; });
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; boot hook not asked for");
    }
}

function nativeTvStartTries(n) {
    nativeTvStartTry();
    if (n > 0) genericTimer.set(1000, function () { nativeTvStartTries(n - 1); });
}

function nativeTvEarlyStart() {
    nativeTvStartTries(15);
}

// Where Native Tv Home opens at power-on (the boot hook's own conditions: the
// power-on reason is one LG opens Home for), the splash app is opened at once,
// and again when the input the TV starts on comes to the front over it, until
// the hook opens Home. Any other app first, or 90 s, and it is not opened again.
function nativeTvSplashStart() {
    if (!nativeTvSplash) return;
    try {
        genericTimer.set(90000, function () { nativeTvSplashDone = true; });
        lunaCall.send("com.webos.service.tvpower", "/power/getPowerOnReason", "{}", function (payload) {
            try {
                var r = typeof payload === "string" ? JSON.parse(payload) : payload;
                console.warn("nativetv keyfilter: power-on reason " + (r && r.reason));
                if (!r || ["aiKey", "lastPowerOn", "localKey", "remoteKey", "seniorHelp"].indexOf(r.reason) === -1) return;
                applicationManager.launch("com.tvweb.splash", JSON.stringify({ screen: "splash" }));
                lunaCall.subscribe("com.webos.applicationManager", "/getForegroundAppInfo",
                    JSON.stringify({ "subscribe": true }), nativeTvSplashForeground, true);
            } catch (e) {
                console.warn("nativetv keyfilter: " + e + "; no splash");
            }
        });
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; no splash");
    }
}

function nativeTvSplashForeground(payload) {
    try {
        if (nativeTvSplashDone) return;
        var r = typeof payload === "string" ? JSON.parse(payload) : payload;
        var id = r && r.appId;
        console.warn("nativetv keyfilter: in front " + id);
        if (!id || id === "com.tvweb.splash") return;
        nativeTvSplashDone = true;
        var input = id === "com.webos.app.livetv" || id.indexOf("com.webos.app.hdmi") === 0 ||
            id.indexOf("com.webos.app.av") === 0 || id.indexOf("com.webos.app.comp") === 0;
        // After bootd's own launch of the input, which a launch in the same instant lost to;
        // 0.5 s after it held on a B3 (webOS 10.3.2).
        if (input) genericTimer.set(500, function () { applicationManager.launch("com.tvweb.splash", JSON.stringify({ screen: "splash" })); });
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; no splash");
    }
}

function nativeTvSendKey(code, answered) {
    lunaCall.send("com.webos.service.networkinput", "/test/sendKeyCode", JSON.stringify({ "keyCode": code }), answered || function () {});
}

// The player in front and its state; none on an HDMI input or a menu. A subscription that ends, as
// when the service restarts, forgets the state, so a player last seen playing is not paused for ever.
function nativeTvPlayStateChanged(payload) {
    try {
        var r = typeof payload === "string" ? JSON.parse(payload) : payload;
        if (!r || r.returnValue === false || r.subscribed === false) {
            nativeTvPlayState = "";
            nativeTvPlayStateWatched = false;
            return;
        }
        var info = r.foregroundAppInfo && r.foregroundAppInfo[0];
        nativeTvPlayState = info && info.playState ? String(info.playState) : "";
    } catch (e) {}
}

function nativeTvWatchPlayState() {
    if (nativeTvPlayStateWatched) return;
    nativeTvPlayStateWatched = true;
    try {
        lunaCall.subscribe("com.webos.media", "/getForegroundAppInfo",
            JSON.stringify({ "subscribe": true }), nativeTvPlayStateChanged, true);
    } catch (e) {
        nativeTvPlayStateWatched = false;
        console.warn("nativetv keyfilter: " + e + "; play state not followed");
    }
}

function nativeTvHdmiInFront() {
    try {
        for (var i = 1; i <= 4; i++) {
            if (global.isForegroundApp("com.webos.app.hdmi" + i) === true) return true;
        }
    } catch (e) {}
    return false;
}

// Play / Pause is pause while the player in front plays and play in any other state. With no player
// it is OK on an HDMI input, which HDMI-CEC carries to the device (an Apple TV toggles on it), and
// play elsewhere, so that it never presses what a menu has in focus. From upstream Glasshouse #2072.
function nativeTvPlayPause() {
    nativeTvWatchPlayState(); // again, where it ended
    if (nativeTvPlayState === "playing") return "pause";
    return !nativeTvPlayState && nativeTvHdmiInFront() ? "ok" : "play";
}

// Sends the media key a key is set to, by its name after "media:".
function nativeTvMedia(name) {
    if (name === "playPause") name = nativeTvPlayPause();
    if (nativeTvMediaCodes.hasOwnProperty(name)) nativeTvSendKey(nativeTvMediaCodes[name]);
}

// What a key set to "action:<name>" does, through the TV's power service. The server only
// offers these while its allowControl and allowPower switches are on.
function nativeTvAction(name) {
    var uri = name === "screenOff" ? "/power/turnOffScreen" : name === "powerOff" ? "/power/powerOff" : "";
    if (uri) lunaCall.send("com.webos.service.tvpower", uri, "{}", function () {});
}

// Opens Home once the app manager runs Native Tv Home under its id (the native
// client started by nativetv-home; a web page in earlier releases), and says
// it is starting until then. The key has been kept from LG's filters.
function nativeTvHomePressed() {
    lunaCall.send("com.webos.applicationManager", "/getAppInfo", JSON.stringify({ "id": "com.webos.app.home" }), function (payload) {
        try {
            var r = typeof payload === "string" ? JSON.parse(payload) : payload;
            if (r && r.appInfo && (r.appInfo.main === "nativetv-home" || r.appInfo.type === "web")) {
                nativeTvHomeReady = true;
                applicationManager.launch("com.webos.app.home", JSON.stringify({ "activateType": "home", "launchType": "homeKey" }));
                return;
            }
            lunaCall.send("com.webos.notification", "/createToast",
                JSON.stringify({ "sourceId": lunaCall.appId, "message": nativeTvStarting }), function () {});
        } catch (e) {
            console.warn("nativetv keyfilter: " + e);
        }
    });
}

function init() {
    try {
        genericTimer.set(90000, function () { nativeTvHoldOver = true; });
    } catch (e) {
        nativeTvHoldOver = true;
        console.warn("nativetv keyfilter: " + e + "; Home not held");
    }
    try {
        lunaCall.subscribe("com.webos.service.config", "/getConfigs",
            JSON.stringify({ "configNames": ["nativetv.remoteKeys"], "subscribe": true }), nativeTvKeysChanged, true);
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; no keys set");
    }
}

// What a key does by what it is set to. Its release does nothing.
function nativeTvAct(key, id, autoRepeat) {
    if (id.indexOf("media:") === 0) {
        var media = id.substring(6);
        if (!autoRepeat || nativeTvMediaRepeats.hasOwnProperty(media)) {
            if (!autoRepeat) console.info("nativetv keyfilter: key", key, "sends", id);
            nativeTvMedia(media);
        }
    } else if (id === "action:homeAssistant") {
        // Nothing on the TV: the daemon reads the press from the remote's own input device.
    } else if (id.indexOf("action:") === 0) {
        if (!autoRepeat) {
            console.info("nativetv keyfilter: key", key, "runs", id);
            nativeTvAction(id.substring(7));
        }
    } else if (!autoRepeat && id) {
        console.info("nativetv keyfilter: key", key, "opens", id);
        applicationManager.launch(id, "{}");
    }
}

// A hold begun, and let go. Screen off and Power off wait for the button to be let go, so its
// release does not reach a TV that has just gone dark.
function nativeTvHoldBegins(key, id) {
    if (id.indexOf("action:") !== 0) nativeTvAct(key, id, false);
}

function nativeTvHoldEnds(key, id) {
    if (id.indexOf("action:") === 0) nativeTvAct(key, id, false);
}

// A short press of a key LG still has: pressed again for LG's filters, and let through by this one.
// Should the press not arrive within 3 s, the key is kept again from its next press. A code the TV
// refuses leaves the key with LG, with no hold, until the keys are read again.
function nativeTvSendBack(key) {
    var code = nativeTvHoldCodes[key];
    if (!code) return;
    var count = ++nativeTvPassCount;
    nativeTvPassKey = String(key);
    try {
        genericTimer.set(3000, function () { if (count === nativeTvPassCount) nativeTvPassKey = null; });
        nativeTvSendKey(code, function (payload) {
            try {
                var r = typeof payload === "string" ? JSON.parse(payload) : payload;
                if (!r || r.returnValue !== false) return;
                delete nativeTvHoldCodes[key];
                if (nativeTvPassKey === String(key)) nativeTvPassKey = null;
                console.warn("nativetv keyfilter: key " + key + " refused; left to LG with no hold");
            } catch (e) {}
        });
    } catch (e) {
        nativeTvPassKey = null;
        console.warn("nativetv keyfilter: " + e + "; short press not sent back");
    }
}

// The press of a key with a hold set: nothing yet, as it may be a hold. False where it cannot be
// timed, or its short press could not be given back to LG: the key then does what it does with no hold.
function nativeTvHoldPressed(key, autoRepeat) {
    if (autoRepeat) return nativeTvHoldDown.hasOwnProperty(key);
    delete nativeTvHoldDown[key];
    if (!nativeTvKeyIds.hasOwnProperty(key) && !nativeTvHoldCodes.hasOwnProperty(key)) return false;
    var down = { id: nativeTvHoldIds[key], fired: false, timer: -1 };
    try {
        down.timer = genericTimer.set(nativeTvHoldMs, function () {
            if (nativeTvHoldDown[key] !== down) return;
            down.fired = true;
            try {
                console.info("nativetv keyfilter: key", key, "held");
                nativeTvHoldBegins(key, down.id);
            } catch (e) {
                console.warn("nativetv keyfilter: " + e + "; hold not done");
            }
        });
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; hold not timed");
        return false;
    }
    nativeTvHoldDown[key] = down;
    return true;
}

function nativeTvHoldReleased(key) {
    var down = nativeTvHoldDown[key];
    delete nativeTvHoldDown[key];
    if (down.fired) {
        nativeTvHoldEnds(key, down.id);
        return;
    }
    try { genericTimer.cancel(down.timer); } catch (e) {}
    if (nativeTvKeyIds.hasOwnProperty(key)) nativeTvAct(key, nativeTvKeyIds[key], false);
    else nativeTvSendBack(key);
}

// Whether a hold took the key. An error leaves it to what the key does with no hold.
function nativeTvHoldTook(key, pressed, autoRepeat) {
    try {
        if (nativeTvPassKey === String(key)) {
            if (!pressed) nativeTvPassKey = null;
            return false;
        }
        if (pressed ? nativeTvHeldIds.hasOwnProperty(key) : nativeTvHeldDown.hasOwnProperty(key)) {
            if (autoRepeat) return true;
            var id = pressed ? nativeTvHeldIds[key] : nativeTvHeldDown[key];
            if (pressed) {
                console.info("nativetv keyfilter: key", key, "sent for a button held");
                nativeTvHoldBegins(key, id);
                nativeTvHeldDown[key] = id;
            } else {
                delete nativeTvHeldDown[key];
                nativeTvHoldEnds(key, id);
            }
            return true;
        }
        if (!pressed) {
            if (!nativeTvHoldDown.hasOwnProperty(key)) return false;
            nativeTvHoldReleased(key);
            return true;
        }
        return nativeTvHoldIds.hasOwnProperty(key) && nativeTvHoldPressed(key, autoRepeat);
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; hold left out");
        return false;
    }
}

function handleNativeTvKeys(key, pressed, autoRepeat) {
    try {
        // LG's filters open Home on the release, so a release whose press was kept
        // here is kept too, even where Home has opened in between.
        if (key === Qt.Key_Super_L && !pressed && nativeTvHoldingHome) {
            nativeTvHoldingHome = false;
            return KeyPolicy.Accepted;
        }
        if (key === Qt.Key_Super_L && pressed && nativeTvStarting && !nativeTvHomeReady && !nativeTvHoldOver) {
            nativeTvHoldingHome = true;
            if (!autoRepeat) nativeTvHomePressed();
            return KeyPolicy.Accepted;
        }
        if (nativeTvHoldTook(key, pressed, autoRepeat)) return KeyPolicy.Accepted;
        if (!nativeTvKeyIds.hasOwnProperty(key)) return KeyPolicy.NextPolicy;
        if (pressed) nativeTvAct(key, nativeTvKeyIds[key], autoRepeat);
        return KeyPolicy.Accepted;
    } catch (e) {
        console.warn("nativetv keyfilter: " + e + "; key passed on");
        return KeyPolicy.NextPolicy;
    }
}
