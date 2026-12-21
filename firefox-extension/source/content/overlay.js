/* Draws Tal's move and provides in-browser engine settings. */

(function () {
  const HOST_ID = 'opental-overlay-root';
  const DEFAULT_SETTINGS = {
    searchMode: 'time',
    movetime: 250,
    depth: 12,
    hash: 128,
    threads: 1,
    multiPv: 1,
    lineOpacity1: 100,
    lineOpacity2: 80,
    lineOpacity3: 80,
    useBook: true,
    talMode: true,
    talRandom: false,
    ponder: true,
    style: 'tal',
    humanStrength: 70,
    trollTalk: true
  };

  const MARKUP = `
    <style>
      :host { all: initial; }
      .wrap { position: absolute; inset: 0; font-family: "Inter", "Segoe UI", system-ui, sans-serif; }
      svg.board { display: block; width: 100%; height: 100%; overflow: visible; pointer-events: none; }
      .pv-arrow { stroke-linecap: round; filter: drop-shadow(0 0 0.08px rgba(0,0,0,0.6)); }
      .pv1 { stroke: #60a5fa; fill: #60a5fa; stroke-width: 0.14; opacity: 0.95; }
      .pv2 { stroke: #ffd166; fill: #ffd166; stroke-width: 0.11; opacity: 0.78; }
      .pv3 { stroke: #c4b5fd; fill: #c4b5fd; stroke-width: 0.11; opacity: 0.78; }
      .topbar {
        position: absolute; top: 6px; left: 6px; right: 6px;
        display: flex; align-items: flex-start; justify-content: space-between; gap: 8px;
        pointer-events: none;
      }
      .left { display: flex; flex-direction: column; gap: 4px; max-width: calc(100% - 44px); }
      .badge, .gear, .chip {
        pointer-events: auto;
        border: 1px solid rgba(255, 209, 102, 0.28);
        background: rgba(10, 10, 14, 0.78);
        color: #ffd166;
        backdrop-filter: blur(10px);
        -webkit-backdrop-filter: blur(10px);
        box-shadow: 0 8px 24px rgba(0,0,0,0.28);
      }
      .badge {
        padding: 5px 10px; border-radius: 999px;
        font: 600 12px/1.2 system-ui, sans-serif; letter-spacing: 0.02em;
        white-space: nowrap; overflow: hidden; text-overflow: ellipsis;
      }
      .lines { display: flex; flex-wrap: wrap; gap: 4px; pointer-events: none; }
      .lines.hidden { display: none; }
      .chip {
        padding: 3px 8px; border-radius: 999px;
        font: 600 11px/1.2 ui-monospace, SFMono-Regular, monospace;
      }
      .chip.pv1 { border-color: rgba(96,165,250,0.35); color: #60a5fa; }
      .chip.pv2 { border-color: rgba(255,209,102,0.35); color: #ffd166; }
      .chip.pv3 { border-color: rgba(196,181,253,0.35); color: #c4b5fd; }
      .gear {
        width: 30px; height: 30px; border-radius: 10px; cursor: pointer; flex: 0 0 auto;
        display: grid; place-items: center; font-size: 15px; transition: transform .15s ease, background .15s ease;
      }
      .gear:hover { background: rgba(255, 209, 102, 0.12); transform: rotate(20deg); }
      .panel {
        position: absolute; top: 42px; right: 6px; width: min(320px, calc(100% - 12px));
        pointer-events: auto; color: #f3efe6;
        background: linear-gradient(180deg, rgba(18,18,24,0.96), rgba(10,10,14,0.96));
        border: 1px solid rgba(255, 209, 102, 0.18);
        border-radius: 16px; padding: 14px;
        box-shadow: 0 18px 50px rgba(0,0,0,0.45);
        backdrop-filter: blur(14px);
      }
      .panel.hidden { display: none; }
      .panel.human .engine-only { display: none; }
      .panel:not(.human) .human-only { display: none; }
      .title { font: 700 14px/1.2 system-ui, sans-serif; color: #ffd166; margin-bottom: 2px; }
      .sub { font: 500 11px/1.4 system-ui, sans-serif; color: rgba(243,239,230,0.65); margin-bottom: 12px; }
      .row { margin-bottom: 10px; }
      .row-head { display: flex; justify-content: space-between; align-items: baseline; margin-bottom: 5px; }
      .label { font: 600 12px/1.2 system-ui, sans-serif; color: #f3efe6; }
      .value { font: 600 11px/1.2 ui-monospace, SFMono-Regular, monospace; color: #ffd166; }
      input[type=range] { width: 100%; accent-color: #ffd166; cursor: pointer; height: 4px; }
      .mode-switch { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
      .mode-btn {
        border-radius: 10px; padding: 7px 8px; cursor: pointer;
        font: 700 11px/1 system-ui, sans-serif;
        border: 1px solid rgba(255,209,102,0.18);
        background: rgba(255,255,255,0.03); color: rgba(243,239,230,0.8);
      }
      .mode-btn.active { background: rgba(255,209,102,0.16); color: #ffd166; border-color: rgba(255,209,102,0.35); }
      .row.disabled { opacity: 0.4; }
      .row.disabled input { pointer-events: none; }
      .toggles { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; margin: 10px 0 12px; }
      .toggle {
        display: flex; align-items: center; gap: 8px; padding: 8px 9px;
        border-radius: 10px; background: rgba(255,255,255,0.03);
        border: 1px solid rgba(255,255,255,0.05); cursor: pointer;
        font: 600 11px/1.2 system-ui, sans-serif; color: rgba(243,239,230,0.9);
      }
      .toggle input { accent-color: #ffd166; margin: 0; }
      .toggle.tal-only.hidden { display: none; }
      .toggle.troll-only.hidden { display: none; }
      .note {
        font: 500 11px/1.4 system-ui, sans-serif; color: rgba(243,239,230,0.55);
        margin: -4px 0 12px;
      }
      .note:empty { display: none; }
      .actions { display: flex; gap: 8px; align-items: center; }
      .ghost {
        border-radius: 10px; padding: 8px 10px; cursor: pointer;
        font: 700 12px/1 system-ui, sans-serif; border: 1px solid rgba(255,209,102,0.25);
        background: transparent; color: #ffd166; flex: 1;
      }
      .status { margin-top: 8px; min-height: 14px; font: 500 11px/1.3 system-ui, sans-serif; color: rgba(243,239,230,0.7); }
      .toast {
        position: absolute; top: 10px; left: 50%;
        transform: translateX(-50%) translateY(-6px);
        padding: 6px 12px; border-radius: 999px;
        background: rgba(10, 10, 14, 0.88); color: #ffd166;
        border: 1px solid rgba(255, 209, 102, 0.28);
        font: 600 12px/1.2 system-ui, sans-serif; white-space: nowrap;
        box-shadow: 0 8px 24px rgba(0,0,0,0.35);
        opacity: 0; transition: opacity .18s ease, transform .18s ease;
        pointer-events: none;
      }
      .toast.show { opacity: 1; transform: translateX(-50%) translateY(0); }
    </style>
    <div class="wrap">
      <svg class="board" viewBox="0 0 8 8" preserveAspectRatio="none">
        <defs>
          <marker id="head-pv1" viewBox="0 0 3 3" markerWidth="3" markerHeight="3" refX="2.2" refY="1.5" orient="auto"><path d="M0,0 L3,1.5 L0,3 Z" fill="#60a5fa"></path></marker>
          <marker id="head-pv2" viewBox="0 0 3 3" markerWidth="3" markerHeight="3" refX="2.2" refY="1.5" orient="auto"><path d="M0,0 L3,1.5 L0,3 Z" fill="#ffd166"></path></marker>
          <marker id="head-pv3" viewBox="0 0 3 3" markerWidth="3" markerHeight="3" refX="2.2" refY="1.5" orient="auto"><path d="M0,0 L3,1.5 L0,3 Z" fill="#c4b5fd"></path></marker>
        </defs>
        <g id="arrows"></g>
      </svg>
      <div class="topbar">
        <div class="left">
          <div class="badge" id="badge">…</div>
          <div class="lines hidden" id="lines"></div>
        </div>
        <button class="gear" id="gear" title="OpenTal settings">⚙</button>
      </div>
      <div class="panel hidden" id="panel">
        <div class="title">OpenTal</div>
        <div class="sub">Tal-style analysis for both sides. Bot games & puzzles only.</div>

        <div class="row engine-only">
          <div class="row-head"><span class="label">Search</span><span class="value" id="modeVal"></span></div>
          <div class="mode-switch">
            <button class="mode-btn" id="modeTime" type="button">Time</button>
            <button class="mode-btn" id="modeDepth" type="button">Fixed depth</button>
          </div>
        </div>
        <div class="row engine-only" id="movetimeRow">
          <div class="row-head"><span class="label">Think time</span><span class="value" id="movetimeVal"></span></div>
          <input id="movetime" type="range" min="100" max="4000" step="50">
        </div>
        <div class="row engine-only" id="depthRow">
          <div class="row-head"><span class="label">Depth</span><span class="value" id="depthVal"></span></div>
          <input id="depth" type="range" min="1" max="30" step="1">
        </div>
        <div class="row engine-only">
          <div class="row-head"><span class="label">Hash</span><span class="value" id="hashVal"></span></div>
          <input id="hash" type="range" min="16" max="1024" step="16">
        </div>
        <div class="row engine-only">
          <div class="row-head"><span class="label">Threads</span><span class="value" id="threadsVal"></span></div>
          <input id="threads" type="range" min="1" max="8" step="1">
        </div>
        <div class="row engine-only">
          <div class="row-head"><span class="label">Lines</span><span class="value" id="multiPvVal"></span></div>
          <input id="multiPv" type="range" min="1" max="3" step="1">
        </div>

        <div class="row engine-only">
          <div class="row-head"><span class="label">PV1 opacity</span><span class="value" id="opacity1Val">100%</span></div>
          <input id="lineOpacity1" type="range" min="0" max="100" step="5">
        </div>
        <div class="row engine-only">
          <div class="row-head"><span class="label">PV2 opacity</span><span class="value" id="opacity2Val">80%</span></div>
          <input id="lineOpacity2" type="range" min="0" max="100" step="5">
        </div>
        <div class="row engine-only">
          <div class="row-head"><span class="label">PV3 opacity</span><span class="value" id="opacity3Val">80%</span></div>
          <input id="lineOpacity3" type="range" min="0" max="100" step="5">
        </div>

        <div class="toggles engine-only">
          <label class="toggle"><input id="useBook" type="checkbox">Opening book</label>
          <label class="toggle tal-only"><input id="talMode" type="checkbox">Tal mode</label>
          <label class="toggle tal-only"><input id="talRandom" type="checkbox">Tal randomness</label>
          <label class="toggle troll-only"><input id="trollTalk" type="checkbox">Troll talk</label>
          <label class="toggle"><input id="ponder" type="checkbox">Ponder</label>
        </div>
        <div class="note" id="styleNote"></div>

        <div class="row">
          <div class="row-head"><span class="label">Style</span></div>
          <select id="style" style="width: 100%; padding: 8px 10px; border-radius: 10px; border: 1px solid rgba(255,209,102,0.18); background: rgba(255,255,255,0.03); color: #ffd166; font: 600 12px/1 system-ui, sans-serif; cursor: pointer;">
            <option value="tal">Mikhail Tal — gives up material for the attack, picks the wildest line, never plays safe</option>
            <option value="morphy">Paul Morphy — gambits and open centers, develops at full speed, attacks with every piece</option>
            <option value="capablanca">José Raúl Capablanca — avoids chaos, trades down, wins quiet endgames from tiny edges</option>
            <option value="fischer">Bobby Fischer — 1.e4 and the sharpest main lines, calculates concretely, fights to the last pawn</option>
            <option value="petrosian">Tigran Petrosian — kills your counterplay before it starts, defends coldly, strikes only when safe</option>
            <option value="nimzowitsch">Aaron Nimzowitsch — hypermodern: blockades your pawns, controls the center from afar, attacks only once you are tied up</option>
            <option value="human">The Human — club-night intuition: small mistakes, mood swings, human clock, a new repertoire every game</option>
            <option value="troll">Troll — plays the annoying line on purpose: baits you, refuses to simplify, opens with the Grob, and comments on your blunders</option>
          </select>
        </div>

        <div class="row human-only">
          <div class="row-head"><span class="label">Human strength</span><span class="value" id="humanStrengthVal">Expert</span></div>
          <input id="humanStrength" type="range" min="0" max="100" step="5">
        </div>
        <div class="note human-only" id="humanStrengthNote"></div>

        <div class="actions">
          <button class="ghost" id="reset" title="Reset defaults">Reset defaults</button>
        </div>
        <div class="status" id="status"></div>
      </div>
      <div class="toast" id="toast"></div>
    </div>`;

  const OPENINGS = {
    '': 'Starting Position',
    'e2e4': "King's Pawn",
    'd2d4': "Queen's Pawn",
    'c2c4': 'English Opening',
    'g1f3': 'Réti Opening',
    'b2b3': 'Nimzowitsch-Larsen Attack',
    'f2f4': "Bird's Opening",
    'g2g3': "King's Fianchetto",
    'e2e4 e7e5': 'Open Game',
    'e2e4 c7c5': 'Sicilian Defense',
    'e2e4 e7e6': 'French Defense',
    'e2e4 c7c6': 'Caro-Kann Defense',
    'e2e4 d7d5': 'Scandinavian Defense',
    'e2e4 g8f6': 'Alekhine Defense',
    'e2e4 d7d6': 'Pirc Defense',
    'e2e4 g7g6': 'Modern Defense',
    'e2e4 b8c6': 'Nimzowitsch Defense',
    'd2d4 d7d5': 'Closed Game',
    'd2d4 g8f6': 'Indian Defense',
    'd2d4 f7f5': 'Dutch Defense',
    'd2d4 e7e6': "Queen's Pawn Game",
    'd2d4 d7d6': 'Rat Defense',
    'd2d4 g7g6': 'Modern Defense',
    'c2c4 e7e5': 'English: Reversed Sicilian',
    'c2c4 c7c5': 'English: Symmetrical',
    'c2c4 g8f6': 'English: Indian',
    'g1f3 d7d5': 'Réti Opening',
    'g1f3 g8f6': 'Réti Opening',
    'e2e4 e7e5 g1f3': "King's Knight Opening",
    'e2e4 e7e5 g1f3 b8c6': 'Open Game',
    'e2e4 e7e5 g1f3 b8c6 f1b5': 'Ruy Lopez',
    'e2e4 e7e5 g1f3 b8c6 f1b5 a7a6': 'Ruy Lopez: Morphy Defense',
    'e2e4 e7e5 g1f3 b8c6 f1b5 g8f6': 'Ruy Lopez: Berlin Defense',
    'e2e4 e7e5 g1f3 b8c6 f1b5 f8c5': 'Ruy Lopez: Classical Defense',
    'e2e4 e7e5 g1f3 b8c6 f1c4': 'Italian Game',
    'e2e4 e7e5 g1f3 b8c6 f1c4 f8c5': 'Giuoco Piano',
    'e2e4 e7e5 g1f3 b8c6 f1c4 f8c5 b2b4': 'Evans Gambit',
    'e2e4 e7e5 g1f3 b8c6 f1c4 g8f6': 'Two Knights Defense',
    'e2e4 e7e5 g1f3 b8c6 f1c4 g8f6 g1g5': 'Two Knights: Fried Liver Attack',
    'e2e4 e7e5 g1f3 b8c6 d2d4': 'Scotch Game',
    'e2e4 e7e5 g1f3 b8c6 d2d4 e5d4 f3d4': 'Scotch Game',
    'e2e4 e7e5 g1f3 b8c6 b1c3': 'Four Knights Game',
    'e2e4 e7e5 g1f3 b8c6 b1c3 g8f6': 'Four Knights Game',
    'e2e4 e7e5 g1f3 g8f6': 'Petrov Defense',
    'e2e4 e7e5 g1f3 g8f6 f3e5': 'Petrov: Classical',
    'e2e4 e7e5 g1f3 d7d6': 'Philidor Defense',
    'e2e4 e7e5 f2f4': "King's Gambit",
    'e2e4 e7e5 f2f4 e5f4': "King's Gambit Accepted",
    'e2e4 e7e5 b1c3': 'Vienna Game',
    'e2e4 e7e5 b1c3 g8f6': 'Vienna Game',
    'e2e4 e7e5 d2d4': 'Center Game',
    'e2e4 c7c5 g1f3': 'Sicilian Defense',
    'e2e4 c7c5 g1f3 d7d6': 'Sicilian Defense',
    'e2e4 c7c5 g1f3 b8c6': 'Sicilian Defense',
    'e2e4 c7c5 g1f3 e7e6': 'Sicilian: Kan/Taimanov',
    'e2e4 c7c5 g1f3 g7g6': 'Sicilian: Hyperaccelerated Dragon',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4': 'Sicilian: Open',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3': 'Sicilian: Open',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6': 'Sicilian Najdorf',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 g7g6': 'Sicilian Dragon',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 e7e6': 'Sicilian Scheveningen',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 b8c6': 'Sicilian Classical',
    'e2e4 c7c5 g1f3 b8c6 d2d4 c5d4 f3d4': 'Sicilian: Open',
    'e2e4 c7c5 g1f3 b8c6 d2d4 c5d4 f3d4 g7g6': 'Sicilian Accelerated Dragon',
    'e2e4 c7c5 g1f3 e7e6 d2d4 c5d4 f3d4': 'Sicilian: Kan/Taimanov',
    'e2e4 c7c5 g1f3 e7e6 d2d4 c5d4 f3d4 a7a6': 'Sicilian Kan',
    'e2e4 c7c5 g1f3 e7e6 d2d4 c5d4 f3d4 b8c6': 'Sicilian Taimanov',
    'e2e4 c7c5 b1c3': 'Sicilian: Closed',
    'e2e4 c7c5 c2c3': 'Sicilian: Alapin',
    'e2e4 c7c5 d2d4': 'Sicilian: Smith-Morra Gambit',
    'e2e4 e7e6 d2d4 d7d5': 'French Defense',
    'e2e4 e7e6 d2d4 d7d5 b1c3': 'French Defense',
    'e2e4 e7e6 d2d4 d7d5 b1c3 g8f6': 'French: Classical',
    'e2e4 e7e6 d2d4 d7d5 b1c3 f8b4': 'French: Winawer',
    'e2e4 e7e6 d2d4 d7d5 b1d2': 'French: Tarrasch',
    'e2e4 e7e6 d2d4 d7d5 e4e5': 'French: Advance',
    'e2e4 e7e6 d2d4 d7d5 e4d5': 'French: Exchange',
    'e2e4 c7c6 d2d4 d7d5': 'Caro-Kann Defense',
    'e2e4 c7c6 d2d4 d7d5 b1c3': 'Caro-Kann: Classical',
    'e2e4 c7c6 d2d4 d7d5 b1c3 d5e4 b3e4': 'Caro-Kann: Classical',
    'e2e4 c7c6 d2d4 d7d5 e4e5': 'Caro-Kann: Advance',
    'e2e4 c7c6 d2d4 d7d5 e4d5': 'Caro-Kann: Exchange',
    'e2e4 d7d5 e4d5': 'Scandinavian Defense',
    'e2e4 d7d5 e4d5 d8d5': 'Scandinavian: Main Line',
    'e2e4 d7d5 e4d5 g8f6': 'Scandinavian: Modern',
    'd2d4 d7d5 c2c4': "Queen's Gambit",
    'd2d4 d7d5 c2c4 e7e6': "Queen's Gambit Declined",
    'd2d4 d7d5 c2c4 e7e6 b1c3': "Queen's Gambit Declined",
    'd2d4 d7d5 c2c4 e7e6 b1c3 g8f6': "Queen's Gambit Declined",
    'd2d4 d7d5 c2c4 c7c6': 'Slav Defense',
    'd2d4 d7d5 c2c4 c7c6 g1f3 g8f6 b1c3': 'Slav Defense',
    'd2d4 d7d5 c2c4 c7c6 g1f3 g8f6 b1c3 d5c4': 'Slav: Accepted',
    'd2d4 d7d5 c2c4 d5c4': "Queen's Gambit Accepted",
    'd2d4 d7d5 c2c4 e7e5': 'Albin Countergambit',
    'd2d4 g8f6 c2c4 e7e6': 'Indian Defense',
    'd2d4 g8f6 c2c4 e7e6 b1c3 f8b4': 'Nimzo-Indian Defense',
    'd2d4 g8f6 c2c4 e7e6 g1f3 b7b6': "Queen's Indian Defense",
    'd2d4 g8f6 c2c4 e7e6 g2g3': 'Catalan Opening',
    'd2d4 g8f6 c2c4 e7e6 g2g3 d7d5': 'Catalan Opening',
    'd2d4 g8f6 c2c4 g7g6': "King's Indian / Grünfeld",
    'd2d4 g8f6 c2c4 g7g6 b1c3 f8g7': "King's Indian Defense",
    'd2d4 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6': "King's Indian Defense",
    'd2d4 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6 g1f3 e8g8': "King's Indian: Classical",
    'd2d4 g8f6 c2c4 g7g6 b1c3 d7d5': 'Grünfeld Defense',
    'd2d4 g8f6 c2c4 g7g6 b1c3 d7d5 c4d5 g8d5': 'Grünfeld: Exchange',
    'd2d4 g8f6 c2c4 e7e6 g1f3 f8b4': 'Bogo-Indian Defense',
    'd2d4 g8f6 c2c4 c7c5 d4d5': 'Benoni Defense',
    'd2d4 g8f6 c2c4 c7c5 d4d5 e7e6': 'Modern Benoni',
    'd2d4 f7f5 c2c4': 'Dutch Defense',
    'd2d4 f7f5 c2c4 g8f6': 'Dutch Defense',
    'd2d4 f7f5 g2g3': 'Dutch: Leningrad setup',
    'd2d4 d7d5 g1f3 g8f6 c2c4': "Queen's Gambit",
    'g1f3 d7d5 c2c4': 'Réti: Queen\'s Gambit',
    'c2c4 e7e5 b1c3': 'English Opening',
    'c2c4 e7e5 b1c3 g8f6': 'English: Four Knights',
    'e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5a4 g8f6 e1g1 f8e7 f1e1 b7b5 a4b3 d7d6 c2c3 e8g8 h2h3': 'Ruy Lopez: Closed',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6 c1g5': 'Sicilian Najdorf: Main Line',
    'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6 f1e2': 'Sicilian Najdorf: Opocensky',
    'd2d4 g8f6 c2c4 e7e6 b1c3 f8b4 e2e3': 'Nimzo-Indian: Rubinstein'
  };

  let host = null;
  let shadow = null;
  let flipped = false;
  let revision = -1;
  let settings = Object.assign({}, DEFAULT_SETTINGS);
  let panelOpen = false;
  let saveTimer = null;
  let saveVersion = 0;
  let outsideBound = false;
  let lastMoves = [];
  let lastTurn = null;
  let lastPlayer = null; // 'w' or 'b' only when explicitly detected
  let lastFen = null;
  let lastAnalysis = null;
  let opacityTarget = 1; // which PV line the opacity shortcut edits (Alt+1/2/3)
  let toastTimer = null;

  function ensureHost() {
    if (host && host.isConnected && shadow) return;
    const existing = document.getElementById(HOST_ID);
    if (existing && existing.shadowRoot) {
      host = existing;
      shadow = existing.shadowRoot;
      return;
    }
    host = document.createElement('div');
    host.id = HOST_ID;
    Object.assign(host.style, {
      position: 'fixed', left: '0', top: '0', width: '0', height: '0',
      display: 'block', pointerEvents: 'none', zIndex: '2147483647', overflow: 'visible'
    });
    shadow = host.attachShadow({ mode: 'open' });
    const doc = new DOMParser().parseFromString(MARKUP, 'text/html');
    shadow.append(...Array.from(doc.head.childNodes), ...Array.from(doc.body.childNodes));
    (document.body || document.documentElement).appendChild(host);
    bindControls();
    loadSettings();
    place();
  }

  function $(id) { return shadow.getElementById(id); }

  function setStatus(text) {
    const node = $('status');
    if (node) node.textContent = text || '';
  }

  // "Tal mode" and "Tal randomness" only make sense for the Tal personality.
  // Tal randomness would make a positional style (Petrosian, Capablanca)
  // play random moves, and Tal mode is always active in this edition, so
  // showing them for another style is misleading. Hide them instead.
  const STYLE_NOTES = {
    tal: '',
    morphy: 'Tal mode and Tal randomness are hidden - they only apply to the Tal personality.',
    capablanca: 'Tal mode and Tal randomness are hidden - they only apply to the Tal personality.',
    fischer: 'Tal mode and Tal randomness are hidden - they only apply to the Tal personality.',
    petrosian: 'Tal mode and Tal randomness are hidden - they only apply to the Tal personality.',
    troll: 'The Troll taunts on your blunders, your greed and his own flashiness. TrollTalk mutes him. Tal mode and Tal randomness do not apply.'
  };

  function applyStyleVisibility() {
    const isTal = settings.style === 'tal';
    // Full human mode: engine knobs are hidden, only the strength slider
    // and one arrow remain - people do not have depth or hash settings.
    $('panel').classList.toggle('human', settings.style === 'human');
    ['talMode', 'talRandom'].forEach((id) => {
      const label = id === 'talMode' ? 'talMode' : 'talRandom';
      const input = $(id);
      const box = input && input.closest ? input.closest('.toggle') : null;
      if (box) box.classList.toggle('hidden', !isTal);
      if (input) input.disabled = !isTal;
    });
    const isTroll = settings.style === 'troll';
    const trollInput = $('trollTalk');
    const trollBox = trollInput && trollInput.closest ? trollInput.closest('.toggle') : null;
    if (trollBox) trollBox.classList.toggle('hidden', !isTroll);
    if (trollInput) trollInput.disabled = !isTroll;
    const note = $('styleNote');
    if (note) note.textContent = STYLE_NOTES[settings.style] || '';
  }

  // The strength slider talks like a sparring partner, not a number.
  function humanStrengthLabel(v) {
    if (v <= 20) return { name: 'Beginner', desc: 'Hangs pieces, misses tactics, slow to spot danger.' };
    if (v <= 40) return { name: 'Club player', desc: 'Solid openings, occasional tactical slips.' };
    if (v <= 60) return { name: 'Strong amateur', desc: 'Good plans, small human inaccuracies.' };
    if (v <= 80) return { name: 'Expert', desc: 'Sharp and principled, only tiny mistakes.' };
    return { name: 'Master', desc: 'Near-perfect play, human but relentless.' };
  }

  function syncForm() {
    const isDepth = settings.searchMode === 'depth';
    $('movetime').value = settings.movetime;
    $('depth').value = settings.depth;
    $('hash').value = settings.hash;
    $('threads').value = settings.threads;
    $('multiPv').value = settings.multiPv;
    $('lineOpacity1').value = settings.lineOpacity1;
    $('lineOpacity2').value = settings.lineOpacity2;
    $('lineOpacity3').value = settings.lineOpacity3;
    $('useBook').checked = !!settings.useBook;
    $('talMode').checked = !!settings.talMode;
    $('talRandom').checked = !!settings.talRandom;
    $('trollTalk').checked = !!settings.trollTalk;
    $('ponder').checked = !!settings.ponder;
    $('style').value = settings.style;
    applyStyleVisibility();
    $('movetimeVal').textContent = settings.movetime + ' ms';
    $('depthVal').textContent = String(settings.depth);
    $('hashVal').textContent = settings.hash + ' MB';
    $('threadsVal').textContent = String(settings.threads);
    $('multiPvVal').textContent = String(settings.multiPv);
    $('opacity1Val').textContent = settings.lineOpacity1 + '%';
    $('opacity2Val').textContent = settings.lineOpacity2 + '%';
    $('opacity3Val').textContent = settings.lineOpacity3 + '%';
    $('humanStrength').value = settings.humanStrength;
    const hs = humanStrengthLabel(settings.humanStrength);
    $('humanStrengthVal').textContent = hs.name;
    const hsNote = $('humanStrengthNote');
    if (hsNote) hsNote.textContent = hs.desc;
    $('modeVal').textContent = isDepth ? 'Fixed depth' : 'Time';
    $('modeTime').classList.toggle('active', !isDepth);
    $('modeDepth').classList.toggle('active', isDepth);
    $('movetimeRow').classList.toggle('disabled', isDepth);
    $('depthRow').classList.toggle('disabled', !isDepth);
  }

  function readForm() {
    const isTal = settings.style === 'tal';
    const isHuman = $('style').value === 'human';
    const isTroll = $('style').value === 'troll';
    return {
      // Full human mode: the engine knobs are decided for you, the way a
      // person has no depth or hash to configure. Only strength is yours.
      searchMode: isHuman ? 'time' : settings.searchMode,
      movetime: isHuman ? 800 : Number($('movetime').value),
      depth: isHuman ? 12 : Number($('depth').value),
      hash: isHuman ? 128 : Number($('hash').value),
      threads: isHuman ? 1 : Number($('threads').value),
      multiPv: isHuman ? 1 : Number($('multiPv').value),
      lineOpacity1: Number($('lineOpacity1').value),
      lineOpacity2: Number($('lineOpacity2').value),
      lineOpacity3: Number($('lineOpacity3').value),
      useBook: isHuman ? true : $('useBook').checked,
      // Tal-only switches are forced off for the other personalities.
      talMode: isTal ? $('talMode').checked : true,
      talRandom: isTal ? $('talRandom').checked : false,
      ponder: isHuman ? true : $('ponder').checked,
      style: $('style').value,
      humanStrength: Number($('humanStrength').value),
      trollTalk: isTroll ? $('trollTalk').checked : true
    };
  }

  function closePanel() {
    panelOpen = false;
    if (shadow) $('panel').classList.add('hidden');
  }

  function queueAutoSave(patch = null, delay = 350) {
    settings = Object.assign({}, readForm(), patch || {});
    syncForm();
    if (saveTimer) clearTimeout(saveTimer);
    setStatus('Saving…');
    saveTimer = setTimeout(() => {
      saveTimer = null;
      void persistSettings();
    }, delay);
  }

  async function persistSettings() {
    const version = ++saveVersion;
    const next = Object.assign({}, readForm());
    settings = next;
    try {
      const response = await browser.runtime.sendMessage({ type: 'saveSettings', settings: next });
      if (version !== saveVersion) return;
      if (response && response.settings) settings = response.settings;
      syncForm();
      const state = window.OpenTalBoard && window.OpenTalBoard.current ? window.OpenTalBoard.current() : null;
      setStatus(requestAnalysis(state, true) ? 'Saved. Re-analysing…' : 'Saved. No board detected.');
    } catch (error) {
      if (version !== saveVersion) return;
      setStatus('Could not save settings.');
    }
  }

  function bindControls() {
    $('gear').addEventListener('click', (event) => {
      event.stopPropagation();
      panelOpen = !panelOpen;
      $('panel').classList.toggle('hidden', !panelOpen);
      if (!panelOpen) setStatus('');
    });

    $('modeTime').addEventListener('click', () => {
      queueAutoSave({ searchMode: 'time' }, 0);
    });
    $('modeDepth').addEventListener('click', () => {
      queueAutoSave({ searchMode: 'depth' }, 0);
    });

    ['movetime', 'depth', 'hash', 'threads', 'multiPv', 'lineOpacity1', 'lineOpacity2', 'lineOpacity3', 'humanStrength'].forEach((id) => {
      $(id).addEventListener('input', () => queueAutoSave(null, 400));
      $(id).addEventListener('change', () => queueAutoSave(null, 0));
    });

    ['useBook', 'talMode', 'talRandom', 'trollTalk', 'ponder', 'style'].forEach((id) => {
      $(id).addEventListener('change', () => queueAutoSave(null, 0));
    });

    $('reset').addEventListener('click', () => {
      settings = Object.assign({}, DEFAULT_SETTINGS);
      syncForm();
      queueAutoSave(null, 0);
    });

    if (!outsideBound) {
      document.addEventListener('pointerdown', (event) => {
        if (!panelOpen || !shadow || !host || !host.isConnected) return;
        const path = event.composedPath ? event.composedPath() : [];
        const panel = $('panel');
        const gear = $('gear');
        if ((panel && path.includes(panel)) || (gear && path.includes(gear))) return;
        closePanel();
      }, true);
      outsideBound = true;
    }
  }

  async function loadSettings() {
    try {
      const response = await browser.runtime.sendMessage({ type: 'getSettings' });
      if (response && response.settings) settings = Object.assign({}, DEFAULT_SETTINGS, response.settings);
      if (response && response.lastError && panelOpen) setStatus(response.lastError);
    } catch (error) { /* use defaults */ }
    syncForm();
  }

  function findBoardElementFallback() {
    const selectors = [
      'wc-chess-board', 'chess-board', 'cg-board',
      '#board-single', '#board', '.board-layout-main', '.board'
    ];
    let best = null;
    let bestArea = 0;
    for (const sel of selectors) {
      try {
        document.querySelectorAll(sel).forEach((el) => {
          if (!el || !el.isConnected) return;
          const rect = el.getBoundingClientRect();
          const area = rect.width * rect.height;
          if (rect.width >= 80 && rect.height >= 80 && area >= bestArea) {
            best = el;
            bestArea = area;
          }
        });
      } catch (e) { /* ignore */ }
    }
    if (best) return best;
    for (const sel of selectors) {
      try {
        const el = document.querySelector(sel);
        if (el && el.isConnected) return el;
      } catch (e) { /* ignore */ }
    }
    return null;
  }

  let placeQueued = false;
  let placeTimer = null;
  function place() {
    ensureHost();
    if (!host) return;
    const state = window.OpenTalBoard && window.OpenTalBoard.current ? window.OpenTalBoard.current() : null;
    let element = state && state.board;
    if (!element || !element.isConnected || element.getBoundingClientRect().width < 80) {
      element = findBoardElementFallback();
    }
    window.OpenTalDebug = window.OpenTalDebug || {};
    window.OpenTalDebug.placeElement = element ? (element.tagName || element.nodeName || 'node') : null;
    if (!element || !element.isConnected) {
      if (!placeTimer) placeTimer = setTimeout(() => { placeTimer = null; place(); }, 250);
      return;
    }
    const rect = element.getBoundingClientRect();
    if (rect.width <= 0 || rect.height <= 0) {
      if (!placeTimer) placeTimer = setTimeout(() => { placeTimer = null; place(); }, 250);
      return;
    }
    if (placeTimer) { clearTimeout(placeTimer); placeTimer = null; }
    host.style.left = Math.round(rect.left) + 'px';
    host.style.top = Math.round(rect.top) + 'px';
    host.style.width = Math.round(rect.width) + 'px';
    host.style.height = Math.round(rect.height) + 'px';
    window.OpenTalDebug.hostRect = { left: rect.left, top: rect.top, width: rect.width, height: rect.height };
  }
  function schedulePlace() {
    if (placeQueued) return;
    placeQueued = true;
    requestAnimationFrame(() => {
      placeQueued = false;
      place();
    });
  }
  setInterval(place, 1000);

  function squareCentre(square) {
    const file = square.charCodeAt(0) - 97;
    const rank = Number(square[1]) - 1;
    const state = window.OpenTalBoard && window.OpenTalBoard.current ? window.OpenTalBoard.current() : null;
    const isFlipped = state && typeof state.flipped === 'boolean' ? state.flipped : flipped;
    return isFlipped
      ? { x: 7 - file + 0.5, y: rank + 0.5 }
      : { x: file + 0.5, y: 7 - rank + 0.5 };
  }

  function formatScore(line) {
    if (!line) return '';
    if (line.mate != null) return 'M' + Math.abs(line.mate);
    if (line.score != null) return (line.score >= 0 ? '+' : '') + (line.score / 100).toFixed(2);
    return 'book';
  }

  function openingName(moves, bestMove) {
    const base = Array.isArray(moves) ? moves.filter(Boolean) : [];
    const seqs = [];
    if (bestMove && /^[a-h][1-8][a-h][1-8][qrbn]?$/.test(bestMove)) seqs.push(base.concat([bestMove]));
    seqs.push(base);
    for (const seq of seqs) {
      for (let len = seq.length; len >= 0; len--) {
        const key = seq.slice(0, len).join(' ');
        if (Object.prototype.hasOwnProperty.call(OPENINGS, key)) return OPENINGS[key];
      }
    }
    return null;
  }

  function clear() {
    if (!shadow) return;
    const arrows = $('arrows');
    const lines = $('lines');
    if (arrows) arrows.replaceChildren();
    if (lines) { lines.replaceChildren(); lines.classList.add('hidden'); }
  }

  function drawArrow(svgGroup, move, rank) {
    const match = /^([a-h][1-8])([a-h][1-8])([qrbn])?$/.exec(move || '');
    if (!match) return false;
    const cls = 'pv' + rank;
    const opacitySetting = Number(settings['lineOpacity' + rank]);
    const opacity = Math.max(0, Math.min(100, Number.isFinite(opacitySetting) ? opacitySetting : 100)) / 100;
    const from = squareCentre(match[1]);
    const to = squareCentre(match[2]);
    const dx = to.x - from.x;
    const dy = to.y - from.y;
    const length = Math.hypot(dx, dy) || 1;
    const ux = dx / length, uy = dy / length;
    const px = -uy, py = ux;
    const headLen = rank === 1 ? 0.30 : 0.26;
    const headWidth = rank === 1 ? 0.17 : 0.14;
    const shaftWidth = rank === 1 ? 0.15 : 0.12;
    const tipX = to.x - ux * 0.06;
    const tipY = to.y - uy * 0.06;
    const baseX = tipX - ux * headLen;
    const baseY = tipY - uy * headLen;
    const ns = 'http://www.w3.org/2000/svg';

    const shaft = document.createElementNS(ns, 'line');
    shaft.setAttribute('class', 'pv-arrow ' + cls);
    shaft.setAttribute('x1', from.x);
    shaft.setAttribute('y1', from.y);
    shaft.setAttribute('x2', baseX);
    shaft.setAttribute('y2', baseY);
    shaft.setAttribute('stroke-width', String(shaftWidth));
    shaft.setAttribute('style', 'opacity: ' + opacity + '; stroke-opacity: ' + opacity);
    svgGroup.appendChild(shaft);

    const head = document.createElementNS(ns, 'polygon');
    head.setAttribute('class', cls);
    head.setAttribute('points', [
      tipX, tipY,
      baseX + px * headWidth, baseY + py * headWidth,
      baseX - px * headWidth, baseY - py * headWidth
    ].join(' '));
    head.setAttribute('style', 'opacity: ' + opacity + '; fill-opacity: ' + opacity);
    svgGroup.appendChild(head);
    return true;
  }

  function draw(result) {
    try {
      ensureHost();
      window.OpenTalDebug = window.OpenTalDebug || {};
      window.OpenTalDebug.lastResult = result;
      window.OpenTalDebug.lastDrawAt = Date.now();
      lastAnalysis = result || null;
      clear();

      // The engine analysed lastFen using lastFen's own side-to-move field.
      // If that disagrees with lastTurn (whose turn the board detector thinks
      // it is), the result is for the wrong side - drawing it would show the
      // opponent's best move on your turn. Skip instead.
      const fenTurn = lastFen ? String(lastFen).split(' ')[1] : null;
      if (fenTurn && lastTurn && fenTurn !== lastTurn) {
        console.log('[OpenTal] draw skipped: fen side-to-move mismatch', fenTurn, lastTurn);
        setStatus('Position out of sync - waiting for next move');
        return;
      }

      const best = result && result.bestmove != null ? String(result.bestmove) : '';
      const hasLines = result && result.lines && Array.isArray(result.lines) && result.lines.length > 0;
      // Full human mode: a single arrow for the move the Human actually
      // chose, not the machine's top line - like watching someone think.
      // The Troll gets the same treatment: it searches 3 candidate lines
      // internally (it needs alternatives to pick the annoying one), but
      // those are machinery, not analysis - the arrow shows the move the
      // Troll actually played, and the Lines slider stays meaningless for
      // it, exactly as it is for the Human.
      const isHuman = settings.style === 'human';
      const isTroll = settings.style === 'troll';
      const candidates = (isHuman || isTroll)
        ? (best ? [{ move: best, score: result.score, mate: result.mate }] : [])
        : (hasLines ? result.lines.slice(0, 3) : (best ? [{ move: best, score: result.score, mate: result.mate }] : []));

      const badge = $('badge');
      if (!candidates.length || !/^([a-h][1-8])([a-h][1-8])/.test(candidates[0].move || best)) {
        const shown = best ? best : '(empty)';
        if (badge) badge.textContent = 'NO MOVE [' + shown + ']';
        place();
        schedulePlace();
        return;
      }

      const arrows = $('arrows');
      const lineBox = $('lines');
      let drawn = 0;
      // draw in reverse so PV1 is on top
      for (let i = candidates.length - 1; i >= 0; i--) {
        if (arrows && drawArrow(arrows, candidates[i].move, i + 1)) drawn++;
      }
      window.OpenTalDebug.lastDrawnArrows = drawn;

      const top = candidates[0];
      const isBook = top.score == null && top.mate == null;
      let label = formatScore(top);
      if (isBook) {
        const opening = openingName(lastMoves, top.move);
        label = opening ? ('book · ' + opening) : 'book';
      }
      const sideName = lastTurn === 'w' ? 'White' : (lastTurn === 'b' ? 'Black' : '');
      const mine = (lastPlayer === 'w' || lastPlayer === 'b') && lastPlayer === lastTurn ? ' (you)' : '';
      if (badge) badge.textContent = top.move + ' · ' + label + (sideName ? ' · ' + sideName + ' to move' + mine : '');

      if (candidates.length > 1 && lineBox) {
        candidates.forEach((line, index) => {
          const chip = document.createElement('span');
          chip.className = 'chip pv' + (index + 1);
          chip.textContent = (index + 1) + '. ' + line.move + ' ' + formatScore(line);
          lineBox.appendChild(chip);
        });
        lineBox.classList.remove('hidden');
      }

      setStatus(panelOpen ? 'Ready.' : ($('status') ? $('status').textContent : ''));
      place();
      schedulePlace();
      requestAnimationFrame(place);
      setTimeout(place, 120);
    } catch (e) {
      console.log('[OpenTal] draw error', e);
      try { if ($('badge')) $('badge').textContent = 'Draw error'; } catch (e2) {}
    }
  }

  let inFlightFen = null;
  let responseTimer = null;

  function clearResponseTimeout() {
    if (responseTimer) clearTimeout(responseTimer);
    responseTimer = null;
  }

  function armResponseTimeout(state) {
    clearResponseTimeout();
    const expectedRevision = state.revision;
    const expectedFen = state.fen;
    const timeout = settings.searchMode === 'depth'
      ? 35000
      : Math.max(5000, (Number(settings.movetime) || 250) + 5000);
    responseTimer = setTimeout(() => {
      responseTimer = null;
      if (expectedRevision !== revision) return;
      const current = window.OpenTalBoard && window.OpenTalBoard.current ? window.OpenTalBoard.current() : null;
      if (!current || current.fen !== expectedFen) return;
      setStatus(panelOpen ? 'No analysis response. Retrying…' : ($('status') ? $('status').textContent : ''));
      requestAnalysis(current, true);
    }, timeout);
  }

  function requestAnalysis(state, force) {
    if (!state || !state.fen) return false;
    ensureHost();
    // A search for this exact position is already running - don't queue a
    // duplicate. Settings saves pass force=true because the same position must
    // be searched again with the new settings.
    if (!force && inFlightFen === state.fen) return false;
    inFlightFen = state.fen;
    $('badge').textContent = '…';
    armResponseTimeout(state);
    browser.runtime.sendMessage({
      type: 'analyse',
      fen: state.fen,
      moves: Array.isArray(state.moves) ? state.moves : [],
      revision: state.revision,
      movetime: settings.movetime,
      searchMode: settings.searchMode,
      depth: settings.depth,
      style: settings.style
    }).then(() => {
      inFlightFen = null;
    }).catch((error) => {
      inFlightFen = null;
      clearResponseTimeout();
      $('badge').textContent = 'Bridge unavailable';
      console.log('[OpenTal] send failed', error);
      scheduleRetry(1500);
    });
    return true;
  }

  let retryTimer = null;
  function scheduleRetry(delay) {
    if (retryTimer) clearTimeout(retryTimer);
    retryTimer = setTimeout(() => {
      retryTimer = null;
      const state = window.OpenTalBoard && window.OpenTalBoard.current ? window.OpenTalBoard.current() : null;
      if (state && state.fen) requestAnalysis(state);
    }, typeof delay === 'number' ? delay : 1200);
  }

  browser.runtime.onMessage.addListener((msg) => {
    if (msg.type === 'analysis') {
      // Only the result for the CURRENT position may be drawn. The native
      // host can still deliver a result for the previous position after the
      // opponent has moved; accepting it left the old arrow on the board.
      if (msg.revision != null && msg.revision !== revision) return;
      clearResponseTimeout();
      console.log('[OpenTal] analysis', msg);
      draw(msg);
    } else if (msg.type === 'error') {
      if (msg.revision != null && msg.revision !== revision) return;
      // A superseded/cancelled request is normal when the board changes mid-
      // search; never surface it as a failure or trigger a retry.
      if (msg.message === 'superseded') {
        console.log('[OpenTal] superseded (ignored)', msg);
        return;
      }
      console.log('[OpenTal] error', msg);
      clearResponseTimeout();
      ensureHost();
      clear();
      $('badge').textContent = (msg.message || 'error').slice(0, 48);
      setStatus(panelOpen ? ('Retrying… ' + (msg.message || 'error')) : $('status').textContent);
      scheduleRetry(1500);
    }
  });

  window.OpenTalBoard.start((state) => {
    revision = state.revision;
    flipped = !!state.flipped;
    lastTurn = state.turn || (state.fen ? state.fen.split(' ')[1] : null);
    if (state.player === 'w' || state.player === 'b') lastPlayer = state.player;
    lastFen = state.fen || null;
    lastMoves = Array.isArray(state.moves) ? state.moves.slice() : [];
    lastAnalysis = null;
    ensureHost();
    if (retryTimer) { clearTimeout(retryTimer); retryTimer = null; }
    clearResponseTimeout();
    window.OpenTalDebug = window.OpenTalDebug || {};
    window.OpenTalDebug.lastSentFen = state.fen;
    window.OpenTalDebug.lastMoves = lastMoves.slice();
    window.OpenTalDebug.lastPlayer = lastPlayer;
    window.OpenTalDebug.lastState = state;
    console.log('[OpenTal] state', state.source, 'turn', lastTurn, 'player', lastPlayer, 'flipped', state.flipped, state.fen, 'moves', lastMoves.length);
    place();
    // Drop the previous position's arrows immediately. Waiting for the new
    // search to finish left the old line drawn over the new position, which
    // read as "the engine is still showing the opponent's move".
    clear();
    requestAnalysis(state);
  });

  // ---- Keyboard shortcuts -------------------------------------------------
  // Alt+Up / Alt+Down        human strength (level) -5 / +5, range 0-100
  // Alt+Shift+Up / Down      opacity of the selected arrow line -5 / +5
  // Alt+1 / Alt+2 / Alt+3    choose which line the opacity keys edit
  //
  // Matched on event.code so OS layout characters cannot break them (on macOS
  // Option+digit types characters like ... instead of 1/2/3). Only active
  // while the overlay is up (a board was detected). Handled combinations are
  // consumed with preventDefault + stopPropagation so site keys (lichess
  // arrow-key navigation, ...) never see them. Ctrl/Cmd combinations and
  // typing in text fields are always left alone. Alt+Left/Right is
  // deliberately unused: Linux Firefox binds it to back/forward, so the
  // overlay would silently lose those keys there.

  const TEXT_INPUT_TYPES = ['text', 'search', 'url', 'email', 'tel', 'password', 'number'];

  function isEditableTarget(target) {
    if (!target) return false;
    if (target.isContentEditable) return true;
    const tag = (target.tagName || '').toUpperCase();
    if (tag === 'TEXTAREA' || tag === 'SELECT') return true;
    if (tag === 'INPUT') return TEXT_INPUT_TYPES.indexOf((target.type || '').toLowerCase()) !== -1;
    return false;
  }

  function showToast(text) {
    if (!shadow) return;
    const node = $('toast');
    if (!node) return;
    node.textContent = text;
    node.classList.add('show');
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(() => {
      toastTimer = null;
      node.classList.remove('show');
    }, 1400);
  }

  function onOverlayKeydown(event) {
    if (!event.altKey || event.ctrlKey || event.metaKey) return;
    if (!host || !host.isConnected || !shadow) return;
    if (isEditableTarget(event.target)) return;
    const code = event.code || '';
    const isUp = code === 'ArrowUp';
    const isDown = code === 'ArrowDown';
    const isLine = code === 'Digit1' || code === 'Digit2' || code === 'Digit3';
    if (!isUp && !isDown && !isLine) return;

    // This combination belongs to the overlay - consume it fully.
    event.preventDefault();
    event.stopPropagation();

    if (isLine) {
      opacityTarget = Number(code.charAt(code.length - 1));
      const drawn = Number(settings.multiPv) || 1;
      showToast('Arrow opacity target: PV' + opacityTarget +
        (opacityTarget > drawn ? ' · raise Lines to show it' : ''));
      return;
    }

    const direction = isUp ? 1 : -1;

    if (event.shiftKey) {
      const key = 'lineOpacity' + opacityTarget;
      const current = Number(settings[key]);
      const base = Number.isFinite(current) ? current : 100;
      const next = Math.max(0, Math.min(100, base + direction * 5));
      if (next === base) {
        showToast('PV' + opacityTarget + ' opacity already ' + base + '%' + (direction > 0 ? ' (max)' : ' (min)'));
        return;
      }
      queueAutoSave({ [key]: next }, 400);
      // Redraw the arrows at the new opacity immediately; saving and
      // re-analysis follow after the debounce, but the eye wants feedback now.
      if (lastAnalysis) draw(lastAnalysis);
      showToast('PV' + opacityTarget + ' opacity: ' + next + '%');
      return;
    }

    const current = Number(settings.humanStrength);
    const base = Number.isFinite(current) ? current : DEFAULT_SETTINGS.humanStrength;
    const next = Math.max(0, Math.min(100, base + direction * 5));
    if (next === base) {
      showToast('Strength already ' + base + (direction > 0 ? ' (max)' : ' (min)'));
      return;
    }
    queueAutoSave({ humanStrength: next }, 400);
    const styleNote = settings.style === 'human' ? '' : ' · used by The Human style';
    showToast('Strength: ' + humanStrengthLabel(next).name + ' · ' + next + styleNote);
  }

  window.addEventListener('keydown', onOverlayKeydown, true);

  window.addEventListener('resize', schedulePlace);
  window.addEventListener('scroll', schedulePlace, true);
})();
