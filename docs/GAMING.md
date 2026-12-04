# The Gaming side

Macros for keyboard, mouse and controllers: recorded, edited in a list and on a timeline, and played with exact timing.
Back to the [overview](../README.md) · [the Automation side](AUTOMATION.md) · [the Assistance side](ASSISTANCE.md)

![The editor and its timeline](macros.png)

![Bindings](bindings.png)

## A first macro

1. **Record** (`Ctrl+R`), do something, and press `Ctrl+Alt+F9` or *Stop*.
2. On the right, **Macro › Add trigger › Key or mouse button**, click the field and press a key.
3. That's it. Select several delays to change them together; drag bars in the timeline to change the rhythm.

The *Examples* folder has twelve macros to look at. Their triggers are off until you turn them on.

Besides keys and buttons, a macro can start with a **mouse gesture** (hold the right button and draw, say, ↓ →), a **spoken
command** (Windows' own speech recognition, on this PC) or a pad, key, knob or fader of a **MIDI controller** (press it once to
learn it).

## Macros from other programs

*☰ › File › Import* (`Ctrl+O`) reads Razer Synapse exports (`.xml`), Corsair iCUE profiles (`.cueprofile`) and TinyTask recordings
(`.rec`); *Import from Logitech G HUB* takes G HUB's macros from where G HUB keeps them. Steps Keyrondo has no equivalent for are
counted and left out. These formats are other companies' own and aren't documented: the importers were written from what others
found out about them, and haven't been tried with real files yet. A file that doesn't come over right is worth reporting.

## Ready-made macros

![Ready-made macros](ready.png)

The page **Ready-made** (`Ctrl+2`) has 524 of them, [listed here](LIBRARY.md#gaming-524). Search or choose a kind, set it on the right (your
keys, pauses, places on the screen, the game it's for), look at what it does, and press *Add it to my macros*. From then on it's
a macro like any other and can be changed. A key that another macro has already isn't taken away from it: the new one is switched off.

They were remade from what people share for AutoHotkey, Razer Synapse, Logitech G HUB, VoiceAttack and Stream Deck (see
[RESEARCH.md](RESEARCH.md)); no code of theirs is in here. What plays for you is marked *playing alone*, what some games allow and others don't
*online: look at the rules*. Left out: recoil control, aiming and shooting by itself, getting round idle kicks, and anything that hides.

## Keys

| | |
|---|---|
| `Ctrl+Alt+Esc` | **Stop everything**, from anywhere |
| hold `Esc` for 15 s | **Emergency stop**: everything that runs ends, whatever else is going on. Key or combination, time, or *as soon as it's pressed*: Settings |
| `Ctrl+Alt+Pause` | Hotkeys, bindings and snippets off / on |
| `Ctrl+Alt+F9` | Record: start and stop |
| `Ctrl+Alt+Space` | Run a macro by typing its name |
| `Ctrl+Shift+P`, `F1` | Find anything: commands, pages, tools, macros and flows |
| `Ctrl+Alt+F8` | Scan the game in front for its speed |
| `F5` / `Shift+F5` / `F6` / `F10` | Play / stop / pause / one action |
| `F9`, or click a line number | Breakpoint |
| `Ctrl+I`, or `Enter` in the list | Insert an action |
| `Ctrl+1` … `Ctrl+7` | Pages |
| `Ctrl+K` / `Ctrl+U` / `Ctrl+,` | Customise / accessibility / settings |

The first five can be changed in *File › Settings*.

## Devices

![The check of keyboard and mouse](keys.png)

The **Devices** page (`Ctrl+7`) has three parts:

- **Connected**: the keyboards, mice and controllers there are. Press something and the one it comes from lights up. A keyboard
  that has a mouse part, or a mouse with keys of its own, is one device; what a program such as G HUB made is marked as virtual.
- **Keyboard and mouse check**: every key, button and wheel notch as it arrives, with the time it was held, the time since the
  press before, the device, the repeats and its code; the last four seconds as bars; how many were held together, the average,
  shortest and longest press, the fastest second, the repeat delay and rate, how often each mouse reports, and **double
  presses** (a key that comes again within 30 ms of its release: a worn switch). Meanwhile hotkeys, bindings and snippets rest.
  Nothing of it is saved.
- **Controller check**: the controller **in 3D**, as a skeleton of grid lines in the colours of the window, with nothing behind
  it. It **follows the real one in your hands**: buttons light up and go down, sticks tilt, triggers turn as far as you pull
  them, and a tap shorter than a frame is seen as well. With several controllers it shows the one that's used (*Follow the one
  I use*). *Drawn as* makes it solid instead. Drag to turn it, the wheel zooms, and there are views from the front, top, back
  and sides; the arrow keys turn it, too. What was pressed before keeps a green edge, and pointing at a button says what it's
  called and how often it was pressed. **Both sticks** are shown on a grid of
  circles, squares and degrees with their position, their trail, where they rest and how round their edge is (*Stick zoom* shows the
  middle up to ten times as large), **both triggers** in percent and of 255, and every press with its time, how often it
  reports, battery and rumble.
