const $ = id => document.getElementById(id);
const lire = (k, d) => { try { return JSON.parse(localStorage.getItem('myvoice.' + k)) ?? d; } catch { return d; } };
const garder = (k, v) => { try { localStorage.setItem('myvoice.' + k, JSON.stringify(v)); } catch {} };
const CURSEURS = [
  ['config', 'Effet config', 0, 100, 5, '%'], ['hauteur', 'Hauteur de la voix', -12, 12, .5, 'demi-tons'],
  ['basses', 'Basses', -12, 12, .5, 'dB'], ['volume', 'Volume', -20, 20, .5, 'dB'], ['bruit', 'Coupe-bruit', -60, -20, 1, 'dB']];
const ICONES = {
  config: '<path stroke-width="3.6" d="M3 4v17M9 7v14M15 18v3M21 17v4M27 12v9" transform="scale(.93 1)"/>',
  onde: '<path d="M2 12C6-2 10-2 14 12s8 14 12 0"/>',
  demon: '<path d="M6 9C3 7 3 4 4 2c1 3 3 4 5 4M22 9c3-2 3-5 2-7-1 3-3 4-5 4"/><circle cx="14" cy="13" r="9"/><path d="M11 11h.01M17 11h.01M10 16c2 2.5 6 2.5 8 0"/>',
  clean: '<path fill="currentColor" stroke="none" d="M12 2l2.6 8.4L23 13l-8.4 2.6L12 24l-2.6-8.4L1 13l8.4-2.6zM23 0l1.2 3.8L28 5l-3.800 1.200L23 10l-1.200-3.800L18 5l3.800-1.200z"/>',
  robot: '<rect x="4" y="7" width="20" height="15" rx="4"/><path d="M10 13h.01M18 13h.01M11 18h6M14 7V3"/>',
  perso: '<circle cx="14" cy="8" r="5"/><path d="M4 23c1-6 5-8 10-8s9 2 10 8"/>' };

let officielles = [], persos = lire('voix', []), choix = lire('choix', 'config-grave');
let modifs = lire('modifs', {}), bruit = lire('bruit', -50), actif = lire('actif', true);
let ctx, noeud, flux, audioRetour, niveau = 0, lisse = 0, lueur = 0, enCours = false;

// ---------- voix
const toutes = () => [...officielles, ...persos];
const base = () => toutes().find(v => v.id === choix) ?? toutes()[0];
const courante = () => ({ ...base(), ...modifs[choix] });
const borne = (v, a, b) => Math.min(b, Math.max(a, Number(v) || 0));
const propre = v => ({ nom: String(v.nom ?? '').trim().slice(0, 24) || 'Ma voix', icone: 'perso', hauteur: borne(v.hauteur, -12, 12), config: borne(v.config, 0, 100), basses: borne(v.basses, -12, 12), volume: borne(v.volume, -20, 20), robot: !!v.robot, clean: borne(v.clean, 0, 100) });
const envoyer = () => noeud?.port.postMessage({ ...courante(), bruit, actif });

function afficher() {
  $('voix').replaceChildren(...toutes().map(v => {
    const b = document.createElement('button');
    b.className = 'carte'; b.innerHTML = `<svg viewBox="0 0 28 24" aria-hidden="true">${ICONES[v.icone] ?? ICONES.perso}</svg>`;
    b.append(v.nom + (modifs[v.id] ? ' *' : '')); b.setAttribute('aria-pressed', actif && v.id === choix);
    b.onclick = () => { choix = v.id; actif = true; changer(); $('voix').querySelector('[aria-pressed=true]')?.focus(); };
    return b;
  }));
  $('brute').setAttribute('aria-pressed', !actif);
  const c = { ...courante(), bruit };
  for (const [cle, , , , , unite] of CURSEURS) {
    const i = $('c-' + cle); i.value = c[cle];
    $('o-' + cle).textContent = cle === 'bruit' && c.bruit <= -60 ? 'désactivé' : `${['hauteur', 'basses', 'volume'].includes(cle) && c[cle] > 0 ? '+' : ''}${String(c[cle]).replace('.', ',')} ${unite}`;
  }
  $('supprimer').hidden = !persos.some(v => v.id === choix); $('remettre').hidden = !modifs[choix];
  textes();
}
function changer() { garder('choix', choix); garder('modifs', modifs); garder('voix', persos); garder('bruit', bruit); garder('actif', actif); envoyer(); afficher(); }

