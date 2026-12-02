# Macro and automation software: what was studied, and what Keyrondo takes from it

Studied on 2026-11-30. Claims marked † come from a search or a page read for this study (sources at the
end). The rest is general product knowledge that was not re-checked. What was actually built is in
[FEATURES.md](FEATURES.md).

## 1. The apps

### Gaming peripheral suites

| App | What it does best | Where it falls short |
|---|---|---|
| **Razer Synapse 3 / 4** | Press *Record*, get keystrokes and delays as an editable list. Insert keystroke, mouse button, type text, run command†. Record delay countdown†. Delay modes: recorded, fixed, none†. Play once, N times, while pressed, toggle†. *Hypershift* second layer†. Profiles linked to games. | See section 2 |
| **Logitech G HUB** | Macro types *No repeat*, *Repeat while holding*, *Toggle*, *Sequence* (press / hold / release parts)†. G-Shift layer†. Per-app profiles†. Lua scripting† | Lua is sandboxed to G HUB's own API†. Most types don't run from onboard memory† |
| **Corsair iCUE** | Text, media, launch app, disable, profile switch, remap†. *Retain original key output*†. Second action, timers† | Heavy; tied to the hardware |
| **SteelSeries GG** | Record in place without opening the editor†. Text macros† | Few options |
| **reWASD** | *Activators*: single, double, triple, long, start and release press†. Turbo and toggle†. Shift layers† | Features behind paid tiers†; gamepad first |
| **Wootomation** | Collections that switch on and off together†. Clean modern UI | See section 2 |

### Scripting and remapping

| App | What it does best | Where it falls short |
|---|---|---|
| **AutoHotkey v2** | The most capable: context-sensitive hotkeys, hotstrings, SendInput and scan codes, image and pixel search, `a & b` combos†. Reinstallable hook† | No visual editor†; weak debugging† |
| **AutoIt** | Reliable window automation, *WinWait*, sending to controls in the background | A language, not an app |
| **PowerToys Keyboard Manager** | App-specific shortcut remaps, launch a program or URI from a shortcut† | Remaps only, no sequences |
| **Kanata / QMK** | Tap-hold, unlimited layers, one-shot keys, combos, leader sequences† | Text config files |
| **X-Mouse Button Control** | Mouse buttons per app, up to 10 layers† | Dated UI |
| **espanso** | Text expansion with dates, clipboard, forms, regex triggers, cursor placement, per-app config† | YAML files |

### Recorders and clickers

| App | What it does best | Where it falls short |
|---|---|---|
| **TinyTask** | Record → play in two clicks, any speed, loop, tiny† | No real editing† |
| **Jitbit Macro Recorder** | Window-relative recording, schedules, IF window exists, export to EXE† | Dated; paid |
| **Macro Recorder (Bartels)** | Image and text detection, mouse path smoothing, labels, goto, variables† | Paid |
| **Pulover's Macro Creator** | Visual AHK generator: loops, IFs, image and pixel search, exports scripts† | Last release 2021†; cluttered |
| **OP / GS Auto Clicker** | Interval ± random offset, fixed or moving cursor, N times or until stopped† | Only clicks |
| **SikuliX** | Act on what is *seen*: wait for an image, click it, OCR† | Java; slow |

### Desktop and phone automation

| App | What it does best | Where it falls short |
|---|---|---|
| **Keyboard Maestro** | The best model: a macro is *triggers + actions + conditions*. About 35 trigger types, macro palette, named clipboards, a debugger with breakpoints and stepping† | macOS only† |
| **BetterTouchTool** | Conditional activation groups, key sequences, device triggers† | macOS only |
| **Power Automate Desktop** | UI-element automation, per-action error handling, breakpoints, *run from here*† | Heavy and slow; not for games |
| **Macro Express Pro** | Many trigger types, several macros at once, scheduling† | Dated |
| **RoboTask** | Event monitors: file, process, window, clipboard, pixel, idle, display† | Looks like an admin tool |
| **Stream Deck** | Multi-actions with per-step delay, *random action* pools† | Needs the hardware; no nesting† |
| **MacroDroid / Tasker** | *Trigger → constraints → actions*, local and global variables† | Android only |

## 2. What their users complain about, and the answer here

These shaped the design more than the feature lists did.

