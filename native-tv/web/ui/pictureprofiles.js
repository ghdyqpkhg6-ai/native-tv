// Picture profiles, in the Picture card: LG's picture settings kept under a name and
// switched between (native-tv/src/daemon/picture_profiles.cpp).

let picProfiles = [];
let picProfilesShown = '';
let picProfilesFor = null;

function picProfileButton(kind, p, label) {
  return '<button type="button" class="pill" data-pic-' + kind + '="' + esc(p.id) + '" aria-label="' +
    esc(label + ': ' + p.called) + '">' + esc(label) + '</button>';
}

function renderPicProfiles(d) {
  const box = q('pic-profiles');
  if (!box || !d || !d.ok) return;
  // The same answer again leaves the buttons alone, so one being pressed is not replaced.
  const shown = JSON.stringify([d.profiles, d.undo, d.writable]);
  if (shown === picProfilesShown) return;
  picProfilesShown = shown;
  picProfiles = d.profiles;
  const rows = d.profiles.map(p => {
    const state = p.on ? '<span class="pill good">' + esc(t('pic.prof.on', 'In use')) + '</span>'
      : !p.fits ? '<span class="sub">' + esc(t('pic.prof.fits', 'Only for {range}', { range: p.range })) + '</span>'
      : d.writable ? picProfileButton('apply', p, t('pic.prof.use', 'Use')) : '';
    return '<div class="prot-row"><div class="prot-main"><div class="prot-title" translate="no">' + esc(p.called) +
      '</div><div class="prot-desc">' + esc(p.detail + ', ' + p.range) + '</div></div><div class="prot-status">' + state +
      (d.writable ? picProfileButton('rename', p, t('pic.prof.rename', 'Rename')) +
        picProfileButton('forget', p, t('pic.prof.delete', 'Delete')) : '') + '</div></div>';
  });
  box.innerHTML = rows.join('') + (d.writable
    ? '<div class="btns"><button type="button" id="pic-save">' + esc(t('pic.prof.save', 'Save current settings')) + '</button>' +
      (d.undo ? '<button type="button" id="pic-undo">' + esc(t('pic.prof.undo', 'Undo last change')) + '</button>' : '') + '</div>'
    : '');
  q('pic-profiles-set').hidden = !d.writable && !rows.length;
}

async function loadPicProfiles() {
  try {
    const r = await fetch(api('/api/picture-profiles'), { cache: 'no-store' });
    if (r.ok) renderPicProfiles(await r.json());
  } catch (e) { /* the page says it is offline */ }
}

// Each stats read: which profile is in use, and which can be used, follow what is on screen.
// Read again only while the card is open and the picture has changed.
function picProfilesFollow(d) {
  const card = q('disc-display');
  if (!card || !card.open || !d.picture) return;
  const now = JSON.stringify([d.app, d.picture.mode_raw, d.picture.dynamicRange_raw, d.picture.backlight, d.picture.energySaving]);
  if (now === picProfilesFor) return;
  picProfilesFor = now;
  loadPicProfiles();
}

function picProfileNamed(name) {
  return picProfiles.find(p => p.called.toLowerCase() === name.toLowerCase());
}

async function picProfileClick(e) {
  const b = e.target.closest('#pic-profiles button');
  if (!b) return;
  const p = picProfiles.find(x => x.id === (b.dataset.picApply || b.dataset.picRename || b.dataset.picForget));
  if (b.id === 'pic-undo') {
    await sendCommand('pictureUndo');
  } else if (b.id === 'pic-save') {
    const name = (prompt(t('pic.prof.name', 'Name for this profile, such as Night')) || '').trim();
    if (!name) return;
    const old = picProfileNamed(name);
    if (old && !confirm(t('pic.prof.replace', 'Replace the profile {name} with the current settings?', { name: old.called }))) return;
    await sendCommand('pictureSave', name);
  } else if (!p) {
    return;
  } else if (b.dataset.picApply) {
    await sendCommand('pictureApply', p.id);
  } else if (b.dataset.picRename) {
    const name = (prompt(t('pic.prof.newName', 'New name for {name}', { name: p.called }), p.called) || '').trim();
    if (!name || name === p.called) return;
    await sendCommand('pictureRename', { id: p.id, name });
  } else {
    if (!confirm(t('pic.prof.deleteConfirm', 'Delete the profile {name}? The picture stays as it is.', { name: p.called }))) return;
    await sendCommand('pictureForget', p.id);
  }
  await loadPicProfiles();
}

if (q('pic-profiles')) {
  q('pic-profiles').addEventListener('click', picProfileClick);
  q('disc-display').addEventListener('toggle', () => { if (q('disc-display').open) loadPicProfiles(); });
}
