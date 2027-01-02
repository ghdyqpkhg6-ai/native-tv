/**
 * The key filter the TV loads (assets/remotekeys-filter.js), run here against stand-ins for
 * the compositor's own objects (WebOS, Qt, KeyPolicy, lunaCall, applicationManager). It shows
 * what the script does with a key press for each kind of target. It cannot show what the
 * compositor does with the calls: whether its role may make them is for a TV to answer.
 */
'use strict';
var assert = require('assert');
var fs = require('fs');
var path = require('path');
var vm = require('vm');

console.log('Running test-remote-keys-filter.js ...');

var source = fs.readFileSync(path.join(__dirname, '..', '..', 'assets', 'remotekeys-filter.js'), 'utf8');

var NETFLIX = 1001, RED = 1002, GUIDE = 1003, VOICE = 1006, MOVIES = 1007, LIST = 1008, INPUT = 1009, HOME_HUB = 1010, OTHER = 4242;

// `value` adds to nativetv.remoteKeys; `answers` are the bus's replies, by method.
function filter(keys, value, answers) {
  var sent = [], launched = [], logs = [], warnings = [], subscribed = [], front = { id: '' };
  var timers = {}, timerCount = 0;
  var context = {
    WebOS: { Key_webOS_Netflix: NETFLIX, Key_webOS_Red: RED, Key_webOS_TVGuide: GUIDE, Key_webOS_Voice: VOICE, Key_webOS_USP: MOVIES, Key_webOS_ProgramList: LIST, Key_webOS_InputSource: INPUT },
    Qt: { Key_Super_L: 1999, Key_Search: 1004, Key_Help: 1005, Key_Video: HOME_HUB },
    KeyPolicy: { Accepted: 'accepted', NextPolicy: 'next' },
    lunaCall: {
      appId: 'com.webos.starfish.keyfilters',
      send: function (service, method, payload, callback) {
        sent.push({ service: service, method: method, payload: payload });
        if (answers && answers[method] && callback) callback(JSON.stringify(answers[method]));
      },
      subscribe: function (service, method, payload, callback) { subscribed.push({ service: service, callback: callback }); }
    },
    global: { isForegroundApp: function (id) { return id === front.id; } },
    applicationManager: { launch: function (id, params) { launched.push({ id: id, params: params }); } },
    genericTimer: {
      set: function (ms, callback) { timers[++timerCount] = { ms: ms, callback: callback }; return timerCount; },
      cancel: function (id) { delete timers[id]; }
    },
    console: { info: function () { logs.push(Array.prototype.join.call(arguments, ' ')); }, warn: function () { var line = Array.prototype.join.call(arguments, ' '); logs.push(line); warnings.push(line); } },
    JSON: JSON
  };
  vm.createContext(context);
  vm.runInContext(source, context);
  var remoteKeys = { keys: keys };
  for (var field in value || {}) remoteKeys[field] = value[field];
  function configure(config) {
    context.__config = JSON.stringify({ configs: { 'nativetv.remoteKeys': config } });
    vm.runInContext('nativeTvKeysChanged(__config)', context);
  }
  configure(remoteKeys);
  // The calls made while the config was read (the boot service) are not what a key does.
  sent.length = 0;
  timers = {};
  return {
    press: function (code, pressed, repeat) {
      context.__args = [code, pressed !== false, !!repeat];
      return vm.runInContext('handleNativeTvKeys(__args[0], __args[1], __args[2])', context);
    },
    // Runs what the filter's timers of this length are set to, as time passing would.
    wait: function (ms) {
      Object.keys(timers).forEach(function (id) {
        var timer = timers[id];
        if (timer.ms !== ms) return;
        delete timers[id];
        timer.callback();
      });
    },
    timerCount: function () { return Object.keys(timers).length; },
    configure: configure, context: context, warnings: warnings,
    sent: sent, launched: launched, logs: logs, subscribed: subscribed, front: front
  };
}

var power = 'com.webos.service.tvpower';