- **Shown as**: there are 3D models of Xbox Series X|S, One, Elite and 360, PlayStation 5, 5 Edge, 4 and 3, Switch Pro, both
  Joy-Con, the GameCube controller and the ones made like it for the Switch (PowerA, HORI), Stadia, and a plain controller. Most of them are by people on Sketchfab: *Help › Credits*. If Keyrondo can't tell what a controller is, it asks: choose the one it looks like. The choice is
  remembered for that model, and the names of the buttons follow it; a wrong guess can be changed in the same place.

![The check of a controller](pad.png)

![The controllers in 3D](pads.png)

| Controller | How it's read |
|---|---|
| Xbox 360, One, Series X\|S, Elite, and others in Xbox mode | XInput, by cable, adapter or Bluetooth. Windows doesn't tell programs about the Share button and the paddles this way |
| PlayStation 4, 5 and Edge | their own reports, by cable or Bluetooth. Over Bluetooth, Mute and Edge's back buttons only once another program has switched it over |
| PlayStation 3 | with a driver that passes its reports on, or that makes it an Xbox controller |
| Switch Pro, Joy-Con (each half by itself) | their own reports, by cable or Bluetooth; asked to send everything |
| Stadia, 8BitDo and any other game controller | as Windows describes it. The buttons of an unknown one may be named differently; their numbers are shown |
| GameCube, with an adapter | Mayflash's, HuiJia's and similar ones in **PC mode**. Nintendo's own adapter, and others in *Wii U* mode, only with a driver that makes them a game controller |
| GameCube style for the Switch (PowerA, HORI) | as a Switch, Xbox or described controller. Windows can't tell that it looks like a GameCube one: choose it under *Shown as* |
| Switch 2, Wii | only with a driver that makes them a game controller |

The same controllers start macros (*Controller button*, also the triggers and the directions of the sticks): click the field
and press the button.

### A macro for certain devices

![The devices of a macro](devices.png)

On the right, **Macro › Devices › Add device**: choose one, or find it by pressing something on it. Every device has two ticks:

- **Takes input from it**: the macro's keys, mouse buttons, keys in a row, typed text and controller buttons only count when
  they come from one of these.
- **Works only while it's connected**: otherwise the macro is off, also from the menu and for times and programs, and its key
  does what it always does. If the device is taken out while the macro runs, the macro stops. Several: one is enough, or all.

A device is known by its model, so it can change its port; two of the same model are told apart. *Macro › Recording options*
has such a list as well: only what comes from the ticked devices is recorded. There is also a condition (*Device is
connected*) and a trigger (*A device is connected or removed*).

**What Windows allows**: for a mouse button it says which mouse it was even when the button is kept from programs. For a key it
says which keyboard it was only after letting the key through (tried out on Windows 11). So if you own several keyboards and
choose one of them, its key reaches the program in front as well. *Keep the key from programs even so* decides when the key is
let go instead: the macro starts then, and the same key of other keyboards arrives late. With only one keyboard connected, none
of this matters. Keys that another program sends are *Other software*; some keyboards and mice have a virtual device of their own.

## Frames

![A macro timed in frames](frames.png)

