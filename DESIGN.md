---
name: neoul
description: Guitar tone engine and practice room in one Windows app, in a charcoal-and-cream palette with coloured LED state lighting.
colors:
  ground: "#1b1d21"
  surface: "#23262b"
  raised: "#2a2d33"
  line: "#34373e"
  line-strong: "#4a4d55"
  ink: "#ece7dc"
  ink-2: "#b9b4a7"
  ink-3: "#9b968c"
  cream: "#eadfbf"
  on-cream: "#1b1d21"
  led-amber: "#e8892f"
  led-off: "#48505e"
  copper: "#c8643a"
  danger-ink: "#e58a6a"
  meter-ok: "#9cc3a0"
  warning: "#e8b04b"
  verdict-ok: "#5fbf86"
  verdict-miss: "#e5584d"
  ground-light: "#f1eee7"
  surface-light: "#f7f5f0"
  raised-light: "#e9e5dc"
  line-light: "#d3cdc0"
  line-strong-light: "#b9b2a3"
  ink-light: "#1e2126"
  ink-2-light: "#55595f"
  ink-3-light: "#67635a"
  selection-light: "#23262b"
  copper-light: "#b5532b"
  led-off-light: "#c4bdb0"
  pedal-body: "#27282b"
  pedal-label: "#b9b4a7"
typography:
  display:
    fontFamily: "Segoe UI, Malgun Gothic, sans-serif"
    fontSize: "clamp(26px, 5vw, 57px)"
    fontWeight: 700
    lineHeight: 1.05
    letterSpacing: "-0.035em"
  headline:
    fontFamily: "Segoe UI, Malgun Gothic, sans-serif"
    fontSize: "32px"
    fontWeight: 700
    lineHeight: 1.05
    letterSpacing: "-0.035em"
  title:
    fontFamily: "Segoe UI, Malgun Gothic, sans-serif"
    fontSize: "22px"
    fontWeight: 700
    lineHeight: 1.1
  body:
    fontFamily: "Segoe UI, Malgun Gothic, sans-serif"
    fontSize: "14px"
    fontWeight: 400
    lineHeight: 1.45
    fontFeature: "tnum"
  label:
    fontFamily: "Segoe UI, Malgun Gothic, sans-serif"
    fontSize: "12px"
    fontWeight: 600
    lineHeight: 1.4
rounded:
  control: "8px"
  pedal: "10px"
  card: "12px"
  pill: "999px"
spacing:
  xs: "8px"
  sm: "12px"
  md: "16px"
  lg: "20px"
  page-gutter: "24px"
components:
  button:
    backgroundColor: "{colors.raised}"
    textColor: "{colors.ink}"
    rounded: "{rounded.control}"
    padding: "0 12px"
    height: "36px"
  button-active:
    backgroundColor: "{colors.cream}"
    textColor: "{colors.on-cream}"
    rounded: "{rounded.control}"
  button-header:
    backgroundColor: "transparent"
    textColor: "{colors.ink}"
    rounded: "{rounded.pill}"
    padding: "0 14px"
    height: "32px"
  button-panic:
    backgroundColor: "{colors.copper}"
    textColor: "#fff8ef"
    rounded: "{rounded.pill}"
    padding: "0 14px"
    height: "32px"
  surface-card:
    backgroundColor: "{colors.surface}"
    rounded: "{rounded.card}"
    padding: "20px"
  scene-pad:
    backgroundColor: "{colors.surface}"
    textColor: "{colors.ink}"
    rounded: "{rounded.control}"
    padding: "14px"
    height: "120px"
  pedal:
    backgroundColor: "{colors.pedal-body}"
    textColor: "{colors.ink}"
    rounded: "{rounded.pedal}"
    padding: "8px"
    height: "232px"
  nav-tab:
    backgroundColor: "transparent"
    textColor: "{colors.ink-2}"
    rounded: "{rounded.control}"
    padding: "0 12px"
    height: "36px"
  input:
    backgroundColor: "{colors.raised}"
    textColor: "{colors.ink}"
    rounded: "{rounded.control}"
    padding: "0 12px"
    height: "36px"
  dialog:
    backgroundColor: "{colors.surface}"
    textColor: "{colors.ink}"
    rounded: "{rounded.card}"
    padding: "20px"