// Screen off and Power off.
var screenOff = filter({ netflix: 'action:screenOff', red: 'action:powerOff' });
assert.strictEqual(screenOff.press(NETFLIX), 'accepted', 'the key is taken');
assert.deepStrictEqual(screenOff.sent, [{ service: power, method: '/power/turnOffScreen', payload: '{}' }]);
assert.strictEqual(screenOff.launched.length, 0, 'no app is opened for an action');
assert.ok(screenOff.logs.some(function (line) { return /runs action:screenOff/.test(line); }), 'the press is logged');
console.log('  ok - a key set to Screen off turns the screen off, through the power service');

screenOff.sent.length = 0;
assert.strictEqual(screenOff.press(RED), 'accepted');
assert.deepStrictEqual(screenOff.sent, [{ service: power, method: '/power/powerOff', payload: '{}' }]);
console.log('  ok - a key set to Power off switches the TV off');

screenOff.sent.length = 0;
assert.strictEqual(screenOff.press(NETFLIX, true, true), 'accepted', 'a held key is still taken');
assert.strictEqual(screenOff.press(NETFLIX, false), 'accepted', 'so is its release');
assert.deepStrictEqual(screenOff.sent, [], 'a held key and a release do nothing more');
console.log('  ok - an action runs on the press only, not on the repeat or the release');

// A target the script does not know.
var unknown = filter({ netflix: 'action:selfDestruct', red: 'action:' });
assert.strictEqual(unknown.press(NETFLIX), 'accepted');
assert.strictEqual(unknown.press(RED), 'accepted');
assert.deepStrictEqual(unknown.sent, [], 'an unknown action calls nothing');
assert.deepStrictEqual(unknown.launched, [], 'and is not taken for an app');
console.log('  ok - an action it does not know does nothing, and is not opened as an app');

// What was there before still works.
var before = filter({ netflix: 'org.example.app', red: 'media:play', guide: 'media:volumeUp' });
assert.strictEqual(before.press(NETFLIX), 'accepted');
assert.deepStrictEqual(before.launched, [{ id: 'org.example.app', params: '{}' }]);
before.sent.length = 0;
assert.strictEqual(before.press(RED), 'accepted');
assert.deepStrictEqual(before.sent, [{ service: 'com.webos.service.networkinput', method: '/test/sendKeyCode', payload: JSON.stringify({ keyCode: 207 }) }]);
assert.strictEqual(before.press(OTHER), 'next', 'a key that is not set goes on to LG');
console.log('  ok - an app and a media key still work, and a key that is not set is passed on');

// Home Assistant: the key does nothing on the TV; its press reaches the daemon from the remote's
// own input device. Not opened as an app, not sent anywhere, and no longer left to LG.
var homeAssistant = filter({ voice: 'action:homeAssistant', netflix: 'action:homeAssistant' });
assert.strictEqual(homeAssistant.press(VOICE), 'accepted', 'the microphone is kept from LG');
assert.strictEqual(homeAssistant.press(VOICE, true, true), 'accepted', 'so is a hold');
assert.strictEqual(homeAssistant.press(NETFLIX), 'accepted');
assert.deepStrictEqual(homeAssistant.sent, [], 'nothing is called');
assert.deepStrictEqual(homeAssistant.launched, [], 'nothing is opened');
assert.ok(!homeAssistant.logs.some(function (line) { return /runs/.test(line); }), 'no action is run');
console.log('  ok - a key set to Home Assistant does nothing on the TV and is kept from LG');

// OK is KEY_ENTER, once per press and not while held; Movies and the microphone are keys a
// target can be set on like any other.
var ok = filter({ netflix: 'media:ok', movies: 'org.example.movies' });
assert.strictEqual(ok.press(NETFLIX), 'accepted');
assert.strictEqual(ok.press(NETFLIX, true, true), 'accepted');
assert.strictEqual(ok.press(NETFLIX, false), 'accepted');
assert.deepStrictEqual(ok.sent, [{ service: 'com.webos.service.networkinput', method: '/test/sendKeyCode', payload: JSON.stringify({ keyCode: 28 }) }]);
assert.strictEqual(ok.press(MOVIES), 'accepted');
assert.deepStrictEqual(ok.launched, [{ id: 'org.example.movies', params: '{}' }]);
assert.strictEqual(filter({ voice: 'org.example.assistant' }).press(VOICE), 'accepted');
console.log('  ok - a key set to OK sends the remote\'s OK once, and Movies and the microphone can be set');