for (const [cle, nom, min, max, pas] of CURSEURS) {
  const d = document.createElement('div'); d.className = 'curseur';
  d.innerHTML = `<label for="c-${cle}">${nom}</label><output id="o-${cle}"></output><input id="c-${cle}" type="range" min="${min}" max="${max}" step="${pas}">`;
  $('curseurs').append(d);
  $('c-' + cle).oninput = e => {
    const v = +e.target.value; actif = true;
    if (cle === 'bruit') bruit = v; else modifs[choix] = { ...modifs[choix], [cle]: v };
    changer();
  };
}
$('brute').onclick = () => { actif = false; changer(); };
$('remettre').onclick = () => { delete modifs[choix]; changer(); };

function demander(titre, texte, ok, nom) {
  $('b-titre').textContent = titre; $('b-texte').textContent = texte; $('b-ok').textContent = ok;
  $('b-nom').hidden = nom === undefined; $('b-nom').value = nom ?? '';
  const d = $('boite'); d.returnValue = ''; d.showModal(); if (nom !== undefined) $('b-nom').select();
  return new Promise(r => d.onclose = () => r(d.returnValue === 'oui' ? $('b-nom').value.trim() || nom || true : null));
}
$('b-nom').onkeydown = e => { if (e.key === 'Enter') { e.preventDefault(); $('boite').close('oui'); } };
function ajouter(v) { const id = 'p' + Date.now().toString(36); persos.push({ ...propre(v), id }); choix = id; actif = true; changer(); }
$('nouvelle').onclick = async () => {
  const c = courante(), nom = await demander('Nouvelle voix', 'Elle sera gardée dans ce navigateur.', 'Enregistrer', 'Ma voix');
  if (nom) { delete modifs[choix]; ajouter({ ...c, nom }); }
};
$('supprimer').onclick = async () => {
  if (!await demander(`Supprimer « ${base().nom} » ?`, 'Tu ne pourras pas la récupérer, sauf si tu as gardé son lien.', 'Supprimer')) return;
  persos = persos.filter(v => v.id !== choix); delete modifs[choix]; choix = officielles[0].id; changer();
};
$('partager').onclick = async () => {
  const { nom, hauteur, config, basses, volume, robot, clean } = courante();
  const lien = location.origin + location.pathname + '#voix=' + encodeURIComponent(JSON.stringify({ nom, hauteur, config, basses, volume, robot, clean }));
  try { await navigator.clipboard.writeText(lien); $('partager').textContent = 'Lien copié'; setTimeout(() => $('partager').textContent = 'Copier le lien de cette voix', 2000); }
  catch { demander('Lien de la voix', lien, 'Fermer'); }
};
async function recevoir() {
  if (!location.hash.startsWith('#voix=')) return;
  let v; try { v = propre(JSON.parse(decodeURIComponent(location.hash.slice(6)))); } catch {}
  history.replaceState(null, '', location.pathname);
  if (!v) return demander('Lien illisible', 'Demande à ton pote de te le renvoyer.', 'Fermer');
  const nom = await demander('On t\'a envoyé une voix', 'Tu veux l\'ajouter aux tiennes ?', 'Ajouter', v.nom); if (nom) ajouter({ ...v, nom });
}
addEventListener('hashchange', recevoir);