---

# Design System: neoul

## Overview

**Creative North Star: "The Amp in the Dark Room"**

neoul is a home rig on a desk: a charcoal room, cream ink, and small coloured LEDs that say what is on. The palette was rebuilt (2026-11-30) over an unchanged layout; the arrangement of the main window (header, practice strip, preset title, scene pad grid, pedalboard) and of the practice room (practice list first, then the studio) is the incumbent one and stays. What the system owns is ground, surface, hairline, ink, the cream selection, and the LED lighting of state.

Dark is the base palette. Light (a warm bone ground) follows Windows through `prefers-color-scheme`; the main window can override it from 도구 > 화면 밝기 (자동·밝게·어둡게), stored in `localStorage['neoul-theme']` and applied as `data-theme` on the root before first paint. The practice room runs in a separate WebView with no shared storage, so it follows Windows only. Two kinds of object stay dark in both themes: the photographed pedal faces and the fretboard drawing. They are physical things in the room, not chrome.

Density is desk-distance: 14px body, 36px controls, 8 to 20px gaps. Colour fields are flat; divisions are 1px hairlines; the only glow in the chrome is state lighting.

Decided (user, 2026-12-01): icons are drawn, never typed. The main window carries an inline SVG sprite (close, prev, next, up, down, left, right, more) in the practice room's stroke style (24px viewBox, 1.8 stroke, round caps, 18px on buttons); text glyphs such as ×, ↑/↓, ‹ ›, ←/→ and ⋯ are not used as icons. The small bank line above the preset title is gone because the 뱅크 select beside it already names the bank; above the title only an active setlist name appears, since nothing else on the 연주 view shows it.

**Key Characteristics:**
- Charcoal ground, one fixed neutral ramp, flat fields, 1px hairlines.
- Cream is both the ink tone and the selection (in light theme the selection inverts to charcoal fill with cream text).
- On/off is a coloured LED per pedal, scene and block: glowing when on, `led-off` when off.
- One type family, "Segoe UI","Malgun Gothic", bold for titles.
- Pedal photos and the fretboard are dark objects in both themes.

## Colors

A warm charcoal ramp with cream ink, an amber LED for live state, copper for danger, and per-object paint colours that the user's pedals and scenes bring in.

### Primary
- **Cream Ink** (cream): the selection colour. Active tabs and toggles (`aria-pressed`), the primary button, the current preset tile's ring, the metronome's lit beat, the practice room's accent (selected list row text, primary button, current tab note, target note on the fretboard), and the wordmark. In light theme the selection role flips to Charcoal (selection-light) with cream text.