// Play / Pause follows the player in front, asked for only once a key is set to it.
var toggle = filter({ netflix: 'media:playPause' });
function toggled() {
  toggle.sent.length = 0;
  assert.strictEqual(toggle.press(NETFLIX), 'accepted');
  toggle.press(NETFLIX, true, true);
  toggle.press(NETFLIX, false);
  assert.strictEqual(toggle.sent.length, 1, 'one key for a press, its hold and its release');
  return JSON.parse(toggle.sent[0].payload).keyCode;
}
function player(state) {
  toggle.subscribed[toggle.subscribed.length - 1].callback(JSON.stringify({ returnValue: true, subscribed: true, foregroundAppInfo: state ? [{ appId: 'youtube', playState: state }] : [] }));
}
assert.strictEqual(before.subscribed.length, 0, 'the player is not followed for other keys');
assert.deepStrictEqual(toggle.subscribed.map(function (s) { return s.service; }), ['com.webos.media']);
assert.strictEqual(toggled(), 207, 'play before the player is known');
player('playing');
assert.strictEqual(toggled(), 119, 'pause while it plays');
player('paused');
assert.strictEqual(toggled(), 207, 'play while it is paused');
player('');
assert.strictEqual(toggled(), 207, 'play on a menu, never OK');
toggle.front.id = 'com.webos.app.hdmi2';
assert.strictEqual(toggled(), 28, 'OK on an HDMI input, for the device');
player('playing');
assert.strictEqual(toggle.subscribed.length, 1, 'followed once');
toggle.subscribed[0].callback(JSON.stringify({ returnValue: false }));
toggle.front.id = '';
assert.strictEqual(toggled(), 207, 'a lost subscription forgets what was playing');
assert.strictEqual(toggle.subscribed.length, 2, 'and the next press follows it again');
console.log('  ok - Play / Pause pauses a playing player, plays otherwise, and is OK on an HDMI input');

// An unset key with actions around it.
var passed = filter({ netflix: 'action:screenOff' });
assert.strictEqual(passed.press(RED), 'next');
assert.deepStrictEqual(passed.sent, []);
console.log('  ok - setting one key to an action leaves the others to LG');

// Home pressed while Native Tv Home is starting is held from LG's filters, and opens Home only once
// sam runs Native Tv Home (the native client, started by nativetv-home) under LG's Home's id.
var HOME = 1999;
var starting = { starting: 'Native Tv Home is starting' };
var ready = filter({}, starting, { '/getAppInfo': { returnValue: true, appInfo: { id: 'com.webos.app.home', type: 'native', main: 'nativetv-home' } } });
assert.strictEqual(ready.press(HOME), 'accepted');
assert.strictEqual(ready.press(HOME, false), 'accepted', 'its release is held too');
assert.deepStrictEqual(ready.launched, [{ id: 'com.webos.app.home', params: JSON.stringify({ activateType: 'home', launchType: 'homeKey' }) }]);
assert.strictEqual(ready.press(HOME), 'next', 'later presses are LG\'s');
var lgs = filter({}, starting, { '/getAppInfo': { returnValue: true, appInfo: { id: 'com.webos.app.home', type: 'native', main: 'flutter-client' } } });
assert.strictEqual(lgs.press(HOME), 'accepted');
assert.deepStrictEqual(lgs.launched, [], 'LG\'s own Home is not opened');
assert.ok(lgs.sent.some(function (call) { return call.method === '/createToast'; }), 'the starting notice is shown');
console.log('  ok - Home is held while Native Tv Home starts, and opened once sam runs it');

// ---- What holding a key does (`holds`). The timers are run by hand: 600 ms is the hold.
var HOLD = 600, PASS = 3000;
function ids(key) { return key.launched.map(function (launch) { return launch.id; }); }
function codes(key) { return key.sent.map(function (call) { return JSON.parse(call.payload).keyCode; }); }