| Complaint | Where | Answer in Keyrondo |
|---|---|---|
| Can't edit several delays at once, can't paste numbers | Synapse 4† | Multi-select, then set / scale / add / randomise; paste a column of numbers |
| No random delays | Synapse† | Every delay can be a range |
| Start delay ignored: keys recorded during the countdown | Synapse† | The recorder isn't listening until the countdown ends |
| Toggled macro won't stop; "play once" can't be interrupted | Synapse† | Every wait is interruptible; a global panic key stops everything |
| Keys stay stuck after a macro | Synapse† | Each run tracks what it holds and releases it however it ends |
| Fixed delays drift | Synapse† | Delays are scheduled on an absolute clock, with a high-resolution timer |
| Only one Hypershift layer per profile | Synapse† | Any number of layers: hold, toggle or one-shot |
| Scan codes lost on import; old files unusable | Synapse† | Synapse XML import reads makecodes |
| Stops working after lock / unlock | Wooting† | The hook is reinstalled on unlock, on resume and every minute |
| The trigger's modifier leaks into the macro | Wooting† | Held trigger modifiers are released first |
| Shift+Arrow doesn't work | Wooting† | Extended-key flags are set for every navigation key |
| Pasting text doesn't restore the clipboard | Wooting† | The whole clipboard is saved and put back |
| Can't bind the scroll wheel, or modifiers + mouse buttons | Wooting† | Any key, button or wheel direction, with any modifiers |
| Accent / dead keys break | Wooting† | Translation never changes the keyboard state; AltGr's fake Ctrl is ignored |
| High RAM use, lag | Wooting† | Native C++, no browser engine |
| No loops, no "stop" | Wooting† | Full flow control |

## 3. The approach that came out of it

1. **Synapse's simplicity on top.** Record, see a list, fix the delays, bind it. Nothing else is needed for a basic macro.
2. **Keyboard Maestro's model underneath.** Triggers + constraints + actions, so the same macro can run from a key, a schedule, a window or a file.
3. **A visual programming list, not a script.** Flat blocks (If / Else / End) as in Pulover's and Power Automate, with expressions in any field for people who want AutoHotkey-like power.
4. **A real timeline.** None of the apps above shows a macro as overlapping press bars you can drag. EG Player already has a Resolve-style timeline; a macro is a natural fit for one.
5. **Debugger built in.** Breakpoints, step, run from here, live variables, log.

### Language and engine

| Option | Verdict |
|---|---|
| C# / WPF | Fine UI, but a managed runtime and garbage collector sit in the hook path. No SDK installed here |
| Python + Qt (as EG Player) | The same UI toolkit, but the GIL in a low-level hook adds delay to *every* keystroke on the PC |
| Rust + Tauri (as Wooting) | Fast core, but a browser engine for the UI (the RAM complaints above) |
| Electron | Same, heavier |
| **C++20 + Qt 6 Widgets + Win32** | **Chosen.** Native hooks, sub-millisecond timing, small footprint, and EG Player's exact stylesheet carries over |

Engine decisions that follow from Microsoft's guidance† and the notes above:

- Low-level hooks live on **their own time-critical thread** that only looks up a table and queues the event. Microsoft removes hooks that are slow.
- The **mouse hook is installed only when something needs it**, so gaming mice keep their polling rate.
- `SendInput` with **both virtual key and scan code**, which ordinary apps and Raw Input / DirectInput games both accept.
- Everything Keyrondo sends carries a **signature**, so it can never trigger itself.
- **High-resolution waitable timers** plus a short spin.

### Deliberately left out

- **Anything that hides from anti-cheat**: no drivers, no spoofing of hardware input. Many online games forbid macros, and Counter-Strike 2 kicks players for input automation such as Snap Tap†. Opposite-direction (SOCD) automation is left out too.
- **Windows' secure screens**: Ctrl+Alt+Del and UAC prompts can't be automated by design†. Neither can admin windows, unless Keyrondo itself runs as admin†.

## 4. The EG look, as studied from EG Player

Taken from `egplayer/theme.py`, `mainwindow.py`, `browser.py`, `timeline.py`, `transport.py`, `panels.py`:

- Fusion base. Background `#151517`, panels `#1d1d20` / `#242428`, borders `#2f2f34`, text `#d8d8dc` / `#8b8b93`, fields `#111113`.
- Accent orange `#ff7a3d`, second accent blue `#3d8bff`, playhead red `#ff4d3d`, clip blue `#3b5f9a`, clip green `#2f7d56`, selection `#3a2a22`.
- Segoe UI 9 pt; Consolas for time; Segoe Fluent Icons glyphs as icons, no images.
- Menu bar → page tabs with a 2 px orange underline → side panel / centre / inspector → timeline → transport → status bar with the version at the right.
- `PANEL TITLES` in dim letter-spaced capitals, 4 px radius, 4 px splitters that turn orange on hover.
- Dark rounded-square icon with one orange shape, one white shape, one grey shape.