// ---------- appareils
const estCable = n => /vb-audio|voicemeeter|cable (in|out)put/i.test(n);
let cables = false;
async function appareils() {
  const l = (await navigator.mediaDevices.enumerateDevices()).filter(d => d.label && d.deviceId !== 'communications' && d.deviceId !== 'default');
  const remplir = (id, genre, defaut) => {
    const s = $(id), v = l.filter(d => d.kind === genre), voulu = lire('app.' + id), avant = s.value;
    s.replaceChildren(...v.map(d => new Option(d.label.replace(/ \([0-9a-f]{4}:[0-9a-f]{4}\)$/i, ''), d.deviceId)));
    if (!v.length) s.append(new Option('Clique sur le bouton pour les voir', ''));
    const pris = v.find(d => d.deviceId === avant) ?? v.find(d => d.label === voulu) ?? defaut(v); if (pris) s.value = pris.deviceId;
  };
  const vrai = v => v.find(d => !estCable(d.label) && !/virtual/i.test(d.label)) ?? v.find(d => !estCable(d.label)) ?? v[0];
  remplir('micro', 'audioinput', vrai); remplir('casque', 'audiooutput', vrai);
  const cable = v => v.find(d => /cable input/i.test(d.label)) ?? v.find(d => /voicemeeter/i.test(d.label));
  remplir('sortie', 'audiooutput', v => cable(v) ?? vrai(v));
  // un câble installé depuis la dernière fois est pris tout seul
  const outs = l.filter(d => d.kind === 'audiooutput'), pris = outs.find(d => d.deviceId === $('sortie').value), c = cable(outs);
  if (c && pris && !estCable(pris.label)) $('sortie').value = c.deviceId;
  cables = estCable($('sortie').selectedOptions[0]?.text ?? '');
}
for (const id of ['micro', 'sortie', 'casque']) $(id).onchange = async () => { garder('app.' + id, $(id).selectedOptions[0]?.text); cables = estCable($('sortie').selectedOptions[0]?.text ?? ''); textes(); if (ctx) await demarrer(); };
navigator.mediaDevices?.addEventListener('devicechange', appareils);

// ---------- marche / arrêt
let probleme = '';
function textes() {
  const on = !!ctx; $('marche').setAttribute('aria-pressed', on);
  $('titre').textContent = !on ? 'Prêt à parler' : actif ? 'Ta voix est transformée' : 'Ta vraie voix, sans effet';
  const s = $('sortie').selectedOptions[0]?.text ?? '';
  $('etat').textContent = probleme || (!on ? 'Appuie sur le bouton, puis parle.' : !cables ? 'Tu t\'entends dans ton casque. Pour Discord, il faut VB-CABLE (voir « Sorties audio »).'
    : /voicemeeter/i.test(s) ? 'Active B1 dans VoiceMeeter, puis choisis « VoiceMeeter Output » dans Discord.' : 'Dans Discord ou ton jeu, choisis le micro « CABLE Output ».');
}
async function arreter() {
  flux?.getTracks().forEach(t => { t.onended = null; t.stop(); }); audioRetour?.pause(); const c = ctx; ctx = noeud = flux = audioRetour = null; niveau = 0; await c?.close(); textes();
}
const ouvrirMicro = id => navigator.mediaDevices.getUserMedia({ audio: { deviceId: id ? { exact: id } : undefined, echoCancellation: false, noiseSuppression: false, autoGainControl: false, channelCount: 1 } });
async function demarrer() {
  if (enCours) return; enCours = true; probleme = '';
  try {
    if (ctx) await arreter();
    let f = await ouvrirMicro($('micro').value);
    if (!$('micro').value || !$('sortie').value) {           // les noms n'arrivent qu'après l'autorisation
      await appareils(); f.getTracks().forEach(t => t.stop()); f = await ouvrirMicro($('micro').value);
    }
    flux = f; flux.getTracks()[0].onended = async () => { await arreter(); probleme = 'Le micro a été débranché. Rebranche-le, puis relance.'; textes(); };
    const c = new AudioContext({ sampleRate: 48000, latencyHint: 'interactive' }); ctx = c;
    if (c.setSinkId && $('sortie').value) await c.setSinkId($('sortie').value);
    else if (cables) throw new Error('sortie');
    const [wasm] = await Promise.all([fetch('moteur.wasm').then(r => r.arrayBuffer()), c.audioWorklet.addModule('worklet.js')]);
    noeud = new AudioWorkletNode(c, 'mavoix', { outputChannelCount: [2], processorOptions: { wasm, reglages: { ...courante(), bruit, actif } } });
    noeud.port.onmessage = m => niveau = m.data;
    c.createMediaStreamSource(flux).connect(noeud).connect(c.destination);
    if ($('retour').checked && cables) {
      const d = c.createMediaStreamDestination(); noeud.connect(d); audioRetour = new Audio(); audioRetour.srcObject = d.stream;
      if ($('casque').value) await audioRetour.setSinkId($('casque').value); await audioRetour.play();
    }
    await c.resume();
  } catch (e) {
    await arreter();
    probleme = e.name === 'NotAllowedError' ? 'Le micro est bloqué. Autorise-le avec l\'icône à gauche de l\'adresse, puis réessaie.'
      : e.name === 'NotFoundError' ? 'Aucun micro trouvé. Branche-le, puis réessaie.'
      : e.name === 'NotReadableError' ? 'Le micro est pris par une autre appli. Ferme-la, puis réessaie.'
      : e.message === 'sortie' ? 'Ce navigateur ne sait pas envoyer la voix vers VB-CABLE. Utilise Chrome ou Edge.' : 'Ça n\'a pas démarré (' + e.message + ').';
  }
  enCours = false; textes();
}
$('marche').onclick = () => ctx ? arreter() : demarrer();
$('retour').onchange = () => { if (ctx) demarrer(); };

