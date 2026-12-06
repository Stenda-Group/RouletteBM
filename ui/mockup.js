// RouletteBM — outside the game only: plays the mod's part so the page can be seen in a browser.
// Its data are the mod's own recordings (src/RouletteMissions.inc), never made up.
'use strict';

(() => {
  if (window.ROULETTE_IN_GAME) return;

  const MISSIONS = [
    { id: 'M00', title: 'Death of a Showman', number: 0 },
    { id: 'M01', title: 'A Vintage Year', number: 1 },
    { id: 'M02', title: 'You Better Watch Out...', number: 2 },
    { id: 'M03', title: 'Curtains Down', number: 3 },
    { id: 'M04', title: 'Flatline', number: 4 },
    { id: 'M05', title: 'A New Life', number: 5 },
    { id: 'M06', title: 'The Murder of Crows', number: 6 },
    { id: 'M08', title: 'Death on the Mississippi', number: 8 },
    { id: 'M09', title: 'Till Death Do Us Part', number: 9 },
    { id: 'M10', title: 'A House of Cards', number: 10 },
    { id: 'M11', title: 'A Dance with the Devil', number: 11 },
    { id: 'M12', title: 'Amendment XXV', number: 12 },
    { id: 'M13', title: 'Requiem', number: 13 },
  ].map((m) => ({ ...m, active: true }));

  // A Vintage Year, as recorded.
  const PEOPLE = [
    { name: 'Don Fernando', fromGame: true },
    { name: 'Manuel Delgado', fromGame: true },
    { name: 'Raúl Sanhueza' },
    { name: 'Cristián Figueroa' },
    { name: 'Andrea Orellana' },
    { name: 'Sofía Escobar' },
  ];
  const DISGUISES = [
    { name: 'Drug lab worker', suit: false },
    { name: 'TV crew male', suit: false },
    { name: 'Chilean guard', suit: false },
    { name: 'Soldier chilean militia', suit: false },
  ];
  const FAMILIES = ['Accidents', 'Poisons', 'Firearms', 'Explosives', 'Melee'];
  const FAMILY_KEYS = ['accidents', 'poisons', 'firearms', 'explosives', 'melee'];
  const METHODS = [
    { key: 'fiber_wire', label: 'Fiber wire', familyKey: 'melee' },
    { key: 'silverballer', label: 'Silverballer', familyKey: 'firearms' },
    { key: 'shotgun', label: 'Shotgun', familyKey: 'firearms' },
    { key: 'sniper', label: 'Sniper rifle', familyKey: 'firearms' },
    { key: 'melee', label: 'Melee weapon', familyKey: 'melee' },
    { key: 'poison', label: 'Poison', familyKey: 'poisons' },
    { key: 'accident', label: 'Accident', familyKey: 'accidents' },
    { key: 'explosive', label: 'Explosive', familyKey: 'explosives' },
  ].map((m) => ({ ...m, family: FAMILIES[FAMILY_KEYS.indexOf(m.familyKey)] }));
  const COMPLICATIONS = [
    { key: 'silent_assassin', title: 'Silent Assassin', detail: 'The mission ends with the Silent Assassin rating.' },
    { key: 'no_bodies', title: 'No bodies found', detail: 'Nobody finds a body.' },
    { key: 'never_spotted', title: 'Never spotted', detail: 'Nobody sees through your disguise.' },
  ];

  const pick = (list) => list[Math.floor(Math.random() * list.length)];
  const shuffled = (list) => list.map((x) => [Math.random(), x]).sort((a, b) => a[0] - b[0]).map((x) => x[1]);

  const state = {
    open: true,
    language: new URLSearchParams(location.search).get('lang') || 'en',
    status: 'none',
    inMission: false,
    drawable: true,
    missions: MISSIONS,
    mission: null,
    contractMode: null,
    draw: 0,
    targets: [],
    complications: [],
    catalogue: { methods: METHODS, disguises: DISGUISES },
    preparation: [],
    difficulty: null,
    rerollable: true,
    code: '',
    broken: false,
    reason: '',
    settings: {
      mode: 'assassin', sounds: false, language: 'game', targetsMin: 1, targetsMax: 3, complications: 1,
      families: [true, true, true, true, true], setMethod: true, setDisguise: true, gameTargets: false, hud: true,
    },
    families: FAMILIES,
    familyKeys: FAMILY_KEYS,
  };

  function draw() {
    const s = state.settings;
    const n = s.targetsMin + Math.floor(Math.random() * (s.targetsMax - s.targetsMin + 1));
    state.mission = MISSIONS[1];
    state.contractMode = s.mode;
    state.targets = shuffled(PEOPLE).slice(0, n).map((p) => {
      const method = pick(METHODS);
      return { name: p.name, fromGame: !!p.fromGame, status: 'pending', detail: '', method, disguise: pick(DISGUISES) };
    });
    state.complications = shuffled(COMPLICATIONS).slice(0, s.complications).map((c) => ({ ...c, status: 'live' }));
    state.preparation = state.targets.filter((c) => c.method.key === 'poison' || c.method.key === 'silverballer')
      .map((c) => ({ title: 'Bring', name: c.method.label, icon: c.method.key === 'poison' ? 'poison' : 'weapon' }));
    const score = Math.min(10, 1 + n * 2 + state.complications.length * 2);
    state.difficulty = { score, factors: [{ text: n + ' targets' }] };
    state.code = 'RBM1-M01-' + Math.random().toString(36).slice(2, 10).toUpperCase();
    state.status = 'proposed';
    state.draw++;
  }

  roulette.local = (m) => {
    const s = state.settings;
    if (m.action === 'draw' || m.action === 'reroll') draw();
    else if (m.action === 'accept') state.status = 'accepted';
    else if (m.action === 'refuse') state.status = 'none';
    else if (m.action === 'close') state.open = false;
    else if (m.action === 'setting') {
      if (m.key === 'language') state.language = m.value === 'game' ? 'en' : m.value;
      if (m.key === 'family') s.families[m.index] = m.value;
      else if (m.key === 'mission') state.missions.find((x) => x.id === m.id).active = m.value;
      else s[m.key] = m.value;
    }
    setTimeout(() => roulette.receive(JSON.parse(JSON.stringify(state))), 0);
  };

  // Open again by a click when closed, as the game's button would.
  document.addEventListener('dblclick', () => { if (!state.open) { state.open = true; roulette.receive(JSON.parse(JSON.stringify(state))); } });
})();
