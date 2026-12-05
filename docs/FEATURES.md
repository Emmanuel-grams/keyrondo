# Features, and where they come from

The study behind this list is in [RESEARCH.md](RESEARCH.md). “Checked” says how each part was verified:
**T** automated engine test, **U** automated UI check, **L** tried live with the real hooks and real input,
**R** run with the real programs (Excel, Word, PowerPoint, Access, Edge, AutoHotkey, PowerShell, Python) on files of its own,
**–** built but not exercised beyond compiling and being shown. Up to *Not included* it's the Gaming side and what both share.

## Recording

| Feature | Seen in | Checked |
|---|---|---|
| Record keyboard, mouse buttons and wheel | Synapse, G HUB, TinyTask, Jitbit | T, L (keys) |
| Delays as they happened, all the same, or none | Synapse | T |
| Countdown during which nothing is recorded | Synapse (reported broken there) | – |
| Start and stop from anywhere with a hotkey | Synapse, SteelSeries | L (stop) |
| Mouse: where clicks happen, the whole path (simplified), or raw movement for games | Synapse, Bartels | T (raw: –) |
| Positions from the screen or from the window | Jitbit | – |
| Press + release become one action; `Ctrl+Shift+S` becomes one; two clicks become a double click | Pulover's | T |
| Turn typing into text | Keyboard Maestro | T |
| Clicks on the recorder itself are left out; so are the keys that stop it | – | T (keys) |

## Editing

| Feature | Seen in | Checked |
|---|---|---|
| List of actions: drag, multi-select, cut / copy / paste, undo, notes, turn off single actions | Synapse, Pulover's | U |
| **▶ on every macro in the list**: plays it with no trigger, into the window you were in before; ■ while it runs; also on right-click (3.3.4) | asked for | U |
| **Timeline** with a lane per key: drag bars to move, drag edges to lengthen, Alt moves the rest too | EG Player's editor | U |
| **Change many delays at once**: set, scale, add, randomise, round, paste a column of numbers | asked for in Synapse | U (not paste) |
| Random delays (a range) anywhere | asked for in Synapse | T |
| 88 actions in 13 groups, found by typing | Keyboard Maestro | U |
| Blocks stay whole: an If takes its End along when moved or deleted; wrap selected actions | Power Automate | U |
| Split a press into press + release, so that other keys can overlap it | – | – |
| Expressions in any number field, `{expressions}` in any text, 60 functions | AutoHotkey | T |
| Run, pause, step, breakpoints, run from here, run only these; live variables | Keyboard Maestro, Power Automate | T |
| Failed action is marked with the reason | Power Automate | – |
| Folders that turn on and off as a whole, favourites, search | Wootomation | – |

## Playback

