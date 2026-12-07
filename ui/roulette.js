// RouletteBM — the sheet's page, taken from Roulette 47's.
//
// The mod pushes the whole state through roulette.receive(state); the page only keeps what the
// animation needs. It sends intents back (draw, accept, refuse, reroll, close, setting) and the
// mod decides: the mod draws, opens the game's menus and follows the mission.
//
// state.status:
//   none      no contract: the home, "Draw a contract";
//   proposed  drawn, to accept or refuse;
//   accepted  accepted, its mission not started yet;
//   live, done, failed: its mission is being played.
'use strict';

const roulette = (() => {
  const $ = (id) => document.getElementById(id);

  const FAMILY_ICONS = {
    accidents: 'i-Accidents', poisons: 'i-Poisons', firearms: 'i-Armes', explosives: 'i-Explosifs', melee: 'i-Corps',
  };

  const METHOD_ICONS = {
    fiber_wire: 'i-Corps', silverballer: 'i-viseur', pistol: 'i-viseur', smg: 'i-Armes', shotgun: 'i-Armes',
    assault_rifle: 'i-Armes', sniper: 'i-viseur', melee: 'i-lame', poison: 'i-Poisons', accident: 'i-Accidents',
    explosive: 'i-Explosifs',
  };

  const COMPLICATION_ICONS = {
    silent_assassin: 'i-sa', only_targets: 'i-victime', no_bodies: 'i-corps', never_spotted: 'i-oeil', no_witnesses: 'i-temoin',
    no_pacifications: 'i-ko', no_disguise_change: 'i-costume', kill_order: 'i-ordre',
  };

  // ---------------------------------------------------------------- Language

  let language = 'en';
  const t = (key) => (TEXTS[language] && TEXTS[language][key]) || TEXTS.en[key] || key;

  function applyLanguage(code) {
    language = TEXTS[code] ? code : 'en';
    document.documentElement.lang = language;
    document.querySelectorAll('[data-t]').forEach((n) => { n.textContent = t(n.dataset.t); });
    document.querySelectorAll('[data-t-html]').forEach((n) => { n.innerHTML = t(n.dataset.tHtml); });
    document.querySelectorAll('[data-t-title]').forEach((n) => { n.title = t(n.dataset.tTitle); });
    document.querySelectorAll('[data-t-aria]').forEach((n) => { n.setAttribute('aria-label', t(n.dataset.tAria)); });
    document.querySelectorAll('[data-t-placeholder]').forEach((n) => { n.placeholder = t(n.dataset.tPlaceholder); });
  }

  let state = null;
  let localHandler = null; // the mockup, outside the game
  let openBefore = false;
  let lastDraw = null;
  let lastStatuses = '';
  let timers = [];
  let mosaicShown = '';
  let languageApplied = false;

  // ---------------------------------------------------------------- Bridge

  const inGame = !!window.ROULETTE_IN_GAME;
  if (inGame) document.documentElement.classList.add('in-game');

  // The sheet at the screen's size: 1 under 1500 × 980, up to 1.7.
  function fitSize() {
    const z = Math.max(1, Math.min(1.7, window.innerWidth / 1500, window.innerHeight / 980));
    document.documentElement.style.setProperty('--zoom', z.toFixed(3));
  }
  fitSize();
  window.addEventListener('resize', fitSize);

  // ---------------------------------------------------------------- Sounds
  //
  // Made on the fly (Web Audio): no file. They go through the sheet's browser, without touching
  // the game's sound.
  const sound = (() => {
    let ctx = null;
    let noise = null;

    function context() {
      if (!state || !state.settings || state.settings.sounds === false) return null;
      if (!ctx) {
        try { ctx = new AudioContext(); } catch (e) { return null; }
        noise = ctx.createBuffer(1, ctx.sampleRate, ctx.sampleRate);
        const d = noise.getChannelData(0);
        for (let i = 0; i < d.length; i++) d[i] = Math.random() * 2 - 1;
      }
      if (ctx.state === 'suspended') ctx.resume();
      return ctx;
    }

    function envelope(c, gain, attack, duration) {
      const g = c.createGain();
      const now = c.currentTime;
      g.gain.setValueAtTime(0.0001, now);
      g.gain.exponentialRampToValueAtTime(gain, now + attack);
      g.gain.exponentialRampToValueAtTime(0.0001, now + duration);
      g.connect(c.destination);
      return g;
    }

    function tone(frequency, duration, gain, type, glide) {
      const c = context();
      if (!c) return;
      const o = c.createOscillator();
      o.type = type || 'sine';
      o.frequency.setValueAtTime(frequency, c.currentTime);
      if (glide) o.frequency.exponentialRampToValueAtTime(glide, c.currentTime + duration);
      o.connect(envelope(c, gain, 0.004, duration));
      o.start();
      o.stop(c.currentTime + duration + 0.02);
    }

    function breath(duration, gain, from, to) {
      const c = context();
      if (!c) return;
      const s = c.createBufferSource();
      s.buffer = noise;
      const f = c.createBiquadFilter();
      f.type = 'bandpass';
      f.Q.value = 1.2;
      f.frequency.setValueAtTime(from, c.currentTime);
      f.frequency.exponentialRampToValueAtTime(to, c.currentTime + duration);
      s.connect(f);
      f.connect(envelope(c, gain, duration * 0.3, duration));
      s.start();
      s.stop(c.currentTime + duration + 0.02);
    }

    return {
      tick: () => tone(2400 + Math.random() * 600, 0.03, 0.035, 'triangle'),       // the wheel's click
      drop: () => { tone(180, 0.18, 0.12, 'sine', 70); breath(0.08, 0.05, 3000, 1200); }, // a value falls
      pass: () => breath(0.32, 0.06, 600, 4000),                                   // a card comes in
      impact: () => { tone(110, 0.5, 0.22, 'sine', 45); breath(0.25, 0.07, 1800, 300); }, // the mission drawn
      stamp: () => { tone(90, 0.35, 0.25, 'sine', 40); breath(0.12, 0.1, 2500, 600); setTimeout(() => tone(660, 0.4, 0.05, 'triangle'), 90); },
      refuse: () => tone(220, 0.3, 0.07, 'triangle', 110),
      click: () => tone(1500, 0.04, 0.03, 'square'),
      opening: () => breath(0.4, 0.05, 300, 2500),
    };
  })();

  function send(message) {
    if (inGame) window.chrome.webview.postMessage(message);
    else if (localHandler) localHandler(message);
  }

  if (inGame) window.chrome.webview.addEventListener('message', (e) => receive(e.data));

  // ---------------------------------------------------------------- Tools

  function el(tag, className, text) {
    const n = document.createElement(tag);
    if (className) n.className = className;
    if (text !== undefined) n.textContent = text;
    return n;
  }

  function icon(id) {
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    svg.setAttribute('viewBox', '0 0 24 24');
    const use = document.createElementNS('http://www.w3.org/2000/svg', 'use');
    use.setAttribute('href', '#' + id);
    svg.append(use);
    return svg;
  }

  function later(fn, delay) {
    timers.push(setTimeout(fn, delay));
  }

  function cancelAnimations() {
    timers.forEach(clearTimeout);
    timers.forEach(clearInterval);
    timers = [];
  }

  const atRandom = (list) => list[Math.floor(Math.random() * list.length)];
  const missionCount = () => (state.missions || []).length;

  // ---------------------------------------------------------------- Home

  // The modes: what the draw will ask for, one line per subject.
  const MODES = [
    { key: 'assassin', byDefault: true, lines: [['i-costume', 1], ['i-Armes', 2], ['i-oeil', 3], ['i-reglages', 4]] },
    { key: 'purist', lines: [['i-costume', 1], ['i-Poisons', 2], ['i-sa', 3], ['i-ko', 4]] },
    { key: 'freestyle', lines: [['i-de', 1], ['i-Armes', 2], ['i-reglages', 3]] },
  ];
  const modeName = (key) => t('mode_' + ((MODES.find((m) => m.key === key) || MODES[0]).key));

  function renderModes() {
    const zone = $('modes');
    const active = (state.settings && state.settings.mode) || 'assassin';
    zone.replaceChildren();
    MODES.forEach((m) => {
      const b = el('button', 'mode' + (m.key === active ? ' active' : ''));
      b.setAttribute('role', 'radio');
      b.setAttribute('aria-checked', m.key === active ? 'true' : 'false');
      const head = el('div', 'mode__head');
      head.append(el('span', 'mode__name', t('mode_' + m.key)));
      if (m.byDefault) head.append(el('span', 'mode__default', t('by_default')));
      const history = state.history;
      if (m.key === 'purist' && history && (history.streak || history.best))
        head.append(el('span', 'mode__streak', t('streak') + history.streak));
      const lines = el('ul', 'mode__lines');
      m.lines.forEach(([iconId, n]) => {
        const li = el('li', 'mode__line');
        li.append(icon(iconId), el('span', '', t('mode_' + m.key + '_' + n)));
        lines.append(li);
      });
      b.append(head, el('span', 'mode__tagline', t('mode_' + m.key + '_tagline')), lines);
      b.onclick = () => {
        if (m.key === active) return;
        sound.click();
        send({ action: 'setting', key: 'mode', value: m.key });
      };
      zone.append(b);
    });
  }

  // The last contracts played, the latest first: mission, mode, how it ended, why.
  function renderHistory() {
    const h = state.history || { entries: [] };
    $('history').hidden = !h.entries.length;
    const list = $('history-list');
    list.replaceChildren();
    h.entries.forEach((e) => {
      const li = el('li', 'history__entry history__entry--' + e.result);
      const when = new Date(e.date.replace(' ', 'T'));
      const date = isNaN(when) ? e.date : when.toLocaleDateString(language, { day: '2-digit', month: '2-digit', year: 'numeric' });
      li.append(el('span', 'history__number', String(e.number).padStart(2, '0')),
        el('span', 'history__mission', e.mission),
        el('span', 'history__mode', modeName(e.mode)),
        el('span', 'history__result', t('result_' + e.result)),
        el('span', 'history__date', date));
      if (e.reason) li.title = e.reason;
      list.append(li);
    });
    $('history-best').textContent = h.best ? t('best_streak').replace('%s', h.best) : '';
  }

  // A new version published on GitHub (src/Update.cpp): announced, then installed in one click;
  // it serves the next time the game starts.
  function renderUpdate() {
    const u = state.update || {};
    const zone = $('update');
    zone.hidden = !['available', 'downloading', 'installed', 'error'].includes(u.state);
    if (zone.hidden) return;
    zone.className = 'update update--' + u.state;
    const v = u.version || '';
    $('update-text').textContent = u.state === 'available' ? t('update_available').replace('%s', v)
      : u.state === 'downloading' ? t('update_downloading').replace('%s', v)
      : u.state === 'installed' ? t('update_installed').replace('%s', v)
      : t('update_failed').replace('%s', t('update_error_' + (u.error || 'network')));
    $('btn-update').hidden = !(u.state === 'available' || u.state === 'error');
    $('btn-update-page').hidden = u.state === 'downloading';
  }

  function renderHome() {
    const text = $('home-text');
    const b = $('btn-draw');
    b.hidden = false;
    b.disabled = !state.drawable;
    $('modes').hidden = false;
    renderModes();
    text.textContent = !state.drawable ? t('home_nothing')
      : state.inMission ? t('home_in_mission').replace('%s', (state.current && state.current.title) || '')
      : t('home_drawable');
    renderHistory();
    renderUpdate();

    // The missions, once: a view of each, taken in the game, with its number and title.
    const key = (state.missions || []).map((m) => m.id + m.title + (m.image || '')).join('|');
    if (key === mosaicShown) return;
    mosaicShown = key;
    const zone = $('mosaic');
    zone.replaceChildren();
    const missions = state.missions || [];
    for (let i = 0; i < 36 && missions.length; i++) {
      const m = missions[(i * 5) % missions.length];
      const c = el('div', m.image ? 'text text--image' : 'text');
      if (m.image) c.style.backgroundImage = `linear-gradient(180deg, rgba(9,9,11,0) 40%, rgba(9,9,11,.85) 100%), url("${m.image}")`;
      c.append(el('b', '', String(m.number).padStart(2, '0')), el('span', '', m.title));
      zone.append(c);
    }
  }

  // ---------------------------------------------------------------- Tiles

  function tile(title) {
    const n = el('div', 'tile');
    const text = el('div', 'tile__text');
    text.append(el('span', 'tile__title', title), el('span', 'tile__value'), el('span', 'tile__family'));
    n.append(el('div', 'tile__visual'), text);
    return n;
  }

  function fillMethod(n, method) {
    const visual = n.querySelector('.tile__visual');
    const iconId = !method ? 'i-choix' : METHOD_ICONS[method.key] || FAMILY_ICONS[method.familyKey] || 'i-choix';
    const photo = method && method.photo;
    n.classList.toggle('tile--image', !!photo);
    visual.style.backgroundImage = photo ? `url("${photo}")` : '';
    visual.replaceChildren(...(photo ? [] : [icon(iconId)]));
    n.querySelector('.tile__value').textContent = method ? method.label : t('any_way');
    n.querySelector('.tile__family').textContent = method ? method.family : '';
  }

  function fillDisguise(n, disguise) {
    const visual = n.querySelector('.tile__visual');
    const photo = disguise && disguise.photo;
    n.classList.toggle('tile--suit', !!photo); // from head to foot, whole, above its name
    visual.style.backgroundImage = photo ? `url("${photo}")` : '';
    visual.replaceChildren(...(photo ? [] : [icon(!disguise ? 'i-choix' : disguise.suit ? 'i-costume' : 'i-silhouette')]));
    n.querySelector('.tile__value').textContent = disguise ? disguise.name : t('any_way');
    n.querySelector('.tile__family').textContent = disguise && disguise.suit ? t('own_suit_note') : '';
  }

  // The values roll like a roulette, then the real one falls.
  function roll(n, fill, catalogue, final, start, duration) {
    if (!catalogue || catalogue.length < 2) {
      later(() => fill(n, final), start);
      return;
    }
    later(() => {
      n.classList.add('tile--rolling');
      const turn = setInterval(() => { fill(n, atRandom(catalogue)); sound.tick(); }, 80);
      timers.push(turn);
      later(() => {
        clearInterval(turn);
        n.classList.remove('tile--rolling');
        fill(n, final);
        sound.drop();
        n.classList.add('tile--drop');
        n.addEventListener('animationend', () => n.classList.remove('tile--drop'), { once: true });
      }, duration);
    }, start);
  }

  // ---------------------------------------------------------------- Contract

  function fillBanner(m) {
    const mode = $('banner-mode');
    mode.hidden = !state.contractMode;
    mode.textContent = state.contractMode ? t('mode_badge').replace('%s', modeName(state.contractMode)) : '';
    $('banner-place').textContent = m ? m.title : '';
    $('banner-kicker').textContent = t('mission');
    $('banner-mission').textContent = m ? `${m.number} / ${missionCount()}` : '';
    $('banner-number').textContent = m ? String(m.number).padStart(2, '0') : '';
    showBackdrop(m && m.image);
  }

  // The drawn mission's view behind the banner, faded in once loaded.
  let backdropShown = '';
  function showBackdrop(url) {
    const b = $('banner-backdrop');
    $('banner').classList.toggle('banner--image', !!url);
    if ((url || '') === backdropShown) return;
    backdropShown = url || '';
    b.classList.remove('loaded');
    b.style.backgroundImage = '';
    if (!url) return;
    const img = new Image();
    img.onload = () => {
      if (backdropShown !== url) return;
      b.style.backgroundImage = `url("${url}")`;
      b.classList.add('loaded');
    };
    img.src = url;
  }

  function renderBanner(animate) {
    const b = $('banner');
    const m = state.mission;
    const missions = state.missions || [];
    if (!animate || missions.length < 2) {
      fillBanner(m);
      return;
    }
    // The missions roll, then the drawn one falls.
    b.classList.add('banner--rolling');
    const turn = setInterval(() => {
      const x = atRandom(missions);
      $('banner-place').textContent = x.title;
      $('banner-mission').textContent = '';
      $('banner-number').textContent = String(x.number).padStart(2, '0');
      showBackdrop(x.image);
      sound.tick();
    }, 90);
    timers.push(turn);
    later(() => {
      clearInterval(turn);
      b.classList.remove('banner--rolling');
      fillBanner(m);
      sound.impact();
      b.classList.add('banner--drop');
      b.addEventListener('animationend', () => b.classList.remove('banner--drop'), { once: true });
    }, 1000);
  }

  function targetCard(c) {
    const card = el('article', 'target');
    const portrait = el('div', 'portrait');
    if (c.photo) portrait.style.backgroundImage = `url("${c.photo}")`;
    else {
      const fallback = el('div', 'portrait__no-image');
      fallback.append(icon('i-silhouette'));
      portrait.append(fallback);
    }

    const name = el('div', 'portrait__name');
    name.append(el('span', 'kicker', c.fromGame ? t('target_game') : t('target')), el('span', 'portrait__label', c.name || t('target')));
    if (!c.fromGame) card.classList.add('target--roulette');
    portrait.append(name);

    if (c.status === 'done' || c.status === 'failed') {
      const stamp = el('div', 'portrait__stamp portrait__stamp--' + c.status);
      const s = el('span');
      s.append(icon(c.status === 'done' ? 'i-ok' : 'i-ko'), c.status === 'done' ? t('eliminated') : t('failed'));
      stamp.append(s);
      portrait.append(stamp);
    }

    const tiles = el('div', 'tiles');
    const tMethod = tile(t('method'));
    const tDisguise = tile(t('disguise'));
    tiles.append(tMethod, tDisguise);
    card.append(portrait, tiles);
    if (c.detail) card.append(el('div', 'target__detail', c.detail));
    return { card, tMethod, tDisguise };
  }

  function complicationLine(c) {
    const n = el('div', 'complication complication--' + (c.status || 'live'));
    const image = el('div', 'complication__image');
    image.append(icon(COMPLICATION_ICONS[c.key] || 'i-choix'));
    const texts = el('div');
    texts.append(el('div', 'complication__title', c.title), el('div', 'complication__detail', c.detail));
    const mark = el('div', 'complication__status');
    if (c.status === 'done') mark.append(icon('i-ok'));
    if (c.status === 'failed') mark.append(icon('i-ko'));
    n.append(image, texts, mark);
    return n;
  }

  // ---------------------------------------------------------------- Difficulty

  function difficultyLevel(score) { return score <= 2 ? 1 : score <= 4 ? 2 : score <= 6 ? 3 : score <= 8 ? 4 : 5; }

  // Animated: the score falls once the whole contract is laid out, at "end" milliseconds.
  function renderDifficulty(animate, end) {
    const d = state.difficulty;
    const zone = $('difficulty');
    zone.hidden = !d;
    if (!d) return;
    const level = difficultyLevel(d.score);
    zone.className = 'difficulty difficulty--' + level;
    const factors = (d.factors || []).slice(0, 3);
    zone.title = t('diff_help') + (factors.length ? '\n\n' + t('diff_weights') + ' :\n' +
      factors.map((f) => '• ' + f.text + (f.target ? ' — ' + f.target : '')).join('\n') : '');
    zone.replaceChildren();

    const head = el('div', 'difficulty__head');
    head.append(el('span', 'difficulty__score', String(d.score)), el('span', 'difficulty__kicker', '/ 10'),
      el('span', 'difficulty__label', t('diff_' + level)));
    const gauge = el('div', 'difficulty__gauge');
    for (let i = 1; i <= 10; i++) {
      const c = el('i', i <= d.score ? 'full' : '');
      c.style.animationDelay = (150 + i * 45) + 'ms';
      gauge.append(c);
    }
    zone.append(el('div', 'difficulty__title', t('difficulty')), head, gauge);
    if (factors.length) zone.append(el('div', 'difficulty__weights', factors.map((f) => f.text).join(' · ')));

    if (animate) {
      zone.style.visibility = 'hidden';
      later(() => {
        zone.style.visibility = '';
        zone.classList.add('difficulty--enter');
        sound.impact();
      }, end);
    }
  }

  const PREP_ICONS = { weapon: 'i-Armes', poison: 'i-Poisons', explosive: 'i-Explosifs', gear: 'i-sac' };

  function preparationLines() {
    return (state.preparation || []).map((p) => {
      const n = el('div', 'prep');
      const image = el('div', 'prep__image');
      image.append(icon(PREP_ICONS[p.icon] || 'i-sac'));
      const texts = el('div');
      texts.append(el('div', 'prep__title', p.title), el('div', 'prep__value', p.name));
      n.append(image, texts);
      return n;
    });
  }

  // The whole contract. Animated: the mission rolls, then the targets come in one by one (red
  // sweep), methods and disguises roll, then the complications and the briefing slide in.
  function renderContract(animate) {
    cancelAnimations();
    renderBanner(animate);

    const zone = $('targets');
    zone.replaceChildren();
    const base = animate ? 1000 : 0;
    const cat = state.catalogue || {};

    state.targets.forEach((c, i) => {
      const { card, tMethod, tDisguise } = targetCard(c);
      if (animate) {
        card.style.visibility = 'hidden';
        later(() => { card.style.visibility = ''; card.classList.add('target--enter'); sound.pass(); }, base + i * 260);
        roll(tMethod, fillMethod, cat.methods, c.method, base + i * 260 + 250, 800);
        roll(tDisguise, fillDisguise, cat.disguises, c.disguise, base + i * 260 + 350, 950);
      } else {
        fillMethod(tMethod, c.method);
        fillDisguise(tDisguise, c.disguise);
      }
      zone.append(card);
    });

    const after = base + state.targets.length * 260 + (animate ? 400 : 0);

    const compl = $('complications');
    compl.replaceChildren();
    $('block-complications').hidden = !state.complications.length;
    state.complications.forEach((c, j) => {
      const n = complicationLine(c);
      if (animate) { n.classList.add('complication--enter'); n.style.animationDelay = (after + j * 120) + 'ms'; }
      compl.append(n);
    });

    const prep = $('preparation');
    prep.replaceChildren();
    const lines = preparationLines();
    $('block-preparation').hidden = !lines.length;
    lines.forEach((n, k) => {
      if (animate) { n.classList.add('prep--enter'); n.style.animationDelay = (after + 300 + k * 120) + 'ms'; }
      prep.append(n);
    });

    // The score, after the last disguise stopped and the last line laid.
    const targetsEnd = base + Math.max(0, state.targets.length - 1) * 260 + 350 + 950;
    const prepEnd = after + 300 + Math.max(0, lines.length - 1) * 120 + 450;
    renderDifficulty(animate, Math.max(targetsEnd, prepEnd) + 200);
  }

  // ---------------------------------------------------------------- Header and buttons

  function renderHeader() {
    const s = state.status;
    const m = state.mission;
    const withContract = s !== 'none';

    $('header-kicker').textContent = withContract && m ? t('mission') + ' ' + m.number
      : state.inMission ? t('in_mission') : t('game_menus');
    $('header-title').textContent = withContract && m ? m.title
      : state.inMission && state.current ? state.current.title : t('roulette_title');

    const chip = $('contract-status');
    chip.className = 'status status--' + (state.broken ? 'failed' : s);
    chip.textContent = state.broken ? t('status_failed') : t('status_' + s);

    $('btn-accept').hidden = s !== 'proposed';
    $('btn-refuse').hidden = !(s === 'proposed' || (s === 'accepted' && !state.inMission));
    $('btn-refuse-text').textContent = s === 'accepted' ? t('abandon') : t('refuse');
    $('btn-reroll').hidden = !withContract || !state.rerollable;
    $('btn-code').hidden = !(withContract && state.code);
    const message = state.codeError || state.codeWarning || '';
    $('code-message').hidden = !message;
    $('code-message').textContent = message;
    $('code-message').classList.toggle('code__message--error', !!state.codeError);

    $('help').textContent =
      s === 'accepted' ? (state.inMission ? t('help_other_mission') : t('help_accepted')).replace('%s', m ? m.title : '')
      : s === 'live' ? t('help_live')
      : s === 'done' ? t('help_done')
      : s === 'proposed' && !state.inMission ? t(state.campaign && state.settings.startMission ? 'help_proposed_start' : 'help_proposed')
      : '';

    $('breach').hidden = !state.broken;
    $('breach-reason').textContent = state.reason || '';
  }

  function renderSettings() {
    const r = state.settings;
    document.querySelectorAll('[data-setting]').forEach((c) => { c.checked = !!r[c.dataset.setting]; });

    // Methods, disguises and families are set in Freestyle only: the other modes fix them.
    const free = r.mode === 'freestyle';
    document.querySelectorAll('[data-freestyle]').forEach((n) => { n.hidden = !free; });
    // What binds the game needs Requiem's version 5.
    document.querySelectorAll('[data-campaign]').forEach((n) => { n.hidden = !state.campaign; });
    const note = $('note-freestyle');
    note.hidden = free;
    note.textContent = t('note_freestyle');

    const segments = (id, key, from, to) => {
      const seg = $(id);
      seg.replaceChildren();
      for (let n = from; n <= to; n++) {
        const b = el('button', n === r[key] ? 'active' : '', String(n));
        b.onclick = () => send({ action: 'setting', key: key, value: n });
        seg.append(b);
      }
    };
    segments('complications-max', 'complications', 0, 3);
    segments('targets-min', 'targetsMin', 1, 3);
    segments('targets-max', 'targetsMax', 1, 3);

    // The sheet's language: the game's by default, or chosen.
    const languages = $('language-setting');
    languages.replaceChildren();
    [['game', t('language_game')], ['fr', 'FR'], ['en', 'EN'], ['it', 'IT'], ['es', 'ES'], ['ru', 'RU']].forEach(([code, name]) => {
      const b = el('button', (r.language || 'game') === code ? 'active' : '', name);
      b.onclick = () => send({ action: 'setting', key: 'language', value: code });
      languages.append(b);
    });

    // The missions the draw may pick (all of them by default).
    const missions = $('missions-setting');
    missions.replaceChildren();
    (state.missions || []).forEach((m) => {
      const b = el('button', m.active ? 'active' : '', m.title);
      b.onclick = () => send({ action: 'setting', key: 'mission', id: m.id, value: !m.active });
      missions.append(b);
    });

    const chips = $('families');
    chips.replaceChildren();
    (state.families || []).forEach((f, i) => {
      const b = el('button', r.families[i] ? 'active' : '');
      b.append(icon(FAMILY_ICONS[(state.familyKeys || [])[i]] || 'i-choix'), f);
      b.onclick = () => send({ action: 'setting', key: 'family', index: i, value: !r.families[i] });
      chips.append(b);
    });
  }

  // ---------------------------------------------------------------- Receiving

  function receive(next) {
    state = next;
    if ((state.language || 'en') !== language || !languageApplied) {
      applyLanguage(state.language || 'en');
      languageApplied = true;
      lastDraw = lastDraw === null ? null : ''; // everything drawn again in the new language
    }
    document.body.classList.toggle('sheet-open', state.open);
    $('sheet').hidden = !state.open;

    const signature = JSON.stringify(state.targets.map((c) => [c.name, c.method, c.disguise])) + '|' + state.draw;
    const statuses = JSON.stringify([state.targets.map((c) => [c.status, c.detail]), state.complications.map((c) => c.status),
      state.status, state.broken, state.mission && state.mission.id, state.difficulty && state.difficulty.score]);
    const newDraw = signature !== lastDraw;

    // A contract drawn right UNDER THE EYES (sheet open) is animated.
    const animate = state.open && openBefore && newDraw && lastDraw !== null && state.status === 'proposed';
    if (state.open && !openBefore) sound.opening();

    if (state.open) {
      const home = state.status === 'none';
      $('view-home').hidden = !home;
      $('view-contract').hidden = home;
      renderHeader();
      if (home) renderHome();
      else if (animate || !openBefore || newDraw || statuses !== lastStatuses) renderContract(animate);
      renderSettings();
    } else {
      cancelAnimations();
      $('settings').hidden = true;
    }

    lastDraw = signature;
    lastStatuses = statuses;
    openBefore = state.open;
  }

  // ---------------------------------------------------------------- Buttons

  $('btn-draw').onclick = () => { sound.click(); send({ action: 'draw' }); };
  $('btn-accept').onclick = () => { sound.stamp(); send({ action: 'accept' }); };
  $('btn-refuse').onclick = () => { sound.refuse(); send({ action: 'refuse' }); };
  $('btn-reroll').onclick = () => { sound.click(); send({ action: 'reroll' }); };

  // Contract code: copied to the clipboard, or pasted then loaded.
  $('btn-code').onclick = async () => {
    if (!state || !state.code) return;
    sound.click();
    let ok = false;
    try { await navigator.clipboard.writeText(state.code); ok = true; } catch (e) { /* fallback below */ }
    if (!ok) {
      const area = el('textarea');
      area.value = state.code;
      document.body.append(area);
      area.select();
      try { ok = document.execCommand('copy'); } catch (e) { ok = false; }
      area.remove();
    }
    const text = $('btn-code-text');
    text.textContent = ok ? t('code_copied') : t('code_copy_failed');
    setTimeout(() => { text.textContent = t('code_copy'); }, 1800);
  };
  const loadCode = () => {
    const code = $('code-field').value.trim();
    if (!code) return;
    sound.click();
    send({ action: 'import', code });
    $('code-field').value = '';
  };
  $('form-code').onsubmit = (e) => { e.preventDefault(); loadCode(); };
  $('btn-load').onclick = loadCode;
  $('btn-close').onclick = () => send({ action: 'close' });
  $('btn-settings').onclick = () => { $('settings').hidden = false; };
  $('btn-back').onclick = () => { $('settings').hidden = true; };
  $('btn-update').onclick = () => { sound.click(); send({ action: 'update_install' }); };
  $('btn-update-page').onclick = () => send({ action: 'update_page' });

  document.querySelectorAll('[data-setting]').forEach((c) => {
    c.onchange = () => send({ action: 'setting', key: c.dataset.setting, value: c.checked });
  });

  document.addEventListener('keydown', (e) => {
    if (e.key !== 'Escape') return;
    if (!$('settings').hidden) $('settings').hidden = true;
    else send({ action: 'close' });
  });

  document.addEventListener('DOMContentLoaded', () => send({ action: 'ready' }));

  return {
    receive,
    set local(f) { localHandler = f; },
  };
})();