## 5. Office and desktop automation (studied for 2.0, on 2026-12-01)

What the Automation side was built from. The same mark: † was read for this study, sources at the end.

### What the tools offer

| Tool | What was taken from it |
|---|---|
| **Power Automate Desktop** | Its groups of actions†: Excel, Word, Outlook, browser and UI automation, variables and data tables, text, PDF, files, folders, dialogs, databases. Each was gone through for what the Automation side needs |
| **UiPath** | Its advice on projects†: small flows that call each other, retries, one handler for what goes wrong, settings apart from the steps, passwords in the Windows Credential Store, names that say something, logs, a picture of the screen when it fails |
| **AutoHotkey** | What people use it for at work†: hotstrings, window layouts, clipboard tools, lookups. So its scripts run here, and stay on |

### What people miss, and the answer here

| Missing in Power Automate Desktop† | Answer in Keyrondo |
|---|---|
| Flows can't be kept as files, backed up or shared easily | `.keyrondo` files, daily copies, scripts included |
| No versions to go back to | A version every few minutes while you work |
| No documentation from a flow | *Write documentation…* |
| Nothing finds hard-coded passwords or weak spots | The check |
| Weak debugger, cramped editor | Breakpoints, step, live variables with tables, run from here, undo, notes on actions, multi-select, find by typing |
| Few figures about runs | Runs: results, times per step, export |
| Schedules and triggers need a paid plan or the cloud | All local: times, working days, files, mails, web address, other flows |
| Brittle browser automation | Elements by their text, label or a selector, waited for; forms by their labels; its own profile |

### What is automated most

34 examples of multi-program work were collected† (forms from PDFs, distributing reports, mail merge, mailed documents, customer data to
invoices, checking supplier invoices, bank reconciliation, daily figures from several workbooks, overdue notices, receipts, stock
mails, audit papers, price watching, booking confirmations, support mail, filing by content, contract dates, new colleagues, payroll
checks, project workspaces, columns into SQL lists, window layouts…). They became the 46 recipes; what needs a cloud service or an
ERP system was left out.

### What macros people share (2.1)

Collections were read for what people really use, and remade with Keyrondo's own actions; no code was taken over. For work: more than 200
VBA macros for Excel, Word, PowerPoint and Outlook†, the showcase and the well-known scripts of AutoHotkey†, some 300 small PowerShell scripts†, macros for
Keyboard Maestro and the Stream Deck†, flows for Power Automate†. For games: clickers, farming and fishing for survival games†, power and docking for
space simulators†, quick menus of open worlds†, pit commands of racing simulators†, cancelling animations in farming games†, chat commands that action RPGs allow†,
motions and links of fighting games, holding instead of pressing and the other way round†, timers and stream scenes.

Games differ in what they allow. Many action RPGs want one action for one key†; competitive shooters forbid automatic fire and movement; farming
while away is against the rules of most servers. So each one says what it's for, and what aims, shoots or hides by itself isn't there.

### Decisions

- **Office through its own interface** (COM), in instances of its own: works with the Office that is installed, shows nothing, closes itself. Tried with Microsoft 365.
- **The browser over the DevTools protocol**, without a driver to install. Chrome 136 and later only allow that with a profile that
  isn't the everyday one†; it's the only way here anyway.
- **Windows' UI Automation** for other programs, as screen readers use it: no pictures, no coordinates.
- **PDF, zip, SMTP, tables and JSON are written here**: no libraries beside Qt.
- **Nothing leaves the PC** that a flow doesn't send itself. Mails are shown first unless you choose otherwise.
- **Left out**: solving CAPTCHAs, hiding that a browser is automated, cloud services, anything that needs an account with Keyrondo.

## Sources

