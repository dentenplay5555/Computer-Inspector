# Design direction

Two surfaces, two sources:

- **Teacher web dashboard** (`dashboard/index.html`): the project owner's "Academic Administration" design system
  (2026-12-21), below.
- **Native server window** (`server_gui`): the owner's answers of 2026-11-26, at the end of this file.

## Wording (everywhere)

Wording is formal in both languages, on the dashboard and on the students' screens. Thai: คุณครู to students,
ท่าน to dashboard users, "ไม่สามารถ…ได้", "กรุณา…", เว็บไซต์ (not เว็บ), "จำกัดสิทธิการเข้าถึง" (not บล็อก), นำออก (not เอาออก), สิทธิ (not สิทธิ์).
English: "restricted" rather than "blocked", no contractions. Buttons stay one to three words.

# Dashboard: Academic Administration

An academic information system first, a tool for controlling computers second: calm, structured, for teachers who are
not technical. Energy 2 of 5, rhythm 2 of 5, motion 1 of 5, medium density. It must not look or work like Veyon.

- **Structured, not sterile.** Quiet, not empty. Informative, not card-heavy: tables, lists and a side panel before cards.
- **Scope is always said.** Every bar of buttons names whom it applies to: one computer, the selected ones, a group, or all.
- **Nothing succeeds before the server says so.** A switch shows the new position at once, with "Turning on..." until the
  answer; a failure puts it back and says why.
- **Disruptive actions ask first**, and what cannot be undone is red.

## Colour

Teal marks primary actions, the current page, selection and focus, nothing else.

| | Light | Dark |
|---|---|---|
| Background | `#F5F7F6` | `#111A18` |
| Surface | `#FFFFFF` | `#1B2724` |
| Accent | `#147D70` | `#55C7B5` |
| Soft accent (current page, selected row) | `#D9EEE9` | `#244B44` |
| Text | `#192B29` | `#E8F1EE` |
| Secondary text | `#586B67` | `#A2B6B0` |
| Border | `#DCE5E2` | `#30423D` |

Two things differ from the design system as written, both for its own rule of WCAG AA contrast: secondary text was
`#647773`, which has 4.41:1 on the background (4.5 is needed), and text on the soft accent is the normal text colour,
because the accent itself has only 4.14:1 there.

Status is a dot and a word, never colour alone: green normal, amber watch, red critical, grey offline.

## Type

IBM Plex Sans, then IBM Plex Sans Thai (OFL), in 400, 600 and 700. A computer that has them installed uses its own; the
others get them from the server (`dashboard/fonts/`), so no internet is needed. Noto Sans Thai and the system's font are
only there in case that fails.
Page heading 25 px, section heading 17 to 18 px, body 15 px, buttons 14 px, secondary text 13 to 14 px.

## Layout

- Sidebar on the left with icons **and** words, grouped General, Classroom, Management, System. The account is
  at its bottom. A lost connection is a red bar above the page; a working one is not mentioned. Below 860 px it opens with a menu button.
- A page has a title, one line of explanation, then sections. Corners 6 to 8 px, spacing in steps of 4 px, borders before
  shadows (only what floats has one).
- **Classroom pulse** on the overview: one bar for the state of all computers, and what is going on in class beside it.
- **Computers**: a sortable list, the screens, or the room map. Selecting one opens its details in a panel on the right.
- Controls are 36 px high with a mouse, 44 px for touch.

## Icons

Drawn for this page on a 24 px grid, in one line weight. Each shows the thing or the act that its label names. An icon
without a word says what it is when it is pointed at or reached with the keyboard, and to a screen reader.

# Server window (`server_gui`)

The screen the person running the server sees. Identity: Computer Inspector for Classroom, server side.

- **Personality:** clear classroom tool for teachers who are not technical. Bigger text, softer tones, formal wording.
- **Theme:** light and dark, with a toggle in the window.
- **Palette:** mostly neutral greys with a single teal accent. Status colours (ok / warning / critical / offline) are
  separate and only mark machine state.
- **Typography:** Noto Sans Thai (OFL), bundled into the build. Noto Sans supplies the Latin glyphs.
- **Language:** Thai and English, with a switch in the window.