| Feature | Seen in | Checked |
|---|---|---|
| Play once, N times, while pressed, toggle | Synapse, G HUB | T, L (while pressed) |
| Press / hold / release parts | G HUB *Sequence* | T |
| Next step with each press | Corsair *second action*, QMK | T |
| Pressed again while running: ignore, restart, stop, queue, side by side | AutoHotkey, Keyboard Maestro | T (not stop) |
| Any speed from 1 % to 10 000 %, also while running | TinyTask, EG Player | T |
| **Maximum speed**: no delays, 8 000 – 10 000 inputs per second with none lost (2 000 before); with a limit if you like | asked for | T, L (measured) |
| **Timing in frames**: every time a whole number of frames, on a beat without drift; frame numbers in the list, frame grid in the timeline, *At frame*, *Wait for a frame*; converts both ways with undo; at the game's rate or your own; recording in frames | asked for | T, U, L (a made-up game: 39 of 39 presses 15 frames apart at 60 fps, 36 of 39 at 144) |
| **Real pictures**: a macro follows the pictures a game really draws, read from the message loop, the screen, or Windows' report (administrator, opt-in, **not tried**); freezes, missed ones, fallback; shown on the screen; switches as a whole, per game and per macro | asked for | T (30 to 360 fps, varying, jumping, hitches, freezes), U, L (a made-up game, all 99 gaps exact at 30, 60 and 144 fps and varying from 70 to 140, 98 or 99 at 240; with a fixed rate 14 of 99 in the varying one) |
| **Frame rate of games**: found by a scan (screen and message loop), steady or the rate it always reaches; by hand per game and per macro | asked for | T (30 to 240 fps on screens of 60 to 280 Hz, varying, hitches), L (30, 60, 144, 240 and varying windows on a 520 Hz screen) |
| **Speed cap of this PC**, found by itself: portion and pause at which nothing is lost or late, measured with the hook in and out; again on another PC; per macro automatic / own / none; can be turned off | asked for | T, U, L |
| *Even faster*: own keyboard hook out meanwhile, 19 700 inputs per second with none lost; stop key and the toggle's key still work (1 ms) | asked for | L (measured) |
| Delays below a millisecond: 999 × 0.2 ms came out as 199.8 ms | – | T |
| **Stops at once**, in the middle of any wait; panic key `Ctrl+Alt+Esc` | asked for in Synapse | T |
| **No stuck keys**: whatever a macro holds is let go however it ends | asked for in Synapse | T |
| **No drift**: 100 × 7 ms came out within 0.06 ms | asked for in Synapse | T |
| The trigger's modifiers are let go first | AutoHotkey; asked for in Wootomation | T |
| **Into a window in the background** (3.4.0): per macro or flow, a window by its title or a program by its exe; keys, text, clicks, double clicks and the wheel as window messages, to the control that takes keys and the one under its own pointer; positions from that window; Paste becomes typing; an error if the window isn't there or closes, never real input instead; a chip beside the name and *Send to* on the Macro tab | asked for; AutoHotkey's ControlSend | T (a window of its own off the screen: text, Backspace, a double click and the wheel arrived, nothing as real input, the window in front unchanged; F over and over into a slow window of its own: as fast as it takes them, nothing more after the stop, every key up again), U (the chip) — **not tried in other programs** |
| Several macros at once | Macro Express Pro | T |

## Triggers (20)

