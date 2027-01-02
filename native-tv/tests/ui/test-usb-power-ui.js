/**
 * test-usb-power-ui.js - USB power on the Server and Advanced tabs
 *
 * Runs renderUsbPower() and pickUsbSockets() from ui/server.js: nothing shows on a TV it
 * is not for, only the experimental switch until that is on, and each socket says why it
 * has power.
 */
var assert = require('assert');
var fs = require('fs');
var path = require('path');
var vm = require('vm');

console.log('Running test-usb-power-ui.js ...');

var src = fs.readFileSync(path.join(__dirname, '..', '..', 'web', 'ui', 'server.js'), 'utf8');
var from = src.indexOf('function renderUsbPower'), to = src.indexOf('async function toggleExpScreensaver');
var els = {}, toggles = [], sent = [];
function q(id) { return els[id] = els[id] || { id: id, contains: function () { return false; } }; }
var ctx = {
  q: q, esc: String, Array: Array, Number: Number,
  t: function (key, text) { return text; },
  updateToggle: function (id, o) { toggles.push([id, o.on, o.disabled]); },
  sendCommand: function (action, value) { sent.push([action, value]); return Promise.resolve({ ok: false }); },
  loadServerStatus: function () {}, renderServerStatus: function () {},
  document: { activeElement: null, querySelectorAll: function () { return [{ value: '2' }, { value: '3' }]; } }
};
vm.createContext(ctx);
vm.runInContext(src.slice(from, to), ctx);

ctx.renderUsbPower(null, true);
assert.ok(q('exp-usbpower-row').hidden && q('row-usbpower').hidden, 'nothing on another TV');
ctx.renderUsbPower({ allowed: false, mode: 'on', sockets: [] }, true);
assert.ok(!q('exp-usbpower-row').hidden && q('row-usbpower').hidden, 'only the experimental switch until it is on');
ctx.renderUsbPower({ allowed: true, mode: 'off', sockets: [
  { n: 1, on: true, chosen: false, inUse: true }, { n: 2, on: false, chosen: true, inUse: false }, { n: 3, on: true, chosen: true, inUse: true }
] }, false);
assert.ok(!q('row-usbpower').hidden);
assert.strictEqual(q('sel_usbpower').value, 'off');
assert.ok(q('sel_usbpower').disabled, 'read only without controls');
var labels = q('usb-sockets').innerHTML.split('</label>');
assert.ok(/USB 1: always on/.test(labels[0]) && !/ checked/.test(labels[0]));
assert.ok(/ checked.*USB 2: no power/.test(labels[1]) && / disabled/.test(labels[1]));
assert.ok(/ checked.*USB 3: in use, stays on/.test(labels[2]));
assert.deepStrictEqual(toggles, [['exp-usbpower', false, false], ['exp-usbpower', true, true]]);
ctx.pickUsbSockets();
assert.strictEqual(JSON.stringify(sent), '[["setUsbPowerSockets",[2,3]]]');
console.log('test-usb-power-ui.js passed');