// ---------- thème et décor
const calme = matchMedia('(prefers-reduced-motion:reduce)');
function theme(t) { document.documentElement.dataset.theme = t; garder('theme', t); for (const b of document.querySelectorAll('.themes button')) b.setAttribute('aria-pressed', b.dataset.t === t); document.querySelector('meta[name=theme-color]').content = getComputedStyle(document.documentElement).getPropertyValue('--haut').trim(); }
for (const b of document.querySelectorAll('.themes button')) b.onclick = () => theme(b.dataset.t);
const cv = $('decor'), g = cv.getContext('2d'), neige = Array.from({ length: 70 }, () => ({ x: Math.random(), y: Math.random(), r: .8 + Math.random() * 1.4, v: .02 + Math.random() * .035, p: Math.random() * 6 }));
let avant = 0;
function dessiner(ms) {
  requestAnimationFrame(dessiner);
  const dt = Math.min(.1, (ms - avant) / 1000); avant = ms; const T = calme.matches ? 0 : ms / 1000, noel = document.documentElement.dataset.theme === 'noel';
  const e = devicePixelRatio || 1, L = innerWidth, H = innerHeight; if (cv.width !== Math.round(L * e) || cv.height !== Math.round(H * e)) { cv.width = L * e; cv.height = H * e; }
  g.setTransform(e, 0, 0, e, 0, 0); g.clearRect(0, 0, L, H);
  const n = Math.min(1, niveau * 2.6); lisse += (n - lisse) * Math.min(1, dt * (n > lisse ? 24 : 9)); lueur += ((ctx ? 1 : 0) - lueur) * Math.min(1, dt * 8);
  const css = getComputedStyle(document.documentElement), l = css.getPropertyValue('--lueur'), halo = (x, y, r, c, a) => { const d = g.createRadialGradient(x, y, 0, x, y, r); d.addColorStop(0, `rgba(${c},${a})`); d.addColorStop(.5, `rgba(${c},${a * .35})`); d.addColorStop(1, `rgba(${c},0)`); g.fillStyle = d; g.fillRect(x - r, y - r, 2 * r, 2 * r); };
  if (noel) {
    g.fillStyle = 'rgba(255,255,255,.5)';
    for (const f of neige) { if (!calme.matches) { f.y += f.v * dt; if (f.y > 1.02) { f.y = -.02; f.x = Math.random(); } } g.beginPath(); g.arc(f.x * L + 6 * Math.sin(f.p + f.y * 12), f.y * H, f.r, 0, 7); g.fill(); }
    const C = ['255,77,94', '255,200,87', '111,211,255', '255,243,214'], y0 = 54 - scrollY, pas = 120, d0 = (L / 2) % pas - pas;
    for (let s = 0, k = 0; d0 + s * pas < L; s++) {
      const x0 = d0 + s * pas, yy = t => y0 + 72 * t * (1 - t); g.beginPath(); for (let i = 0; i <= 12; i++) g.lineTo(x0 + pas * i / 12, yy(i / 12)); g.strokeStyle = '#06170F'; g.lineWidth = 1.6; g.stroke();
      for (let i = 0; i < 4; i++, k++) { const t = (i + .5) / 4, x = x0 + pas * t, y = yy(t) + 7, a = calme.matches ? .9 : .62 + .38 * Math.sin(T * 1.9 + k * 2.1), c = C[k % 4]; halo(x, y, 18, c, .6 * a); g.fillStyle = '#06170F'; g.fillRect(x - 2, y - 7, 4, 4); g.fillStyle = `rgba(${c},${.4 + .6 * a})`; g.beginPath(); g.ellipse(x, y, 4, 5.5, 0, 0, 7); g.fill(); }
    }
  }
  const b = $('marche').getBoundingClientRect(), x = b.x + b.width / 2, y = b.y + b.height / 2;
  halo(x, y, 120 + 40 * lisse, l, .06 + lueur * (.4 + .4 * lisse));
  g.lineCap = 'round'; g.lineWidth = 2.6; g.strokeStyle = `rgba(${l},${.25 + lueur * .7})`;
  for (let i = 0; i < 60; i++) { const a = i * Math.PI / 30, o = .5 + .5 * Math.sin(i * 1.7 + T * 7) * Math.cos(i * .63 - T * 4.3), k = 1 + lueur * lisse * 18 * (.25 + .75 * o); g.beginPath(); g.moveTo(x + Math.cos(a) * 70, y + Math.sin(a) * 70); g.lineTo(x + Math.cos(a) * (70 + k), y + Math.sin(a) * (70 + k)); g.stroke(); }
}