[Synapse macro guide](https://helpdeskgeek.com/how-to-create-assign-and-delete-macros-in-razer-synapse/) ·
[Synapse no-delay recording](https://mysupport.razer.com/app/answers/detail/a_id/537) ·
[Synapse: assigning macros](https://mysupport.razer.com/app/answers/detail/a_id/1751/kw/gaming) ·
[Synapse: multiple delays](https://insider.razer.com/razer-support-45/changing-multiple-delays-in-macro-88342) ·
[Synapse: random delays](https://insider.razer.com/razer-synapse-29/i-just-submitted-a-feature-request-ticket-for-random-delays-check-it-out-5967) ·
[Synapse: start delay](https://insider.razer.com/the-new-razer-synapse-razer-chroma-app-open-beta-53/macro-start-delay-is-ignored-when-recording-macro-46381) ·
[Synapse: toggle won't stop](https://insider.razer.com/razer-support-45/synapse-macro-doesn-t-stop-on-toggle-off-26616) ·
[Synapse: force stop](https://insider.razer.com/conversations/44409) ·
[Synapse: missing release](https://insider.razer.com/razer-support-45/playback-options-lacking-additional-mouse-up-when-play-while-key-pressed-is-selected-28044) ·
[Synapse: delays drift](https://insider.razer.com/razer-synapse-4-55/synapse-4-macro-delay-problem-89279) ·
[Synapse: import drops scan codes](https://insider.razer.com/razer-synapse-4-55/macro-import-drops-the-scancode-field-this-is-why-macros-show-raw-key-codes-92477) ·
[Synapse: export and import](https://mysupport.razer.com/app/answers/detail/a_id/1800/) ·
[Hypershift](https://mysupport.razer.com/app/answers/detail/a_id/1789/kw/grip) ·
[Second Hypershift request](https://insider.razer.com/razer-synapse-4-55/feature-request-hypershift-2-option-for-power-users-87364) ·
[G HUB onboard memory](https://support.logi.com/hc/articles/22102343233943) ·
[G HUB profiles](https://mundobytes.com/en/How-to-set-up-game-profiles-on-Logitech-G-Hub) ·
[iCUE macros and remaps](https://www.corsair.com/explorer/gamer/keyboards/how-to-add-macros-and-remap-keys-in-corsair-icue/) ·
[SteelSeries Engine 3.3.6](https://techblog.steelseries.com/2015/04/16/new-in-3.3.6.1.html) ·
[reWASD activators](https://www.rewasd.com/releases/release-3.1.0) ·
[reWASD rapid fire](https://help.rewasd.com/mapping-features/rapid-fire.html) ·
[Wooting macros](https://github.com/WootingKb/wooting-macros) and [issues](https://github.com/WootingKb/wooting-macros/issues) ·
AutoHotkey [Send](https://www.autohotkey.com/docs/v2/lib/Send.htm), [Hotkeys](https://www.autohotkey.com/docs/v2/Hotkeys.htm), [Hotstrings](https://www.autohotkey.com/docs/v2/Hotstrings.htm), [ImageSearch](https://www.autohotkey.com/docs/v2/lib/ImageSearch.htm), [hook](https://www.autohotkey.com/docs/v2/lib/InstallKeybdHook.htm) ·
[AutoHotkey vs Keyboard Maestro](https://appmus.com/vs/autohotkey-vs-keyboard-maestro) ·
[PowerToys Keyboard Manager](https://learn.microsoft.com/windows/powertoys/keyboard-manager) ·
[kanata](https://github.com/jtroo/kanata) · [QMK tap-hold](https://github.com/qmk/qmk_firmware/blob/master/docs/tap_hold.md) ·
[X-Mouse](https://www.filehorse.com/download-x-mouse-button-control/) · [espanso](https://github.com/espanso/espanso) ·
[TinyTask](https://sourceforge.net/app/tinytask/) · [Jitbit](https://www.jitbit.com/macro-recorder) ·
[Macro Recorder](https://macrorecorder.com/doc) · [Pulover's](https://github.com/Pulover/PuloversMacroCreator) ·
[auto clickers](https://medium.com/@autoclickerfree/the-7-best-auto-clickers-2023-a-comparison-to-help-you-choose-the-right-one-aa8a99b5863c) ·
[SikuliX](https://sikulix-2014.readthedocs.io/en/latest/basicinfo.html) ·
[Keyboard Maestro features](https://wiki.keyboardmaestro.com/manual/Features) and [triggers](https://wiki.keyboardmaestro.com/Triggers) ·
[BetterTouchTool changelog](https://mac.softpedia.com/progChangelog/BetterTouchTool-Changelog-66288.html) ·
[Power Automate recording](https://learn.microsoft.com/en-au/power-automate/desktop-flows/recording-flow) and [build 2509](https://learn.microsoft.com/en-us/power-platform/released-versions/power-automate-desktop/2509) ·
[Macro Express Pro](https://www.softpedia.com/get/System/Launchers-Shutdown-Tools/Macro-Express-Pro.shtml) ·
[RoboTask](https://robotask.com/help/introduction.htm) ·
[Stream Deck multi actions](https://www.elgato.com/explorer/products/stream-deck/how-to-use-multi-actions/) ·
[MacroDroid vs Tasker](https://apkpure.net/articles/macrodroid-vs-tasker-android-automation) ·
[LowLevelKeyboardProc](https://learn.microsoft.com/windows/win32/winmsg/lowlevelkeyboardproc) ·
[hooks on their own thread](https://devblogs.microsoft.com/oldnewthing/20150514-00/?p=45601) ·
[Valve and input automation](https://www.engadget.com/gaming/pc/valve-bans-razer-and-wooting-keyboard-automation-in-counter-strike-2-160502376.html) ·
[Power Automate Desktop actions](https://learn.microsoft.com/en-us/power-automate/desktop-flows/actions-reference) (and the pages on Excel, Outlook, Word, web, UI automation, variables, text, PDF, files and folders) ·
[weaknesses of Power Automate Desktop](https://www.wiseowl.co.uk/power-automate/blogs/power-automate-desktop/general/power-automate-desktop-weaknesses/) ·
[what its users ask for](https://learn.microsoft.com/en-us/answers/questions/5288922/missing-basic-features-in-power-automate-for-deskt) ·
[7 gaps of Power Automate Desktop](https://www.blueprintsys.com/blog/7-power-automate-desktop-gaps-and-how-blueprint-assess-solves-them) ·
[UiPath: project organisation](https://docs.uipath.com/studio/standalone/latest/user-guide/project-organization) ·
[RPA use cases](https://aimultiple.com/robotic-process-automation-use-cases) and [more](https://innowise.com/blog/rpa-use-cases-examples/) ·
[five AutoHotkey scripts for work](https://www.kdnuggets.com/5-autohotkey-scripts-for-data-scientists) ·
[remote debugging in Chrome](https://developer.chrome.com/blog/remote-debugging-port) ·
Excel macros: [Excel Champs](https://excelchamps.com/blog/useful-macro-codes-for-vba-newcomers/), [Spreadsheet Planet](https://spreadsheetplanet.com/useful-excel-macro-examples/), [Trump Excel](https://trumpexcel.com/excel-macro-examples/), [Excel Off The Grid](https://exceloffthegrid.com/excel-vba-macros/) ·
[Outlook samples](https://www.slipstick.com/outlook-developers/vba-samples/) ·
[AutoHotkey showcase](https://www.autohotkey.com/docs/v2/scripts/index.htm), [awesome AutoHotkey](https://github.com/ahkscript/awesome-AutoHotkey), [15 scripts](https://www.maketecheasier.com/favorite-autohotkey-scripts/), [top scripts](https://www.alphr.com/top-autohotkey-scripts/) ·
[PowerShell scripts](https://github.com/fleschutz/PowerShell) · [Keyboard Maestro library](https://wiki.keyboardmaestro.com/Macro_Library) · [Stream Deck ideas](https://www.elgato.com/explorer/products/stream-deck/how-to-be-more-productive-with-stream-deck/) ·
[desktop flows](https://learn.microsoft.com/en-us/power-automate/desktop-flows/create-flow) · [RPA by department](https://www.hyland.com/en/resources/articles/rpa-use-cases) ·
games: [clicker for survival](https://github.com/MMK21Hub/XAHK), [its tools](https://github.com/houdini101/AHK_Minecraft_Tools), [menus of an open world](https://github.com/2called-chaos/gtav-online-ahk), [power in space](https://forums.frontier.co.uk/threads/autohotkey-macros-for-pc-elite-mouse-keyboard-use.476640/), [farming](https://forums.stardewvalley.net/threads/a-better-animation-canceling-autohotkey-script.7391/), [pit macros](https://support.iracing.com/support/solutions/articles/31000170165-pit-macros-chat-commands),
[what an action RPG allows](https://www.pathofexile.com/forum/view-thread/2077975), [holding a key](https://steamcommunity.com/app/526870/discussions/0/2527030866875288130), [special moves](https://audiomushroom.itch.io/fighting-game-special-input-trainer-beta), [one-handed play](https://www.rewasd.com/blog/post/custom-controller-layout-for-accessibility-for-one-handed-use), [guidelines](https://gameaccessibilityguidelines.com/?p=63)