// Both set: the press on the release, the hold while the key is still down.
var both = filter({ netflix: 'org.example.press', red: 'org.example.red' }, { holds: { netflix: 'org.example.hold' }, holdCodes: {} });
assert.strictEqual(both.press(NETFLIX), 'accepted');
assert.deepStrictEqual(ids(both), [], 'nothing as it goes down, as it may be a hold');
assert.strictEqual(both.press(NETFLIX, true, true), 'accepted');
assert.strictEqual(both.press(NETFLIX, false), 'accepted');
assert.deepStrictEqual(ids(both), ['org.example.press']);
assert.strictEqual(both.timerCount(), 0, 'its timer is cancelled');
both.press(NETFLIX);
both.wait(HOLD);
assert.deepStrictEqual(ids(both), ['org.example.press', 'org.example.hold'], 'the hold acts while the key is down');
both.press(NETFLIX, true, true);
assert.strictEqual(both.press(NETFLIX, false), 'accepted');
assert.strictEqual(both.launched.length, 2, 'once, and the press does not follow it');
both.press(RED);
assert.strictEqual(ids(both)[2], 'org.example.red', 'a key with no hold still acts as it goes down');
assert.strictEqual(both.timerCount(), 0, 'and is not timed');
assert.strictEqual(both.press(OTHER), 'next');
assert.deepStrictEqual(both.warnings, []);
console.log('  ok - with a hold set the press acts on the release, and the hold once while the key is down');

// Volume repeats beside a key with a hold.
var volume = filter({ red: 'media:volumeUp' }, { holds: { netflix: 'org.example.hold' }, holdCodes: { netflix: 9 } });
volume.press(RED); volume.press(RED, true, true); volume.press(RED, true, true); volume.press(RED, false);
assert.deepStrictEqual(codes(volume), [115, 115, 115]);
console.log('  ok - volume still repeats while its key is held');