// ---------- installation et départ
let invite; addEventListener('beforeinstallprompt', e => { e.preventDefault(); invite = e; $('installer').hidden = false; });
$('installer').onclick = async () => { await invite?.prompt(); $('installer').hidden = true; };
if ('serviceWorker' in navigator) navigator.serviceWorker.register('sw.js', { updateViaCache: 'none' }).then(r => r.update()).catch(() => {});
theme(lire('theme', 'noel')); requestAnimationFrame(dessiner);
try { officielles = await fetch('voix.json', { cache: 'no-cache' }).then(r => r.json()); } catch { probleme = 'Les voix n\'ont pas chargé. Recharge la page.'; }
if (officielles.length) { if (!toutes().some(v => v.id === choix)) choix = officielles[0].id; afficher(); }
if (navigator.mediaDevices) await appareils(); else probleme = 'Ce navigateur ne donne pas accès au micro. Utilise Chrome ou Edge.';
textes(); recevoir();

// ---------- mises à jour en direct : toutes les minutes, sans couper la voix
const FICHIERS = ['voix.json', 'style.css', 'index.html', 'app.js', 'worklet.js'];
const contenu = () => Promise.all(FICHIERS.map(f => fetch(f + '?t=' + Date.now(), { cache: 'no-store' }).then(r => { if (!r.ok) throw 0; return r.text(); })));
let version = await contenu().catch(() => null);
async function verifier() {
  const n = await contenu().catch(() => null); if (!n) return;
  if (!version) { version = n; return; }
  const change = i => n[i] !== version[i];
  if (change(0)) try { officielles = JSON.parse(n[0]); if (!toutes().some(v => v.id === choix)) choix = officielles[0].id; envoyer(); afficher(); } catch {}
  if (change(1)) { const l = document.querySelector('link[rel=stylesheet]'), s = l.cloneNode(); s.href = 'style.css?t=' + Date.now(); s.onload = () => l.remove(); l.after(s); }
  if (change(2) || change(3) || change(4)) { if (!ctx && !$('boite').open) return location.reload(); if ($('maj')) $('maj').hidden = false; }
  version = n;
}
$('maj')?.addEventListener('click', () => location.reload());
setInterval(verifier, 60000); document.addEventListener('visibilitychange', () => { if (!document.hidden) verifier(); });