| Feature | Seen in | Checked |
|---|---|---|
| Key, mouse button or wheel direction, with any modifiers, or with another key held (`CapsLock & J`) | AutoHotkey; asked for in Wootomation | T, L (key) |
| Press, release, tap, once-not-twice, double, triple, long | reWASD, QMK | T |
| Keys in a row (`Ctrl+K Ctrl+M`) | Kanata, BetterTouchTool | T |
| Typed text | AutoHotkey, espanso | T |
| Gamepad button (Xbox style) | reWASD | – |
| Screen corner | BetterTouchTool | – |
| Time of day on chosen days | Macro Express, Keyboard Maestro | T (calculation) |
| Every so often; once at a date; after no input, or when someone is back | RoboTask, Keyboard Maestro | L (no input) |
| Program starts / ends / comes to the front; window opens / closes / comes to the front | RoboTask, Keyboard Maestro | L (starts, ends) |
| Clipboard, file or folder, pixel, picture, lock / unlock / sleep / wake, power, device, screens, start | RoboTask, Keyboard Maestro | L (new file, start) |
| Conditions on the whole macro; only in certain profiles | MacroDroid, BetterTouchTool | T |
| From a shortcut, the command line, the notification area, or by typing its name (`Ctrl+Alt+Space`); with Windows, in the notification area, if you like (*☰ › File › Start with Windows*, the notification area's menu, or *Settings*) | Keyboard Maestro | L (command line) |

## Actions (88)

| Group | What | Seen in | Checked |
|---|---|---|---|
| Keyboard | press, hold, let go, type or paste text, lock keys | all | T |
| Mouse | click, hold, let go, move (straight, smooth, curved), turn for games, recorded path, drag, scroll, remember position | all | T (not drag) |
| Timing | delay, wait until (any condition), wait for a key | Keyboard Maestro | T (not wait for a key) |
| Flow | if / else, repeat, while, for each, one at random, try / if it fails, group, label, go to, run a macro with arguments and a result, sections, stop | Pulover's, Power Automate, Stream Deck | T |
| Variables | set, text, add, ask for text, ask to choose; kept after a restart if you like | Keyboard Maestro, Tasker | T, U (asking) |
| Windows | focus, wait, minimise…, move and snap, on top, opacity, details, **type or click in the background**, **press buttons by name**, read boxes | AutoIt, Power Automate | T (not focus, wait, snap) |
| Programs | open anything, run CMD / PowerShell / Python / AutoHotkey and keep the output, close | Jitbit, AutoHotkey | T (cmd, PowerShell) |
| Screen | find a picture, a colour or **text**, read text, pixel, screenshot | SikuliX, Bartels | T (engine) |
| Clipboard | set, copy the selection, named clipboards; pasting **puts the clipboard back** | Keyboard Maestro; asked for in Wootomation | T (put back) |
| Files | read, write, copy, move, delete (to the Recycle Bin), list | RoboTask | T (not move) |
| Web | request, download | RoboTask | L (request over HTTPS) |
| System | message on screen, notification (Keyrondo's own, 3.3.2), message box, sound, speech, volume, media, lock / sleep / shut down | Keyboard Maestro | U (message box) |
| Keyrondo | profile, layer, turn macros on and off, suspend, speed, log, fail | Keyboard Maestro | T (some) |

## Bindings

| Feature | Seen in | Checked |
|---|---|---|
| Click a key on a drawn keyboard or mouse and give it a function | Synapse | U |
| Functions: macro, key, mouse, text, open, multimedia, Windows, layer, profile, disabled | Synapse | T |
| Turbo for keys and buttons, up to 1000 a second | Synapse, reWASD | T (50 a second) |
| **Any number of layers** (hold, toggle, next key); layers are see-through | Hypershift; asked for in Synapse | T |
| Tap / hold / double tap on one key | QMK, Kanata | T |
| Profiles that switch with the program or its window title; a forced profile | Synapse, G HUB | T (switching by hand) |

## Text snippets

| Feature | Seen in | Checked |
|---|---|---|
| Abbreviations, at once or after a space; capitals follow what you typed | AutoHotkey, espanso | T |
| Date, time, clipboard, cursor position, questions, choices, expressions | espanso | T (not questions) |
| Patterns (regex) with groups; only in certain programs | espanso | T (patterns) |
| Dead keys and accents keep working | asked for in Wootomation | – |

## Tools and the rest

| Feature | Seen in | Checked |
|---|---|---|
| **Blocked games**: macros off while a listed game runs; own games by `.exe`, shortcut, running program or name; can be switched off, or quit Keyrondo instead | asked for | T, U, L |
| **Devices of a macro**: input only from chosen keyboards, mice and controllers; only while some are connected; recording from chosen ones; a condition and a trigger for it | asked for | T (made-up devices: keys, mouse buttons, wheel, sequences, typed text, controllers, taken out while running), U, L (only the order in which Windows reports a key and its device, with F24 and a blocked mouse movement; **not with two real keyboards**) |
| **Keyboard and mouse check**: every press with times, device and code, as bars, statistics, double presses, report rates; the bars slide along once for each picture of the screen, come in with the press, and stand still when the check stops | asked for | T (times, rollover, bounces, repeats), U (one picture each frame, still when stopped), L (with its own window in front, since 2.0.1) |
| **Controller check**: in 3D as a grid skeleton in the window's colours, or solid (15 models, 13 of them by people on Sketchfab; turned by mouse or keys, chosen by hand where the kind isn't known); follows the presses, sticks and triggers of the real one, and the controller that's used; buttons, both sticks on a detailed grid with zoom, edge and rest, triggers, times, report rate, battery, rumble. Xbox through XInput, PlayStation 3 to 5, Switch, Stadia and others from their reports | asked for | T (reports byte by byte, after Linux' drivers and the notes on Nintendo's), U, L (one real controller in Xbox mode, in use: found, named, 125 reports a second, 87 presses and 87 releases in 45 s, the edge of its stick; **no PlayStation, Nintendo, GameCube or Stadia controller was tried, and no rumble**; the model follows made-up controllers in every button, stick and trigger: T, U) |
| **Customise**: four backgrounds, any colour, corners, spacing, pages, status line, tray, macro list, buttons, defaults, messages, frame display, recording panel | asked for | T (nothing unreadable), U (in five looks) |
| **Speed of games**: scans the game in front for how long a key has to be down and up (by looking, or with a key and the screen), and keeps macros, turbo and the auto clicker to it; per game, per macro and as a whole on and off; by hand; hotkey | asked for | T (made-up games of 30 to 144 fps, per picture and per event, animations, menus, letters; 10 000 of them once), U, L (made-up games on the real screen, at maximum speed: 60 and 144 fps per picture, 150 of 150 presses arrive with the limit found, 0 and 1 without; per event all of them) |
| **Takes over EG Macros** (the name until 1.3): data, autostart, shortcuts, files, and the installed copy | renaming | T, L (from an installed and running 8.0.0 test build and from the real 1.3.0) |
| **Accessibility**: size, high contrast, easy colours, font, less movement, focus frame; messages larger, longer, elsewhere, spoken, with sounds; hotkeys one key after another, press instead of hold, slow and bouncing keys, more time; names for screen readers, all by keyboard | asked for, Windows | T, U (contrast and an audit of 171 controls), L (UI Automation) |
| **Updates**: GitHub, web address or folder; SHA-256; silent install and restart in the same place, also from the tray or a portable copy; own switch; one click on *↑ Update to …*, the tray's *Update to …* or the pop-up downloads and installs (3.3.3); signed with the release key, required from Keyrondo's own repository, checked from elsewhere when there's a signature, said in the update window (3.4.1) | asked for, EG Player | T, U, L (8.0.0 → 8.1.0, three ways); signatures T (a made-up key: signed in a folder and on the web, changed after signing, another key, none where one is required, a web page where it would be; the key file only with its passphrase) and egsign by hand |
| Pick a point, an area, a picture or a colour on the screen, on any monitor | Bartels, SikuliX | U (not colour) |
| Choose a key by pressing it | all | U |
| **Tools page** (3.1): 19 tools in groups, the one chosen beside the list; the emergency stop ends the clickers, the tests and what is shown | PowerToys | U |
| **The look** (3.2): the colours, type sizes and corners of the EG apps in every background, Light and high contrast; menus behind ☰ and `Alt`, or always showing; a Settings button at the end of the top row, always in sight; short messages at the bottom that go away by themselves; a hint in every empty list. Since 3.2.1 with depth: the work in wells (steps, tables, logs), side and bottom panels on their own surface with a hairline edge, lines under inner tabs; the macro and flow lists with a heading and New, rows highlighted whole with a mark on the open one, hotkeys as key caps; the focus frame only after `Tab`, moving with what it's around in the same picture, and gone with the next click, no outline left on lists and cards after a click, and a click where nothing takes the focus lets a field go | EG Player, Freepad, Windows 11 | U (every picture in Dark, Light, high contrast and at 150 %; contrast of every text colour; no widget ever shows before it has a place; the focus frame with real clicks and keys) |
| **Movement** (3.2): on a fresh start Keyrondo's title plays, as Lyrelight's does: the key drops in, the two arrows come round it and meet in a streak of light, the name sharpens letter by letter, then the key becomes a beam and the window opens from it, in about two seconds (not when Keyrondo was already running, in the notification area too; *Settings › Play the start-up animation* turns it off); pages and tools come up a little, the sides' tabs slide across, the timeline comes up from the bottom edge, the chosen tab's line and the side switch glide, menus drop in; what follows something live (the playhead of a running macro, the keyboard check's bars, keys on screen fading, a controller's sticks, the pointer tool's magnifier, the one-button pointer) moves once for each picture of the screen; a key, click or the wheel ends it at once; none with less movement or Windows' animation effects off; nothing runs while nothing moves | Windows 11, Freepad | U (each one ends; a key ends it; the start plays on the first show only, with the icon above the middle in every look, and paints a picture in under 16 ms; the timeline, menu bar and messages come back at their exact size) |
| Auto clicker and auto presser: interval ± random or maximum speed, N times, time limit, fixed or moving position; *Make it a macro* | OP / GS Auto Clicker | – |
| **Under the pointer**: position on the screen and in the window, colour, window, button or field, each with *Copy*; `Ctrl+Shift+C` from anywhere while it's shown; three ways to write a position; *Use in a macro* puts a move or a click into the open macro or flow | AutoHotkey's Window Spy | U (the values; into a macro, and undone) |
| Colours (hex, RGB, HSL, `0xBBGGRR`, kept), screen ruler (two points, edges), text from the screen, watch a spot | PowerToys' Color Picker, Screen Ruler, Text Extractor | U (edges, the share that changed) |
| **Key tester** until it's stopped: time since the last, key, modifiers, down or up, held, repeats, VK, scan code, extended, kept or passed on, device; keeps the keys or lets them through; Esc held 2 s and the emergency stop end it; *Copy all* | AutoHotkey's key history | U (Esc held), L (F21 to F24: kept from the window and the macros, times held, the emergency stop while the keys are kept; let through: the window gets them, the device is named) |
| Rollover in guided steps, naming blocked and ghost keys; click speed; reaction | keyboard testers, CPS tests, Human Benchmark | U (the verdict) |
| Keep on top (`Ctrl+Win+T` if wanted), exact size, borderless (never for a blocked game) | PowerToys' Always On Top, Borderless Gaming | U (the size reckoned) |
| **Frame rate limit** (3.4.0): a program's frames a second, set as *Max Frame Rate* in the NVIDIA driver's profile for it (a profile of its own when it has none), put back by hand, when the program has closed, or when Keyrondo closes; one left behind is put back at the next start; NVIDIA only; nothing put into the game | RivaTuner, NVIDIA's control panel | T (reads the driver), L (a test program of its own: 225 fps free, 30 when started with the limit, 222 again started after it was put back; **a program already running keeps its rate**: the driver reads it at the start; in a profile the program already had, as games the driver knows have: 40 held, a second limit on top put back to the first, the profile kept), U (the look) — **not tried in a real game**; the elevated route some drivers may need isn't there |
| Stopwatch and countdown, keep awake, free hotkeys | PowerToys' Awake | U (free hotkeys: Windows' own, Keyrondo's stop) |
| Keys on screen (letters typed on their own left out unless asked), input overlay for OBS | Carnac, NohBoard, Input Overlay | U (what's shown) |
| What's running, all triggers, kept variables, log | Keyboard Maestro | U (shown) |
| Import Razer Synapse XML. Written from Synapse 3's own list of element names, **not yet tried with a real export** | asked for in Synapse | T (made-up file) |
| Export as AutoHotkey v2 script | Pulover's | T |
| Share `.keyrondo` files; importing one that can run programs says so first, and leaves it off | – | T |
| Desktop shortcut that runs a macro | TinyTask, Jitbit (EXE) | – |
| Hooks come back after lock, sleep, and every minute | asked for in Wootomation | – |
| Says when the window in front runs as administrator and can't be reached | AutoHotkey's docs | – |
| Daily backups; a damaged file is set aside, never overwritten | – | T (damaged file) |

## Automation (2.0)

| Feature | Seen in | Checked |
|---|---|---|
| Two sides with a switch, each with its own pages; only one if you like | asked for | U |
| **Flows**: the list, debugger, undo and folders of macros, with variables and messages below while they run | Power Automate Desktop | U |
| **Excel**: 29 actions | Power Automate Desktop | R (not print, protect, run a macro, take over what's open) |
| **Word** 13, **PowerPoint** 8 | Power Automate Desktop | R (not print) |
| **Outlook**: mails, calendar, tasks, contacts | Power Automate Desktop | – (the mailbox on the PC it was made on wasn't touched) |
| **Mail server** (SMTP) with attachments and passwords from the vault | UiPath | T (a made-up server, without encryption; TLS –) |
| **Browser**: Edge or Chrome, 18 actions, forms by labels, tables, downloads, PDFs, picking elements | Power Automate, Selenium | R (Edge, pages of its own) |
| **Window elements**: boxes, ticks, lists, menus, tables | Power Automate, AutoIt | R (a window made for it); pointing at them on the screen: – |
| **Tables** as variables; filter, sort, group, join, compare, compute, tidy | Power Automate, pandas | T |
| CSV, JSON, XML, INI | – | T |
| **PDF**: text, tables, join, pages; own reader | Power Automate Desktop | R (PDFs of Word, Excel, PowerPoint and Edge) |
| Files: find, rename, many at once, wait, duplicates, zip | Power Automate Desktop | T |
| **Scripts** with variables in and out: AutoHotkey v2, PowerShell, Python, batch, VBScript, JScript | asked for | R; AutoHotkey v1, PowerShell 7, Node.js: – (not installed) |
| Scripts that stay on: stop with Keyrondo, the emergency stop and blocked games | asked for | R |
| **Databases** with values kept apart from the SQL | Power Automate Desktop | R (Access); SQL Server, ODBC: – |
| **Passwords** in the Windows Credential Manager; hidden in variables, log and history; not kept in global variables | UiPath | T |
| **Work lists** kept between runs, with retries | UiPath queues | T |
| For each that goes on after a failed item; try again; a flow for what goes wrong; time limit; picture of the screen | UiPath | T |
| Triggers: working days, weeks, months, first / last working day, quarters, made up for later | cron | T |
| Trigger: a web address on this PC, with a key; gives the result back | webhooks | T (also that others are turned away) |
| Trigger: another flow ended or failed; endless chains are cut off | – | T |
| Trigger: a mail in Outlook | Power Automate | – |
| **The check**: mistakes, unset variables, missing files, passwords in the open, loops without end… | asked for at Power Automate | T, U |
| Documentation of a flow as a page; earlier versions; export with the scripts it uses | asked for at Power Automate | T, U |
| **Runs**: history, times of steps, failures, export | UiPath Orchestrator | T, U |
| **46 recipes** across several programs, with sample files | – | R (the 21 that need neither Outlook nor the clipboard nor someone's own program; the others: checked for mistakes) |
| **677 more recipes**, to be set up before they're added (2.1) | AutoHotkey, VBA collections, PowerShell, Keyboard Maestro, Power Automate | T all are put together properly and pass the check; R 164 on sample files or a given text, 176 on an open workbook, document or presentation; the others (Outlook, windows, meetings, creative programs, what changes settings): – |
| Dialogs: forms, files, rows of a table, progress | Power Automate Desktop | T, U |

**524 ready-made macros for games** (2.1): every one is put together properly, runs, sends only what it should and lets go of every key when it's
stopped (T, with a keyboard that isn't real). None was tried in a real game: pauses and menus differ, that's what the settings are for.

## Assistance (3.0, 3.1)

[ASSISTANCE.md](ASSISTANCE.md) has what each does and where it works.

| Feature | Seen in | Checked |
|---|---|---|
| A third side, `Alt+3`; off until it's turned on; a key turns it on and off anywhere; the emergency stop too; off while a blocked game runs | asked for | T, U |
| Profiles per program, the first that fits counts; presets | Synapse, G HUB | T, U |
| **SOCD** for any pairs: last, first, neither, one always wins; comes back or not | Razer Snap Tap, Wootility | T, L (order measured) |
| One at a time, short overlaps cut, pressed together, longer taps, held through gaps | asked for; Wootility | T |
| Double presses, brushes (slow keys), overlap keys | Windows' filter keys; Trewin & Pain | T |
| Hold becomes toggle and back, drag lock, next key only, capitals for one word, tap or hold safe while typing | Xbox Accessibility Guideline 107; Kanata, QMK; PowerToys | T |
| One-handed keyboard | Half-QWERTY (Matias, MacKenzie, Buxton) | T |
| Repeating, same place on every layout, keys off, stuck keys, let through | asked for | T (stuck keys: –) |
| What it changed, in words, with counts | asked for | T, U |
| **Steadiness**: 1€ filter, moving average, pulled string, tremor filter | Casiez, Roussel & Vogel | T |
| Angle snapping, axis lock, hand angle | Raw Accel; Razer Synapse | T |
| Slower when the path wobbles | Angle Mouse (Wobbrock and others) | T |
| Precision while held, soft landing, aim help without targets | asked for | T |
| **Slowdown over targets**, from the crosshair's colour; only games confirmed as played alone or with friends | console aim assist, without the pull | T (not in a real game) |
| Pointer paths, bumps, still while typing | asked for | T |
| Steady clicks | Steady Clicks (Trewin, Keates & Moffatt) | T |
| Wheel, double clicks of a worn mouse | X-Mouse Button Control | T |
| Monitors: sticky edges, going round, same speed | Little Big Mouse, PowerToys | T (not on real monitors) |
| Pointer kept in the game, pointer speed per program, dwell click, one-button pointer | cursor lockers; Windows' ClickLock; PowerToys | – |
| **In games that read the mouse directly**: corrections that raw input reports | asked for | L (measured: raw input reports exactly what was asked for) |
| Sensitivity help | – | – |
| **Controller as keyboard and mouse**: sticks, triggers, SOCD, toggles, double presses, two as one, one-handed | JoyShockMapper, Steam Input, DS4Windows; Xbox Controller Assist | T (not with a real controller) |
| Gyro pointer: DualSense, DualShock 4, Switch Pro | JoyShockMapper | T (reports made up; the scales are those others use) |
| Try it, Measure me | Trewin's Dynamic Keyboard (suggests only) | T, U |
| **Overview** (3.1): pause for 5 minutes, tiles, what's on, what the hand holds against what programs see, the delay added, changes as bars and a log, what to look at, quick actions | asked for | U |
| Keys chosen on a drawn keyboard and mouse: lists, pairs and groups in colours, combinations, one key, controller buttons; or pressed | asked for | T (what a click does), U |
| Controller bound on its picture: a part clicked or pressed, then its key; labels on the picture; sticks, triggers, a right-click menu | Steam Input, reWASD | U (not with a real controller) |
| **Raw input for old games**: one count, one pixel while the game is in front; exact division; a guess of what it reads; Windows' high DPI setting, asked for and taken away | asked for | T (the division; the setting under a test key), U (not with a real game) |

## New in 3.3

| Feature | Seen in | Checked |
|---|---|---|
| **Mouse gestures**: hold the right, middle, back or forward button and draw directions (← ↑ → ↓, slanting ones if asked); drawn once on a pad; the line is shown while it's drawn; a plain click or drag stays what it was | StrokesPlus, BetterTouchTool | T (shapes from lines, the hook's side), U (the pad); **a gesture drawn with a real mouse: –** |
| **Spoken commands**: Windows' own speech recognition on this PC, listening for the triggers' phrases only; nothing goes to the internet | VoiceAttack | T (what was heard → the trigger); **with a real microphone: –** |
| **MIDI controllers** as triggers: a note pressed or let go, a knob or fader going up, down or changing, a program change; learnt by pressing it once; Windows' own MIDI, no driver; another program that has the controller is named | Bome MIDI Translator, MIDI2LR | T (messages, matching, made-up controller), U (learning, with made-up messages); **a real MIDI controller: –** |
| **Find anything** (`Ctrl+Shift+P`, `F1`): the commands of the menus, the pages, the tools, macros, flows, ready-made ones and recipes, actions to put in; the letters in order, recent ones first | VS Code, PowerToys Run | T (how well a text fits), U |
| **Record clicks by name**: a click on a button, link, tick, tab, list item or field is kept as *click it by its name*, where Windows can tell what it is | Power Automate Desktop, UiPath | T (from recorded events), R (a click on a window made for it, found again by its name); **other programs: –** |
| **Mail servers without Outlook** (IMAP): read, save attachments, move, copy, mark read or unread, flag, categories, delete to the trash; a trigger when a mail arrives; passwords from the vault. Gmail, Yahoo and iCloud want an app password. **Outlook.com and Microsoft 365 need a Microsoft sign-in (OAuth), which isn't built** | Power Automate, UiPath | T (a made-up server on this PC, without encryption); **a real mail server: –** |
| **Import from Logitech G HUB, Corsair iCUE and TinyTask**: G HUB's macros straight from where it keeps them (*File › Import from Logitech G HUB*, read with Windows' own SQLite, also while G HUB runs); iCUE profiles (`.cueprofile`); TinyTask recordings (`.rec`). Steps there's no equivalent for are counted and left out | asked for | T (made-up files, written from what others found out about these formats); **not yet tried with real files** of any of the three. Turns of the wheel in TinyTask recordings: best guess |
| **What's new** after an update, once, when the start-up animation has ended; also under *Help* | – | U |
| **EG Tessel**, the EG apps' own typeface, built in (Light, Regular, Italic, SemiBold, Bold; static and hinted; free under the SIL Open Font License 1.1, inside the program as they are, with the licence beside it and under *Credits*), for every text: also lists, trees, tables, menus, tooltips, the status bar and message boxes (3.3.2; Windows gives those Segoe UI), the controller, keyboard and timeline drawings and the speed test's window; times, counters and line numbers in its figures of one width, and code, expressions and logs with a slashed zero, where Consolas was (3.3.2); every symbol Keyrondo writes is in it (arrows, ⌫, ⏎, the shapes of a PlayStation controller's buttons, ✓, ✕, ☰, ♪); the installer's pages too, which borrow it while Setup runs and leave nothing behind. Icons stay Segoe Fluent Icons; Windows draws the dialogs' title bars (the main window's is Keyrondo's own), the file dialogs, the tray's tooltip and the installer's question *for me only or for everyone* in Segoe UI. Segoe UI or any other font under *Accessibility* | Freepad, EG Player | U (every weight found as it is, with its licence, and loaded in about 4 ms; the licence in full under *Credits*; no shown control on any page in another font, in every look; lists and menus also after Windows changes its colours; figures of one width; the slashed zero; no text cut short in any picture, in Dark, Light, high contrast and at 150 %; the installer's pages pictured on a desktop of their own) |
| **Notifications of its own** (3.3.2): what a macro's *Notification* says, a new version, and that Keyrondo is still running in the notification area come up at the bottom right in Keyrondo's look and type, where Windows' would be in Segoe UI. They don't take the keyboard, wait while a game or a presentation fills the screen (as Windows' do), go after 7 s but not while the pointer is on them, at most four, the newest at the bottom; a click opens Keyrondo, × only closes. Screen readers hear them | Windows | U (in every look; where it comes, four at most, the others moving down, a click and ×, never taking the keyboard; waiting for a full screen: –) |
| **Its own title bar** (3.3.2): Windows' caption is gone and the top row is the title bar, as in Freepad: *Keyrondo* before ☰, Settings and Find anything, then minimise, maximise and close (46 px, Segoe Fluent Icons' glyphs, close red under the pointer, the title and the buttons dimmer while another window is in front). Windows keeps the frame, shadow, rounded corners, sizing, snapping and its animations: the row's empty parts and the title move the window, a double click maximises, dragging a maximised window down restores it, the top edge sizes it, the snap layouts of Windows 11 come over maximise, Alt+Space has the window's menu. The menu bar (Alt) comes under the row | Windows 11, Freepad, browsers | U (where everything is; what Windows hears from each part of the row; close turns red; maximised and back to the exact size, the row inside the screen; in every look and at 150 %), L (the real window on a desktop of its own: no caption, the same size at the next start; dragging, snapping and double clicks by hand: –) |

## Not included

Anything that hides from anti-cheat, aiming, firing or turning by itself, recoil, kernel drivers or any other driver,
a virtual controller, onboard device memory, lighting, and cloud sync. (SOCD is in Assistance since 3.0.)
