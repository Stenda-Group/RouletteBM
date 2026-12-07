// RouletteBM — outside the game only: plays the mod's part so the page can be seen in a browser.
// Its data are the mod's own recordings (src/RouletteMissions.inc), never made up.
'use strict';

(() => {
  if (window.ROULETTE_IN_GAME) return;

  const MISSIONS = [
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
  ].map((m) => ({ ...m, active: true, image: `photos/${m.id}/scene.webp` })); // the view taken in the game

  // A Vintage Year, as recorded, with the photos taken in the game (ui/photos).
  const FACE = (path) => 'photos/M01/people/Characters.' + path + '.webp';
  const PEOPLE = [
    { name: 'Don Fernando', fromGame: true, photo: FACE('Special_characters.DonChilean') },
    { name: 'Manuel Delgado', fromGame: true, photo: FACE('Special_characters.DonChileanSon') },
    { name: 'Raúl Sanhueza', photo: FACE('Special_characters.MovieStarAgent') },
    { name: 'Cristián Figueroa', photo: FACE('Special_characters.MovieStar') },
    { name: 'Andrea Orellana', photo: FACE('Civilians.PhotoGroup.WomanModel.Woman') },
    { name: 'Sofía Escobar', photo: FACE('Civilians.PhotoGroup.WomanCamera.Woman') },
  ];
  const DISGUISES = [
    { name: 'Drug lab worker', suit: false, photo: 'photos/M01/suits/DrugLabWorker.webp' },
    { name: 'TV crew male', suit: false, photo: 'photos/M01/suits/TVCrewMale.webp' },
    { name: 'Chilean guard', suit: false, photo: 'photos/M01/suits/ChileanGuard.webp' },
    { name: 'Soldier chilean militia', suit: false, photo: 'photos/M01/suits/SoldierChileanMilitia.webp' },
  ];
  const OWN_SUIT = { name: '47’s suit', suit: true, photo: 'photos/47.webp' };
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
    { key: 'no_pacifications', title: 'No pacifications', detail: "Don't subdue anyone but the targets." },
    { key: 'no_disguise_change', title: 'No disguise change', detail: 'Keep your starting outfit.' },
    { key: 'kill_order', title: 'Kill order enforced', detail: 'Eliminate the targets in the order shown on the sheet.' },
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
    catalogue: { methods: METHODS, disguises: [OWN_SUIT] },
    preparation: [],
    difficulty: null,
    rerollable: true,
    code: '',
    broken: false,
    reason: '',
    settings: {
      mode: new URLSearchParams(location.search).get('mode') || 'assassin', sounds: false, language: 'game', targetsMin: 1, targetsMax: 3, complications: 1,
      families: [true, true, true, true, true], setMethod: true, setDisguise: true, allowSuit: true, gameTargets: false,
      hud: true, startMission: true, imposeLoadout: true, failOnBreak: true,
    },
    campaign: true,
    history: { streak: 0, best: 0, entries: [] },
    families: FAMILIES,
    familyKeys: FAMILY_KEYS,
  };

  function draw() {
    const s = state.settings;
    const n = s.targetsMin + Math.floor(Math.random() * (s.targetsMax - s.targetsMin + 1));
    state.mission = MISSIONS[0];
    state.contractMode = s.mode;
    // As the mod: 47's suit, except in Freestyle (the mission's clothes, his suit if allowed).
    const free = s.mode === 'freestyle';
    const clothes = free ? [...(s.allowSuit ? [OWN_SUIT] : []), ...DISGUISES] : [OWN_SUIT];
    state.catalogue = { methods: METHODS, disguises: clothes };
    state.targets = shuffled(PEOPLE).slice(0, n).map((p) => {
      const method = pick(METHODS);
      return { name: p.name, fromGame: !!p.fromGame, photo: p.photo, status: 'pending', detail: '', method, disguise: free && !s.setDisguise ? null : pick(clothes) };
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

  // ?draw: opens on a contract already drawn (to look at it without a click).
  if (new URLSearchParams(location.search).has('draw')) draw();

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