Under **Macro › Playback › Timing** a macro's times can be **frames** instead of milliseconds. What is there is converted
(once for where each press begins and ends, so that roundings don't add up; it can be undone).

- Delays, holding times, pauses and movements are whole frames. The list shows the frame each action happens on, the timeline
  has a line for every frame and snaps to them, and *At frame* in the inspector puts an action on a frame: what follows stays
  where it is, as long as there is room. *Wait for a frame* waits until frame 16 of the macro, whatever came before.
- All frames lie on one beat that begins with the macro, so nothing adds up: 200 frames at 144 a second end within 1.5 ms of
  where they belong. Something that takes longer (a picture to find) goes on with the next whole frame, and what is held for
  two frames is held for two.
- **Frame rate**: *Real pictures* counts what the game really draws (below). *The game's* is the rate of the game in front, as
  it was scanned or entered by hand. *My own* is a number of your own. In programs whose rate isn't known, the number below
  counts.
- A recording can be in frames (*Recording options*), and copying between macros converts.
- `frame` and `fps` are variables, and `frames(16)` is 16 frames in ms, also in macros timed in ms.

### Real pictures

With *Real pictures*, 16 frames are 16 pictures that the game draws, however long they take. Keyrondo reads them from outside
while the macro plays: a game comes round to ask Windows for its messages once per picture in most cases, and the moment it
does is when a new one begins. Every step happens a third of a picture later, so the game finds it at its next look at the
keys, every time.

- Where a game doesn't ask once per picture, its pixels on the screen are compared. As administrator, and only if you turn it
  on, Windows' own report of pictures is used where neither works.
- If nothing can be read, the macro plays as with *The game's*. It changes over by itself, in the middle of a macro as well.
- If the game **stands still** (a loading screen, a freeze), the macro goes on after 250 ms without it, so that no key stays
  down; how long is up to you.
- The **frame rate is shown** in the corner of the game's screen while such a macro runs (or always in games, or never), with
  a green dot while it's read, the frame the macro is on, and how many were missed. A missed one is a picture that went by
  before Keyrondo could act; the steps after it keep their length. The log has it too.
- **Switches**: as a whole and everything above under *Macro › Speed of games…*, per game under *Change…*, per macro under
  Playback.

### Which frame rate

*Macro › Speed of games…* finds it with every scan, and alone with *Only the frame rate* (8 seconds, nothing is pressed). It
compares the game's own pixels on the screen from picture to picture, and how often the game comes round to ask Windows for
input, and takes the one that fits. It counts over half a second again and again, so that a screen with another rate doesn't
matter:

- If the game is **steady** (nearly always at one rate), that's the one. 59.5 counts as 60, where games are capped.
- If it **varies**, it's the highest usual rate that the game always reaches, shown in red with the range. Frames in the macro
  and in the game only match if you cap the game there, in its settings or your graphics driver's.
- **By hand**: *Change… › Capped at*, when you know the cap better. Per macro it's *My own*.

Except with *Real pictures*, frames are counted from the macro's start, not from the game's own pictures, so an action can land
one frame beside its place, and where the frame rate changes they have nothing to do with each other. Keep what matters down
for at least two frames.

Measured in a made-up game, 100 presses that should be 7 pictures apart (99 gaps, each run while no other window came to the
front):

| Frame rate | *Real pictures* | *The game's* |
|---|---|---|
| 30, 60 | all exact | all exact |
| 144 | all exact, in 3 of 3 runs | 97 of 98 |
| 240 | all exact, or all but one | 96 of 99 |
| varying from 70 to 140 | all exact, in 7 of 7 runs | 14 to 15 of 99 |

The varying one was exact as well with 2,000 mouse messages a second in the game, and with 20 busy processes beside it. Three
earlier runs of it were off in 5 to 17 gaps or more: most likely another window was in front for a moment, which the log now says.

## Maximum speed

Tick *As fast as Windows allows* under **Macro › Playback**, or click the gauge beside the speed at the bottom right. All
delays and holding times are skipped, and what a macro sends goes to Windows in small batches. *Limit* can set a
limit of your own. Waiting for a window, a picture or a program still waits.

A press and its release are two inputs. Measured on the PC it was made on (`tests/bench.cpp`, with a window that counts
what arrives):

| | arrives per second | lost |
|---|---|---|
| Ordinary speed, no delays | 2 000 | 0 |
| As fast as Windows allows | 8 000 – 10 000 | 0 of 33 216 |
| *Even faster: own keyboard hook out* | 19 700 | 0 of 78 896 |
| Nonstop, without Keyrondo's short pauses (not offered) | 4 000, the rest late | up to two thirds |

- Windows asks every keyboard hook on the PC about every key that is sent, and that is what sets the limit. *Even faster*
  takes Keyrondo's own hook out after the first 1000 inputs of a macro and puts it back at its end. Meanwhile the stop key
  and a toggle's own key work; other hotkeys, bindings and snippets wait.
- Other programs' hooks (mouse and keyboard software) count as well. Mouse input has no such limit from keyboard hooks.
- `Ctrl+Alt+Esc` stops a macro at any speed, within about a millisecond; what is already on its way may take a moment.
- Faster than a program can handle is no use: a game at 60 frames a second looks at the keyboard every 17 ms and can miss
  a press that is shorter. Let Keyrondo scan the game (below); or use ordinary delays, they're exact down to fractions of a
  millisecond (`0.2`).
- From a hotkey to the first input takes about 0.1 ms. Turbo goes up to 1000 a second; the auto clicker has the maximum
  speed too.

### The cap for this PC

Every PC takes input at another speed, and sending faster than that loses some of it. So a macro at maximum speed has a
**Limit**:

| | |
|---|---|
| *Automatic for this PC* | the fastest speed at which nothing was lost or late on this PC |
| *My own* | at most so many inputs a second |
| *None* | standard values, no cap |

The first time you turn maximum speed on, Keyrondo measures this PC: a small window comes to the front and gets a key that
means nothing, in different portions and with different pauses, and counts what arrives. That takes 10 to 30 seconds; `Esc`
cancels it. It looks for the best portion and pause once with Keyrondo's keyboard hook in and once with it out, tries the
fastest one again for longer, and sets the cap a little below it. On another PC, with another processor or after a new
Windows it measures again.

*Macro › Speed of this PC…* shows the result, measures again, and has the switch: turned off (also in *File › Settings*),
nothing is measured by itself and *Automatic* plays like *None*. It measures only while Keyrondo is in front, no macro runs
and no blocked game is open, and stops if another window comes to the front. Programs can be slower than the measuring
window; give a macro its own limit for those.

### Speed of games

![Speed of games](gamespeed.png)

*Macro › Speed of games…* (`Ctrl+G`). What Windows takes isn't what a game takes. Most games look at the keys once per
picture: a press that begins and ends between two pictures never happened, and two presses without a picture in between are
one. So every game has two numbers, how long a key has to be **down** and how long **up**, and Keyrondo finds them:

| | |
|---|---|
| *Only the frame rate* | 8 seconds, nothing is pressed (see *Frames*) |
| *Only look* | 8 seconds, nothing is pressed. Measures how often the game draws (with Windows' screen duplication, as screen recorders do) and how long it takes until it asks Windows for messages again (the empty message Windows itself uses to see whether a program hangs). An estimate, a little above the slowest of 20 pictures. |
| *Test with a key that switches or goes round* | 1 to 2 minutes. A key such as inventory, map, crouch or next weapon |
| *Test with a key, and one that undoes it* | 1 to 2 minutes. A letter and Backspace in the chat box, Down and Up in a menu |

A test presses the key slowly a few times and remembers what each step looks like on the screen (parts of the picture that
move by themselves don't count). Then it presses faster and faster, in bursts, and the screen shows how many arrived: first
the shortest press, then the shortest pause, then both together in some hundred presses until none is lost, plus a margin.
It stops when you press a key, when the game isn't in front any more, with `Esc` and with a blocked game.

- Start it in the dialog (it brings the game to the front and counts down), or with `Ctrl+Alt+F8` in the game.
- **In a scanned game** macros, turbo and the auto clicker keep keys down and up for at least that long. Slower macros don't
  change. Other programs don't notice. Every game has its tick, the whole thing has a switch (also in *File › Settings*), and
  each macro has *Not faster than a game can take* under Playback. The cap for this PC applies as well.
- Numbers can be changed or entered by hand. After changing a game's frame rate, scan it again.
- It looks at the screen and presses keys, like any macro. It puts nothing into the game, reads none of its memory, and hides
  nothing. In a game on the blocked list there is nothing to scan.
- Tried on made-up games: at 60 pictures a second it found 18.5 ms down and up (27 presses a second), at 144 it found 8.6 ms
  (58). At maximum speed 150 of 150 presses arrived with that, and 0 and 1 of 150 without.
- What a key does counts: one with an animation gives the speed of the animation. Choose one that acts at once.

## Tools

![Tools](tools.png)

*Tools* has 19 small tools in a list, in groups, with the one chosen beside it. A tool works only while it's shown, unless it
runs (an auto clicker, the key tester, a window kept on top). The emergency stop ends the clickers, the tests, *Watch a spot*
and what is shown on the screen.

| Group | Tools |
|---|---|
| **Click and press** | *Auto clicker* and *Auto presser*: an interval ± random or maximum speed, a number of times or a time limit, where the pointer is or a fixed place; *Make it a macro* |
| **Under the pointer** | the position on the screen and in the window, the colour, the window and the button or field there, each with *Copy*; `Ctrl+Shift+C` copies from anywhere while it's shown; positions as `812, 440`, `{x: 812, y: 440}` or `x=812 y=440`; *Use in a macro* puts a move or a click into the macro or flow that's open, after what's selected. *Colours* keeps colours as hex, RGB, HSL and `0xBBGGRR`; *Screen ruler* measures between two points or to the edges of what's under the pointer; *Text from the screen* reads an area; *Watch a spot* sounds when an area changes |
| **Test** | *Key tester*, *Rollover* (steps of 4 to 6 keys held at once; it names blocked keys and ghost keys), *Click speed* (5, 10 or 30 s, the best kept), *Reaction* (five rounds and their average) |
| **Windows** | *Keep on top*, and `Ctrl+Win+T` for the window in front if you want; *Exact size* of the picture inside or of the whole window, in the middle or at a place, and back; *Borderless* on its whole monitor, never for a game on the blocked list |
| **Time** | *Stopwatch and countdown* with laps, a small window on top and a hotkey of your own; *Keep awake* while a macro runs, for a while or until turned off (Windows is asked not to sleep; nothing is pressed); *Free hotkeys*: whether a combination is Keyrondo's, Windows' own or taken by another program |
| **Showing** | *Keys on screen*: what's pressed, at the bottom of the screen, and clicks go through; letters typed on their own aren't shown unless you ask, since they may be a password. *Input overlay*: keyboard and mouse or the controller, live, in a window of its own for a Window Capture in OBS |

### The key tester

It runs until it's stopped: *Stop*, Esc held for two seconds, or the emergency stop. Every key, mouse button and wheel notch gets
a line: the time since the one before, the key, the modifiers held, down or up, how long it was held, repeats, the virtual key, the
scan code, extended or not, whether it was kept or passed on, and the device. With *Keep the keys from other programs* nothing
else gets them (left clicks still go through, so that *Stop* can be clicked); without it, keys do what they always do as well.
*Copy all* copies the lines as tab-separated text.

- Tried live with F21 to F24: kept keys reach neither the window nor the macros, the times held are right, and the emergency stop
  ends it while it keeps the keys. Let through, the window gets them and the device is named.
- While it keeps the keys, raw input rests, so the device stays empty. Devices, timings and statistics are on *Devices*.

## Blocked games

![Blocked games](games.png)

*Macro › Blocked games…* (`Ctrl+B`). While one of the games on the list is running, everything that runs stops, hotkeys,
bindings, snippets, triggers and recording are off, and the keyboard and mouse hooks are taken out. It comes back by itself
when the game closes. Keyrondo can also quit instead.

- Add a game with its `.exe` (or drop it on the list, also a shortcut), from the running programs, or by name. If the file
  only starts the real game, as with many Unreal games, the real one is added too.
- Untick a game to leave macros on in it, or switch the whole thing off there, in the settings, or in the notification area.
- The standard list has 22 executables of online games with anti-cheat or rules against automation. It isn't complete, and
  being on it doesn't mean that a game bans every macro: the game's own rules count.
- It keeps macros from going off by accident and hides nothing. Only process names are looked at, once a second.

