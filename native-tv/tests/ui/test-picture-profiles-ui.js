/**
 * The Picture card's profiles: the list, what each button sends, and the questions asked first.
 * Runs ui/pictureprofiles.js against the shapes /api/picture-profiles sends.
 */
var assert = require('assert');
var fs = require('fs');
var path = require('path');
var vm = require('vm');

console.log('Running test-picture-profiles-ui.js ...');

var src = fs.readFileSync(path.join(__dirname, '..', '..', 'web', 'ui', 'pictureprofiles.js'), 'utf8');
var writes = 0, html = '';
var box = {
  addEventListener: function () {},
  get innerHTML() { return html; },
  set innerHTML(text) { html = text; writes++; }
};
var els = {
  'pic-profiles': box, 'pic-profiles-set': { hidden: false },
  'disc-display': { open: true, addEventListener: function () {} }
};
var sent = [], asked = [], typed = null, agreed = true, fetched = 0;
var state = { ok: true, writable: true, undo: null, profiles: [] };
var ctx = {
  q: function (id) { return els[id]; },
  t: function (key, text, vars) { return text.replace(/\{(\w+)\}/g, function (m, name) { return vars[name]; }); },
  esc: function (s) { return String(s).replace(/[&<>"']/g, function (c) { return '&#' + c.charCodeAt(0) + ';'; }); },
  api: function (p) { return p; },
  fetch: function (url) {
    assert.strictEqual(url, '/api/picture-profiles');
    fetched++;
    return Promise.resolve({ ok: true, json: function () { return Promise.resolve(JSON.parse(JSON.stringify(state))); } });
  },
  prompt: function (text) { asked.push(text); return typed; },
  confirm: function (text) { asked.push(text); return agreed; },
  sendCommand: function (action, value) { sent.push([action, value]); return Promise.resolve({ ok: true }); }
};
vm.createContext(ctx);
vm.runInContext(src, ctx);

function press(dataset, id) {
  sent = []; asked = [];
  var button = { dataset: dataset, id: id || '' };
  return ctx.picProfileClick({ target: { closest: function () { return button; } } })
    .then(function () { return JSON.parse(JSON.stringify(sent)); });
}

(async function () {
  await ctx.loadPicProfiles();
  assert.ok(/pic-save/.test(html) && !/pic-undo/.test(html), 'an empty list offers saving, and no undo');

  state.profiles = [
    { id: 'p1', called: '<b>Day', detail: 'Cinema', range: 'SDR', on: true, fits: true },
    { id: 'p2', called: 'Night', detail: 'Cinema', range: 'SDR', on: false, fits: true },
    { id: 'p3', called: 'Film', detail: 'Cinema', range: 'HDR', on: false, fits: false }
  ];
  state.undo = { called: 'Day', detail: 'Cinema' };
  await ctx.loadPicProfiles();
  assert.ok(html.indexOf('<b>') === -1, 'a name is escaped');
  assert.deepStrictEqual(html.match(/data-pic-apply="\w+"/g), ['data-pic-apply="p2"'],
    'Use is only on a profile that fits what is on screen and is not in use');
  assert.ok(/In use/.test(html) && /Only for HDR/.test(html) && /pic-undo/.test(html));
  var drawn = writes;
  await ctx.loadPicProfiles();
  assert.strictEqual(writes, drawn, 'the same answer does not replace the buttons');

  assert.deepStrictEqual(await press({ picApply: 'p2' }), [['pictureApply', 'p2']]);
  assert.deepStrictEqual(await press({}, 'pic-undo'), [['pictureUndo', null]]);
  typed = ' Evening ';
  assert.deepStrictEqual(await press({}, 'pic-save'), [['pictureSave', 'Evening']]);
  typed = 'NIGHT'; agreed = false;
  assert.deepStrictEqual(await press({}, 'pic-save'), [], 'replacing a profile is asked first');
  assert.strictEqual(asked[1], 'Replace the profile Night with the current settings?');
  assert.deepStrictEqual(await press({ picForget: 'p2' }), [], 'so is deleting one');
  agreed = true;
  assert.deepStrictEqual(await press({ picForget: 'p2' }), [['pictureForget', 'p2']]);
  assert.deepStrictEqual(await press({ picRename: 'p1' }), [['pictureRename', { id: 'p1', name: 'NIGHT' }]]);
  typed = null;
  assert.deepStrictEqual(await press({ picRename: 'p1' }), [], 'a cancelled name sends nothing');
  assert.deepStrictEqual(await press({}, 'pic-save'), []);

  // A stats read asks again only when the picture changed, and only while the card is open.
  fetched = 0;
  var stats = { app: 'hdmi1', picture: { mode_raw: 'cinema', dynamicRange_raw: 'sdr', backlight: 50 } };
  ctx.picProfilesFollow(stats);
  ctx.picProfilesFollow(stats);
  assert.strictEqual(fetched, 1);
  stats.picture.dynamicRange_raw = 'hdr';
  els['disc-display'].open = false;
  ctx.picProfilesFollow(stats);
  assert.strictEqual(fetched, 1);
  els['disc-display'].open = true;
  ctx.picProfilesFollow(stats);
  assert.strictEqual(fetched, 2);

  state.writable = false;
  await ctx.loadPicProfiles();
  assert.ok(!/<button/.test(html) && /Night/.test(html), 'with controls off the list has no buttons');
  state.profiles = [];
  await ctx.loadPicProfiles();
  assert.ok(els['pic-profiles-set'].hidden, 'and an empty one is not shown');
  console.log('  picture profiles: all passed');
})().catch(function (e) { console.error(e); process.exit(1); });