### Secondary
- **Amber LED** (led-amber): the default live-state light when an object has no colour of its own: the tuner needle, drag-drop outline on the pedalboard, and the fallback LED colour.
- **Copper** (copper / copper-light): danger and alarm. 패닉, an engaged mute, `.alarm` states. White-cream text (#fff8ef) on copper fill. Danger text uses Danger Ink (danger-ink).

### Tertiary
- **Object paint** (per pedal `--pedal`, per scene `--slot`, set from data): each pedal, scene pad and chain block carries its own colour. It tints the pad (8% fill, 29% border at rest; scene pads 14% / 58%), lights the LED, and becomes the border of a lit pedal. These colours belong to the user's objects, not to the token set; never replace them with a single accent.
- **Pedal type light** (one-screen window only, decided by the user, 2026-12-01): on the signal path and in its editor a lit pedal glows in the colour of its kind, not its own: 게이트 #5fd3c6, 컴프 #6ea8ff, 드라이브 #ff9a3c (every drive and boost), 공간계 #b48cff (modulation, delay, reverb, sai, gyeol, narae), 앰프 #f2c75c. Hue says the kind; on versus off is told by brightness alone. Scenes keep their own LED colours.
- **Verdicts** (practice room only): verdict-ok green, verdict-miss red, warning amber, each with its own surface and border tint in both themes. They always travel with an icon and a word.
- **Meter Green** (meter-ok): input level meters and the tuner's in-tune zone in the main window.

### Neutral
- **Charcoal Ground** (ground / ground-light bone): the page and the sticky header.
- **Surface** (surface / surface-light): cards, dialogs, the practice room's panels.
- **Raised** (raised / raised-light): controls at rest.
- **Hairline** (line / line-light) and **Strong Hairline** (line-strong / line-strong-light): every division; strong for control borders and the setlist rule.
- **Ink ramp** (ink, ink-2, ink-3 and their light pairs): primary text, secondary labels and param names, muted meta. ink-3 is the lightest text tone allowed and still reads as body-legible on surface in both themes (dark 5.16:1).
- **LED Off** (led-off / led-off-light): the dimmed LED, idle metronome beats, off switches, unlit meter cells. On pedals the dark led-off is pinned in both themes.

### Named Rules
**The Lit Object Rule.** State is shown by light on the object, in the object's own colour: the LED glows (`0 0 8px` at 66% of its colour) when on and falls to `led-off` when off; a lit pedal's border takes its colour; a live scene pad gets a 1px colour ring plus a 14px glow at 35%. The current preset tile lights in cream. Nothing else in the chrome glows.

**The One Ramp Rule.** Neutrals come only from the ground / surface / raised / line / line-strong / ink ramp of the active theme. Theme switching swaps the ramp; components never hard-code a neutral, except on the dark objects.

**The Dark Object Rule.** Pedal bodies (pedal-body, #55585f border, #ece7dc text, pedal-label knob names, the dark led-off LED, scrims over the face art) and the fretboard keep their dark values in both themes. A dark object never reads a theme token for its own text or unlit LED. The practice room pins the dark tokens inside `.fret-cell` for this reason.

## Typography

**Display Font:** Segoe UI (with Malgun Gothic, sans-serif)
**Body Font:** Segoe UI (with Malgun Gothic, sans-serif)

**Character:** The Windows system pair, one family throughout, Hangul carried by Malgun Gothic. Hierarchy comes from weight (700 for titles) and size, never from a second face. Numerals are tabular everywhere.

### Hierarchy
- **Display** (700, clamp(26px, 5vw, 57px), 1.05, -0.035em): the current preset name on the 연주 view. The tuner note (88px, 700) is the one larger figure.
- **Headline** (700, 32px, 1.05, -0.035em): page titles; the practice room's score title runs 23-32px at weight 670.
- **Title** (700, 22px, 1.1): panel titles in dialogs and sections; 14px bold for minor headings.
- **Body** (400, 14px, 1.45, tabular nums): all controls and text.
- **Label** (600, 12px): param names, meter labels, status lines, scene numbers, practice list group names.

### Named Rules
**The One Family Rule.** "Segoe UI","Malgun Gothic" only, bold for titles (user decision, 2026-11-30). No new typefaces.

## Layout

The layout is the incumbent one and is not part of what this system redesigns (user decision, 2026-11-30). Main window: sticky header (62px min, wordmark, 연주 · 뱅크 · 페달보드 tabs, EG Trainer, 도구, 패닉), content column `min(100% - 48px, 1440px)` with 20px vertical gap. The practice strip is a flat band with a bottom hairline, not a card. Scene pads sit in a 4-column grid (12px gap), 2 columns under 760px. The pedalboard is a row grid of pedals (16px gap, rows 18px apart) linked by 14px hairline connectors; 4 columns under 1050px, 2 under 760px. Param grids are hairline-ruled cells (auto-fit, 150px min).

Practice room: content column `min(1480px, 100% - 2 × clamp(12px, 3.1vw, 48px))`, 56px top bar; the practice picker is a 280px list beside a detail pane, stacking under 640px.

## Elevation & Depth

Flat chrome with tonal layering (ground, surface, raised). Shadow is used only where something is a physical object. Main-window dialogs float without a shadow: a 1px line-strong hairline on surface, over a scrim (`#0c0d10b8` dark, `#1e212666` light).

### Shadow Vocabulary
- **Object lift** (`box-shadow: 0 4px 10px #0007`): pedals only; a knob's cap gets `0 4px 7px #000c` under a 1.5px black bezel.
- **Practice room float** (`box-shadow: 0 18px 48px #000a`): the practice room's floating panels; tooltips `0 7px 22px #0008`. Main-window dialogs do not use these.
- **State glow**: see The Lit Object Rule. Glow is state, not elevation.

### Named Rules
**The Flat Chrome Rule.** Cards, bands, controls, tabs and main-window dialogs have no shadow. Lift belongs to pedals, knobs and the fretboard; a dialog separates by hairline and scrim.

## Shapes

Gently rounded controls (8px), slightly rounder pedals (10px) and cards and dialogs (12px; the practice room's panels use 10px). Header buttons, the practice-strip lead button and the 화면 밝기 choices are pills (999px). LEDs and beats are 7px circles; dials are 28px circles. Borders are 1px everywhere; the only 2px lines are focus outlines and the selected-pedal outline.

## Components

### Buttons
- **Shape:** gently rounded (8px), 36px tall, 1px line-strong border on raised fill.
- **Active / pressed:** cream fill, on-cream text, cream border (light theme: charcoal fill, cream text).
- **Hover / Focus:** border lifts to ink-3; focus is a 2px ink outline at 2px offset. Colour transitions 160ms ease-out; none under reduced motion.
- **Header buttons:** transparent pills, 32px. 패닉 and engaged mute are copper-filled.
- **Practice room:** quiet buttons are transparent with dim text and a hover fill; the primary button is accent-filled, weight 750.

### Navigation
- **Main window, one screen (decided by the user, 2026-12-01: "쿼드코텍스나 힐릭스처럼"):** no tabs. The window reads like a Helix home: a top band (‹ preset badge "1B" + name ›, 저장 only while there are unsaved changes, the live scene in its colour; 튜너 · BPM · 탭 · 클릭 · beat LEDs; 마디 · 설정 · 뮤트 · 패닉), the signal path, the scenes, the selected block's editor, and one foot row (input, 마스터, 프리셋 레벨, meters, looper, loop and click levels).
  - **Signal path:** square 96x96 tiles (10px corners; the user asked for squares, 2026-12-01) joined by 2px line-strong wires in two rows, snaking at the right edge. Each tile is a dark object wearing its pedal's drawn skin (`assets/skins/<key>-b.webp`, a square cut from the right of the drawing: the pedal's flat printed material with its one motif bottom-right, calm top-left) with the pedal's full name written top-left inside it (12px bold, wrapping to two lines at word breaks). Off: the skin at 34% brightness and 30% saturation, a #4a4d55 border, grey name. On: the skin at full brightness, a 2px border and 16px glow in the pedal type light, cream name (charcoal on the light skins: compressor, kst, klt, reverb, sai, narae). Under each block sits only its power switch: a 30px round button with a power icon, lit in the type light when on, dark when bypassed. A slot running something other than its built-in pedal wears that source's skin (decided by the user, 2026-12-05; drawn by GPT image to `assets/skins/gen/BRIEF-sources.md`): a look of its own for a plug-in the player names in the settings file (`pluginLooks`, art in `assets/skins/personal/`), `vst` for any other plug-in, `nam` for every NAM capture; the block writes what is loaded (the plug-in's name or its short label, the capture's name) in small type under the pedal's name. The selected block wears a 2px cream ring at 4px offset. The amp is two low 96x44 blocks, 앰프 A and 앰프 B (source in small text), on parallel lanes that split after the last pedal and merge before 출력, each with its own power switch. Pedals reorder by dragging only (no move buttons): while a block is held, the others slide (180ms) into the places they will take and the held block's landing slot shows it at 60% under a 2px dashed ring in its type colour; letting go elsewhere puts everything back.
  - **Scenes (decided by the user, 2026-12-05: "늘리지 말고 실제 힐릭스나 쿼드코텍스처럼 4x2 배치로", placed between the path and the editor by the user's choice after a corner of the foot row looked cramped):** a 4x2 grid of pads as wide as the path that grow with the window (40px tall at 820, about 95px from 1190, letters 18 to 34px, names 14 to 23px; the user found them far too small on their 1680x1190 window), A to D over E to H, each with its scene-colour LED, letter, one-line name and its number key (1 to 8) as a small key cap at the right. Pads are lit like coloured LED pads, dark-based in both themes like the pedals (decided by the user, 2026-12-05: "안 켜진 씬들은 어두운 색깔, 켜졌을 때 엘이디처럼 밝게", then "동일한 색인데 명도 낮춰서 꺼진 거 켜진 거 구분"): every pad wears its own scene colour. At rest the colour sits at low brightness (a gradient of 30% to 19% colour over near-black), with the name in a 30% tint of warm grey, the letter at 62% colour over cream and the LED at 45% colour; hover raises it to 40% / 27%. The live pad lights up in the same colour at full brightness: a radial fill from a 45%-white highlight top-left through the colour to a darker edge, charcoal lettering (#14151a), a white LED with a halo in the colour, a 1px ring and a 22px glow.
  - **Jack plates (user, 2026-12-05: "입력, 출력 단 이미지가 빈약함"):** 입력 and 출력 are 76x96 dark plates of brushed metal with two screws, the word at the top, a chrome hex-nut jack with a black socket on the signal line, and under it the input channel or "L · R". A 6px signal LED at the top right lights with the level: green from -48 dB, amber from -12 dB, red at clipping. Without an audio device the note reads "장치 없음" in amber.
  - **Editor:** a dark object in both themes with the pedal's wide skin (`<key>-p.webp`, motif at the right) behind it, dimmed with the pedal when off and under a left-to-right scrim so knobs stay legible. Name with a 14px chip in the type light, "kind · model" and a round gear (설정) on the left, the footswitch under them; knobs (decided by the user, 2026-12-01: "메탈릭하고 잘 만들어진 노브") are machined aluminium caps (brushed conic sheen, fine turned rings, a fixed top-left highlight, black bezel) with an engraved dark pointer, and the setting lit as an arc around the cap in the pedal type light (grey while the pedal is off); the mouse wheel turns the knob under the pointer, 2% of its travel per notch whatever the display scaling, 0.5% with Shift, touchpad movement in proportion. With four controls or fewer the panel reads like a pedal face: 84px dials with the name and a 30px value under each, 48px between them (the user, 2026-12-05: knobs "너무 붙어있어"); otherwise six to a row with 48px dials and 19px values beside them, 18px between columns. Each amp column puts its 캐비닛 choice in its header row so its three dials take one row. A slot running a VST3 plug-in shows "VST 에디터 열기" (with an open-outside icon) in the panel; a built-in pedal shows its own knobs there, never a pointer to another screen.
  - **Editor hardware (decided by the user, 2026-12-05: no drop-downs, no 켜짐/꺼짐 words, "메카닉한 감성"):** every control on the panel is a piece of hardware. On/off is a cockpit toggle with its jewel lamp, without a plate (decided by the user, 2026-12-05, from eight GPT image drafts in `assets/power/concepts/`: concept 1, then without its red safety cover, then without the square plate and PWR engraving as "too much"): a chrome bat lever on a hex nut (down off, up on) under a jewel lamp that the app lights in the type colour. The pictures are `assets/power/toggle-bare-{off,on}.png`, cut out of the generated plate drawings by `assets/power/bare-cut.py` (only generated pixels kept, the shadow taken from the plate's darkening), shipped as 300x650 crops (150x325 webp) in `assets/skins/`; the lamp lens sits at 50% / 10.8% of the crop, a third of its width across. Both lever positions are stacked so switching never waits for an image. The pedal's own switch is 50px wide; a section such as DBD's Drive and Boost or KOT's Red and Yellow is 32px wide with its name printed under it. A two-way choice is a toggle lever (a bat handle on a bushing, up or down) with both settings beside it, the chosen one lit with a small LED dot. Three or more settings are a rotary selector: a black pointer knob over engraved position dots (the current one lit), the positions listed beside it and clickable (two columns for four positions in the dense layout), or a lit display window for five or more. Clicking the knob steps to the next position; the wheel turns it one position per notch.
  - **Settings sheet (reworked by the user's request, 2026-12-05: "어떻게 써야할지 너무 직관적이지 못하다"):** the gear opens one sheet. 소리 comes first as three choice cards, 내장 페달, NAM 캡처 and VST3 플러그인, each naming what is loaded (plug-ins by their own names); a press switches to it, and an empty card opens the .nam file or an inline list of installed plug-ins instead. The chosen card is lit in the pedal type's colour. Only loaded plug-ins are listed, each with VST 에디터 and 빼기, plus "+ 하나 더 넣기". Below: 페달 (노브 값 처음으로, 준비된 소리, pill switches for 끈 뒤에도 울림 남기기 and, for plug-ins only, 이 페달을 그대로 본뜬 플러그인) and 병렬 연결 (두 갈래로 나누기, 합칠 곳, 갈래 바꾸기, 나누기 해제), every row with a one-line note. "예전 메뉴 열기" at its foot keeps the full old menu. The amp's sheet lists 플러그인, NAM 캡처 and 캐비닛 IR per amp.
  - **Settings window (decided by the user, 2026-12-05: "실제 상용 프로그램 설정창처럼"):** 설정 in the band (and the footer's input button) opens a 900x640 window: a 210px side list of five pages with icons (오디오, 프리셋, 단축키, 앰프 · 플러그인, 화면; the current one raised with its icon in amber) and the page at the right. Each page is cards of rows: a title, a one-line note in ink-3, and the control at the right; switches are pill toggles with an amber knob. 오디오 opens with the device state: the device, sample rate, buffer and latency with a green LED, or, without a device, an amber card that says nothing will sound and offers 다시 연결 and 장치 설정. 프리셋 deletion sits alone at the foot in copper ink.
  - **Keys (decided by the user, 2026-12-05):** two layers. Fixed system keys, listed read-only on the 단축키 page: Esc 패닉, F11 전체 화면, Ctrl+S 저장, ← → presets, [ ] banks, 1 to 8 scenes A to H (number pad too), M 뮤트, U 튜너, H 탭 템포, J 클릭, L and K looper. Every other key goes to one pedal, amp or preset: click its key cap, press a key; a key in use moves over with a note saying from where, a fixed key or Ctrl/Alt combination is refused with the reason, Esc cancels and Backspace clears. Key caps are drawn as small keyboard keys. Keys are read by their place on the keyboard, so the Korean input mode does not change them.
  - **Names (decided by the user, 2026-12-05: "특정 안 되게, 축약어 베이스로"):** every pedal shows an abbreviation, never a product: GATE, COMP, STR, KST, DBD, CPD, KLT, JRY, KOT, MOD, DLY, REV, and short labels the player gives their own plug-ins; the model line says the character ("2채널 블루스 드라이브"), the compressor modes are FET and Parallel. Saved presets keep their stable keys.
  - **Spatial pedals (decided by the user, 2026-12-05: "나래, 사이, 결만 내장 공간계로 남겨줘"):** the modulation, delay and reverb slots have only neoul's own pedals as their built-in sound, 나래, 결 and 사이; the older built-in effects, the Pedal lever that switched to them and their prepared sounds are retired (presets that used them now play the neoul pedal). The block writes the pedal's name under the slot (MOD 나래, DLY 결, REV 사이) and the panel's model line says "neoul 결". Their panels (relaid by the user's request, 2026-12-05, after the pedals gained voices: 사이 five, 결 seven plus Sync, Dual Routing and Low Cut, 나래 seven modes plus Sync) use the same knobs as every other pedal in two rows: the dials first, then the pickers (rotary selectors, two-way levers) with 탭 last. Rows are columns of at least 124px; a selector with more than four positions takes two columns with its positions listed in two columns beside it (up to eight; a display window only above that). 탭 is a 46px round machined key marked TAP beside a lit display window showing the tempo and the delay it gives ("139 BPM · 500 ms").
  - **Dropping files:** a .nam capture or a .vst3 plug-in dropped from the desktop onto a block replaces what that slot plays; on 앰프 A or B a .wav or .aif becomes its cabinet IR. While a file is held over a block it shows a dashed ring in its type colour and "여기에 넣기"; a short message at the bottom says what is being put where, or which files fit. Captures and IRs are kept in neoul's own Captures and Cabinets folders beside the settings (a page sees no file paths); plug-ins are matched by name among the scanned ones.
  - **Start:** the HTML screen is set up before the window first appears, so the classic screen never shows. Until WebView2 has drawn the page, the window is the page's ground in the theme it last reported (Windows' mode before that) with a centred "neoul" in a muted ink, and the page itself shows only that wordmark until the engine's first state arrives (user, 2026-12-05: a white window with the classic top row flashed up at every start).
  - **Usage guide (user, 2026-12-05: "기본적인 사용법을 그래픽으로"):** 설정 › 화면 › 사용법 보기 walks eight stops: 오디오 연결 (foot row), 신호 흐름 (path), 앰프와 파일 넣기 (the amp pair), 장면, 노브와 스위치 (editor), 프리셋 (band left), 설정과 단축키, 연습실 마디. Each stop dims the window to 69% black except a 12px-cornered hole round the part, ringed 2px in the amber LED with a soft glow, and sets a 420px cream card beside it (below, above or to the side, whichever fits): a 64px amber line drawing of the part, "n / 8 · 사용법", a title, two or three plain sentences, step dots (current in amber) and 이전 · 다음 (시작하기 on the last), with ✕ at the top right. Arrow keys and Enter step, Esc closes. It says what the parts do, never what to play.
  - **Public edition (user, 2026-12-05: "공공에 배포할거야", keeping every feature but leaving out the author's own material):** `build/neoul-public/build.py` builds it with `EG_PUBLIC_EDITION=1`: the HTML screen only (no 예전 화면 row), the shared `vst` skin and each plug-in's own name for every plug-in, the author's own plug-in looks (`assets/skins/personal/`) left out, and the usage guide opening by itself at the first start (remembered in the page's storage). Its first version, 1.0.0, also leaves out 마디 (user, 2026-12-05: "1차 배포에는 마디 빼줘"): no 마디 button in the band, no 마디 stop in the guide (seven stops), no Trainer folder in the package. `packaging/windows/make-package.ps1 -Public` packs it as `neoul-<version>.zip` with the factory preset (from 1.0.1: `packaging/presets/Factory Default.egpreset`, the author's Factory Default with every plug-in taken out and those slots back on their built-in pedals); a new PC opens on it as 1A with both amps empty, so the guitar passes through until a capture or plug-in goes in.
  - **Version:** 설정 › 화면 ends with a card of its own, 버전, the number at the right in 16px bold tabular figures, its note telling the public edition that a higher number is newer, or the personal one what it has beyond the public edition. The number is NEOUL_VERSION in `src/app/Version.h`. Under it, 오픈소스: GNU AGPL v3, no warranty, anyone may change and share it on the same terms, with '소스 코드 보기' opening the public repository in the browser (from 1.0.2, when neoul became open source).
  - **Minimum window:** 1280x820 (`setResizeLimits`). The second scene row is paid for with 22px pedal names (one line even for the longest), 8px desk gaps, a 10px editor-body padding and a 53px foot row. At that size the path, all eight scenes, the editor of every pedal (checked one by one in all three presets, including KOT, CPD, Reverb with four modes, and the two amps) and the foot row fit with no scrolling. The top band stays one line; the preset name and the live scene shorten with an ellipsis first (wrapping only under 1100px).
  - **Skins:** drawn by GPT image (Orca, Codex gpt-6-astra, 2026-12-01) from the pedals' original faces, keeping each one's colour, material and motif. Sources and prompts are in `assets/skins/gen/` (`<key>-block.png`, `<key>-panel.png`, `.prompt.txt`); the app reads the cropped webp files through `/skins/<name>.webp`.
  - **Preset list:** a non-modal drop-down under the badge, grouped by bank, current preset in cream, 다른 이름으로 저장 at its foot.
  - **Setup prompts** ("오디오 장치 없음 · 설정") are outlined amber with an amber LED; copper stays for 패닉 and engaged 뮤트 only. Songs, setlists and the pad layout open as dialogs from 설정 › 프리셋.
- **Practice room tabs:** 32px rounded items; current page takes the selected surface, accent border and accent text. Both navs use the same filled mark for the current page.
- **마디 (practice room) first screen (decided by the user, 2026-12-01):** dark by default (설정 › 화면 밝기 offers 밝게); brand "마디" 22px heavy with a small "neoul"; menu 연습 · 기록 · 설정; an input pill at the right with the green input LED and a tiny live level bar. Left, on the ground: "이어서 하기" (up to three of the player's own recent practices as 62px panel-colour rows: name, how and when, 정확 %, 박자 오차, 다시 하기) over "전체 연습" (four category columns of 38px rows, 16px ink text, 15px below 1300px). Right, on the raised panel: 28px title, description, the practice's own options, a mini fretboard (roots cream, notes ink-2, on the dark well), 지난 기록, and a full-width 56px cream 연습 시작 with the key hint under it. Before a pick the pane shows the live input card and a short 연습 방식 card (한 음씩, 박자에 맞춰, and the verdict legend) instead of instructions, and 연습 시작 is outlined, never faded; it stays at the pane's foot in every state. Nothing on the screen suggests what to play. Verdict marks: 일치 ✓, 오음 ×, 누락 the target ring, 보류 a dash, each with its word.
- **Classic screens' top row (decided by the user, 2026-12-01):** the bank, pedalboard and performance screens share one 36px top row in the same place. Left: one screen switch [뱅크 | 페달보드 | 연주] in a raised frame, the current screen a cream pill. Right, always in this order: EG Trainer · 도구 · 뮤트 · 패닉. The middle holds only that screen's own controls (bank: view select, ‹ 이전 / 다음 › 뱅크; pedalboard: preset title, 저장; performance: pad layout, 배치 편집, ‹ 이전 / 다음 › 프리셋, 저장). 저장 sits at the right end of the middle wherever it appears. Every top-row button is sized by one rule (label width plus 16px each side, 64px minimum, wide enough for its longest label) with 6px between buttons and 16px between groups. The practice strip (튜너 · 메트로놈) is the second row on all three screens. Shortcut keys go in tooltips, not labels. Pedal and amp card buttons are Korean (세부, 화면, 켜짐 / 꺼짐, 캐비닛).

### Cards / Containers
- **Corner Style:** 12px (practice room 10px).
- **Background:** surface on ground, 1px line border, 20px padding. No shadow.

### Inputs / Fields
- **Style:** same box as buttons (raised, line-strong, 8px, 36px). Practice room selects sit on a recessed fill with line border.
- **Range sliders:** accent-color ink, ew-resize cursor; value shown in bold ink beside the param name.

### Scene Pad (signature)
A 120px tile tinted with its scene colour (8% fill / 29% border; scene pads 14% / 58%), scene number in a 75% colour mix with ink (light theme: 35% colour, 65% ink, so it holds contrast on the bone ground), name 18px bold ink. Live: colour border, 27% fill, 1px colour ring and 14px glow. Preset tiles use ink-3 at rest and cream when current. In the one-screen window the pads are dark at rest and the live one lights up in its colour like an LED (see Navigation, Scenes).

### Pedal (signature)
A dark object in both themes: photographed face (or spatial skin: sai, gyeol, narae) under a model-tinted scrim, 10px corners, object-lift shadow. Name with a 7px LED, model line in its tint, knob grid on dark param chips with pedal-label names (11px, 650), stomp switch at the bottom. On: border and stomp border in the pedal's colour, LED lit. Selected: 2px outline in the pedal's colour.

### LED (signature)
7px circle. Off: led-off of the active theme, except on pedals, which keep the dark led-off (#48505e) in both themes. On: the owner's colour (`--pedal`, else `--slot`, else led-amber) with an 8px glow.

## Do's and Don'ts

### Do:
- **Do** show on/off with the object's own coloured LED, and dim it to led-off when off.
- **Do** light the current preset tile with the cream ring.
- **Do** take every neutral from the active theme's ramp so light and dark both work.
- **Do** keep pedals and the fretboard dark in both themes.
- **Do** store the main window's theme choice in `localStorage['neoul-theme']` (light, dark, or absent for 자동).
- **Do** pair every practice verdict colour with an icon and a word.

### Don't:
- **Don't** add typefaces; use "Segoe UI","Malgun Gothic", bold for titles.
- **Don't** change the incumbent layout as part of a palette or theme change.
- **Don't** replace per-object pedal and scene colours with one accent colour.
- **Don't** put shadows on cards, bands, tabs or controls; glow is reserved for lit state.
- **Don't** let a pedal face or the fretboard turn light in the light theme.
- **Don't** add a drop shadow to a main-window dialog; use the hairline and scrim.