// Only a hold set: a short press goes back to LG, once.
var back = filter({}, { holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
assert.strictEqual(back.press(GUIDE), 'accepted');
assert.strictEqual(back.press(GUIDE, false), 'accepted');
assert.deepStrictEqual(codes(back), [362], 'pressed again for LG');
assert.deepStrictEqual([back.press(GUIDE), back.press(GUIDE, false)], ['next', 'next'], 'and let through');
assert.strictEqual(back.press(GUIDE), 'accepted', 'the next press is kept again');
back.wait(HOLD);
back.press(GUIDE, false);
assert.deepStrictEqual(ids(back), ['org.example.hold']);
assert.deepStrictEqual(codes(back), [362], 'a hold sends nothing back');
back.press(GUIDE); back.press(GUIDE, false);
back.wait(PASS);
assert.strictEqual(back.press(GUIDE), 'accepted', 'a press that never came back does not leave the key with LG');
assert.deepStrictEqual(back.warnings, []);
console.log('  ok - a short press of a key LG still has is pressed again for LG and let through once');

// Screen off waits for the release.
var dark = filter({}, { holds: { red: 'action:screenOff' }, holdCodes: { red: 398 } });
dark.press(RED);
dark.wait(HOLD);
assert.deepStrictEqual(dark.sent, []);
dark.press(RED, false);
assert.deepStrictEqual(dark.sent.map(function (call) { return call.method; }), ['/power/turnOffScreen']);
console.log('  ok - a hold set to Screen off acts when the key is let go');

// A remote that sends another key for a button held (Guide as List, Input as the Home Hub key).
var timed = filter({}, { holds: { guide: 'org.example.guide', input: 'action:screenOff' }, holdCodes: { guide: 362, input: 241 } });
assert.strictEqual(timed.press(LIST), 'accepted');
assert.deepStrictEqual(ids(timed), ['org.example.guide'], 'at once: the remote timed it');
timed.press(LIST, true, true);
assert.strictEqual(timed.press(LIST, false), 'accepted');
assert.strictEqual(timed.launched.length, 1);
timed.press(HOME_HUB);
assert.deepStrictEqual(timed.sent, []);
timed.press(HOME_HUB, false);
assert.strictEqual(timed.sent.length, 1);
assert.deepStrictEqual([filter({ guide: 'org.example.app' }).press(LIST), filter({}).press(HOME_HUB)], ['next', 'next'], 'with no hold set they are LG\'s');
console.log('  ok - the key a remote sends for a button held does that button\'s hold');

// An MR21N: List pressed, Guide held.
var swapped = filter({ guide: 'org.example.press' }, { holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 }, swapped: ['guide'] });
swapped.press(LIST); swapped.press(LIST, false);
swapped.press(GUIDE); swapped.press(GUIDE, false);
assert.deepStrictEqual(ids(swapped), ['org.example.press', 'org.example.hold']);
assert.strictEqual(swapped.timerCount(), 0);
var swappedLg = filter({}, { holds: { guide: 'org.example.hold' }, swapped: ['guide'] });
assert.deepStrictEqual([swappedLg.press(LIST), swappedLg.press(LIST, false)], ['next', 'next'], 'a press left to LG is List, LG\'s');
swappedLg.press(GUIDE);
assert.deepStrictEqual(ids(swappedLg), ['org.example.hold']);
console.log('  ok - a remote that sends press and hold the other way round has them put right');

// The remote never stops working: whatever fails, the key does what it does with no hold.
var noTimer = filter({ netflix: 'org.example.press' }, { holds: { netflix: 'org.example.hold', guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
noTimer.context.genericTimer.set = function () { throw new Error('no timer'); };
assert.strictEqual(noTimer.press(NETFLIX), 'accepted');
assert.deepStrictEqual(ids(noTimer), ['org.example.press'], 'the press acts as it goes down');
assert.deepStrictEqual([noTimer.press(GUIDE), noTimer.press(GUIDE, true, true), noTimer.press(GUIDE, false)], ['next', 'next', 'next']);
var noCode = filter({}, { holds: { guide: 'org.example.hold' } });
assert.deepStrictEqual([noCode.press(GUIDE), noCode.press(GUIDE, false)], ['next', 'next'], 'a press that could not go back to LG is not kept');
var refused = filter({}, { holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
refused.context.lunaCall.send = function () { throw new Error('refused'); };
refused.press(GUIDE); refused.press(GUIDE, false);
assert.strictEqual(refused.press(GUIDE), 'accepted');
refused.context.applicationManager.launch = function () { throw new Error('refused'); };
refused.wait(HOLD);
assert.strictEqual(refused.press(GUIDE, false), 'accepted');
assert.strictEqual(refused.press(LIST), 'next', 'a hold that cannot be done is passed on');
var invalid = filter({}, { holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
invalid.context.lunaCall.send = function (service, method, payload, callback) { callback('{"returnValue":false,"errorText":"invalid key"}'); };
invalid.press(GUIDE); invalid.press(GUIDE, false);
assert.deepStrictEqual([invalid.press(GUIDE), invalid.press(GUIDE, false), invalid.press(GUIDE)], ['next', 'next', 'next'], 'a code the TV refuses leaves the key with LG');
[null, 5, 'text', { guide: 5 }, { guide: '' }, { nosuchkey: 'org.example.hold' }].forEach(function (holds) {
  var odd = filter({ red: 'org.example.red' }, { holds: holds, holdCodes: null, swapped: 3 });
  assert.strictEqual(odd.press(GUIDE), 'next', JSON.stringify(holds));
  odd.press(RED);
  assert.deepStrictEqual(ids(odd), ['org.example.red'], JSON.stringify(holds));
});
console.log('  ok - with no timer, no code, a refused call or a bad value the key goes on as with no hold');

// Changed or cleared while a key is down.
var changing = filter({}, { holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
changing.press(GUIDE);
changing.configure({ keys: {} });
assert.strictEqual(changing.press(GUIDE, false), 'accepted', 'LG does not get a release without its press');
assert.deepStrictEqual([changing.press(GUIDE), changing.press(GUIDE, false), changing.press(LIST)], ['next', 'next', 'next'], 'no holds is LG\'s own again');
changing.press(GUIDE);
changing.configure({ keys: {}, holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
assert.strictEqual(changing.press(GUIDE, false), 'next', 'a press LG had is LG\'s to the end');
console.log('  ok - a hold set or cleared while its key is down leaves no half press');

// Home is no part of it.
var homeHeld = filter({}, { home: 'com.example.home', holds: { guide: 'org.example.hold' }, holdCodes: { guide: 362 } });
homeHeld.press(HOME);
assert.deepStrictEqual(ids(homeHeld), ['com.example.home']);
assert.strictEqual(homeHeld.timerCount(), 0);
console.log('  ok - the Home key is not timed');

console.log('ALL test-remote-keys-filter.js assertions passed!\n');
