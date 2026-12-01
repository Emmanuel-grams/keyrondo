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
| From a shortcut, the command line, the notification area, or by typing its name (`Ctrl+Alt+Space`) | Keyboard Maestro | L (command line) |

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
| System | message on screen, notification, message box, sound, speech, volume, media, lock / sleep / shut down | Keyboard Maestro | U (message box) |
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
| **Keyboard and mouse check**: every press with times, device and code, as bars, statistics, double presses, report rates | asked for | T (times, rollover, bounces, repeats), U, L (with its own window in front, since 2.0.1) |
| **Controller check**: in 3D as a grid skeleton in the window's colours, or solid (15 models, 13 of them by people on Sketchfab; turned by mouse or keys, chosen by hand where the kind isn't known); follows the presses, sticks and triggers of the real one, and the controller that's used; buttons, both sticks on a detailed grid with zoom, edge and rest, triggers, times, report rate, battery, rumble. Xbox through XInput, PlayStation 3 to 5, Switch, Stadia and others from their reports | asked for | T (reports byte by byte, after Linux' drivers and the notes on Nintendo's), U, L (one real controller in Xbox mode, in use: found, named, 125 reports a second, 87 presses and 87 releases in 45 s, the edge of its stick; **no PlayStation, Nintendo, GameCube or Stadia controller was tried, and no rumble**; the model follows made-up controllers in every button, stick and trigger: T, U) |
| **Customise**: four backgrounds, any colour, corners, spacing, pages, status line, tray, macro list, buttons, defaults, messages, frame display, recording panel | asked for | T (nothing unreadable), U (in five looks) |
| **Speed of games**: scans the game in front for how long a key has to be down and up (by looking, or with a key and the screen), and keeps macros, turbo and the auto clicker to it; per game, per macro and as a whole on and off; by hand; hotkey | asked for | T (made-up games of 30 to 144 fps, per picture and per event, animations, menus, letters; 10 000 of them once), U, L (made-up games on the real screen, at maximum speed: 60 and 144 fps per picture, 150 of 150 presses arrive with the limit found, 0 and 1 without; per event all of them) |
| **Takes over EG Macros** (the name until 1.3): data, autostart, shortcuts, files, and the installed copy | renaming | T, L (from an installed and running 8.0.0 test build and from the real 1.3.0) |
| **Accessibility**: size, high contrast, easy colours, font, less movement, focus frame; messages larger, longer, elsewhere, spoken, with sounds; hotkeys one key after another, press instead of hold, slow and bouncing keys, more time; names for screen readers, all by keyboard | asked for, Windows | T, U (contrast and an audit of 171 controls), L (UI Automation) |
| **Updates**: GitHub, web address or folder; SHA-256; silent install and restart in the same place, also from the tray or a portable copy; own switch | asked for, EG Player | T, U, L (8.0.0 → 8.1.0, three ways) |
| Pick a point, an area, a picture or a colour on the screen, on any monitor | Bartels, SikuliX | U (not colour) |
| Choose a key by pressing it | all | U |
| Auto clicker: interval ± random or maximum speed, N clicks, time limit, fixed or moving position, position ± random | OP / GS Auto Clicker | – |
| Details under the pointer: position, colour, window, button name | AutoHotkey's Window Spy | U (shown) |
| Key tester | AutoHotkey's key history | – (see the keyboard and mouse check) |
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
| **46 recipes** with sample files | – | R (the 21 that need neither Outlook nor the clipboard nor someone's own program; the others: checked for mistakes) |
| Dialogs: forms, files, rows of a table, progress | Power Automate Desktop | T, U |

## Not included

Anything that hides from anti-cheat, opposite-direction (SOCD) automation, kernel drivers, onboard device memory,
lighting, and cloud sync.
