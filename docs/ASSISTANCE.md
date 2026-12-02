# The Assistance side

Assistance works on your own input while you use it: it cleans, steadies and limits what keyboard, mouse and controllers send.
It never aims, fires or presses anything for you; it holds back, lets go early or a little later, shortens, and gives back
what you are still holding.
Back to the [overview](../README.md) · [the Gaming side](GAMING.md) · [the Automation side](AUTOMATION.md)

![The overview of Assistance](assist.png)

`Alt+3`, or *Assistance* at the top left. It's **off** until you turn it on, and `Ctrl+Alt+F12` turns it on and off from anywhere
(the key can be changed on *Profiles*). The emergency stop turns it off as well. No drivers: nothing is installed.

| Page | What's there |
|---|---|
| **Overview** | on or off, *Pause for 5 minutes*; keyboard, mouse, controller and profile at a glance; what's on now; live: what your hand holds against what programs see, the pointer's speed, the delay Assistance added; the session's changes as bars and a log; what to look at; the profiles; *Try it*, *Measure me*, a lock for cleaning, *No Assistance in this program* |
| **Keyboard** | SOCD, one at a time, overlaps, taps, holding, keys off, and the rest below |
| **Mouse** | steadiness, angle snapping, aim help, slowdown over targets, clicks, wheel, monitors, pointer speed, sensitivity help |
| **Controller** | a controller as keyboard and mouse, with its sticks, triggers and buttons shaped first |
| **Try it** | before and after, side by side; *Measure me* suggests settings |
| **Profiles** | one for every program, and one for each program or game that wants something else; presets |
| **Activity**, **Devices** | the same as on the other sides |

## Where it works

> **Games that only take raw input** read the mouse directly, past every program. Valorant, Counter-Strike 2 and Apex Legends
> are some; most shooters are. There the pointer's features only work with *In games that read the mouse directly* on, as a
> correction from software, which some games ignore. Controllers are never changed inside games: *Controller as keyboard and
> mouse* plays them as keys and pointer instead. In Minecraft (Java) raw input is an option: with it off, the pointer's
> features reach it.

| Example | What is known |
|---|---|
| Valorant | raw input since launch (Riot's patch notes 3.07) |
| Counter-Strike 2 | always raw input, the setting is gone (players' reports) |
| Apex Legends | raw input (Liquipedia) |
| Minecraft (Java) | an option in its mouse settings |

A quick way to find out for any game: turn angle snapping to full strength in the game's profile, look around, and see whether
it's different.

**Online:** SOCD, aim help and the slowdown over targets go against the rules of many competitive games; Counter-Strike 2 kicks
players for automation of several actions from one input, and Call of Duty's policy names input mapping software. Assistance is
off while a game of the blocked list runs (*Macro › Blocked games*), and the slowdown over targets only works in games you
confirm as played alone or with friends, never in a blocked one. Keyrondo does nothing to hide what it does.

## Keyboard

| Feature | What it does |
|---|---|
| **SOCD** | two opposite keys held at once: the last one, the first one, neither, or always one of them wins; the other comes back when the winner is let go, or not |
| **One at a time** | of a group, such as the weapon keys, only one is down; optionally with a gap between one and the next |
| **Cut short overlaps** | the next key lets go of the last one at once; held longer, it was meant, and it comes back |
| **Pressed together** | two keys within a few ms arrive together: clean diagonals |
| **Longer taps** | a very short tap is held a little longer, so that a game at few frames a second sees it |
| **Held through gaps** | a short let-go while holding doesn't count (worn switches, shaking hands) |
| **Double presses**, **Brushes**, **Overlap keys** | for typing with a worn keyboard or a motor impairment; overlap keys is what research proposes where Windows' slow keys help little |
| **Hold becomes toggle**, **Toggle becomes hold** | for games that only know one of them |
| **Next key only**, **Capitals for one word**, **Tap or hold** | modifiers one after another; capitals until the word ends; a key that types itself when tapped and is a modifier while held, never in the middle of fast typing |
| **One-handed keyboard** | half the keyboard, the other half mirrored while the space bar is held (Half-QWERTY) |
| **Repeating** | own delay and speed per program, only the last key, or none |
| **Same place on every layout** | a game's W A S D stays where it is on AZERTY, QWERTZ or Dvorak |
| **Keys off** | the Windows key, Alt+Tab, Alt+F4 … in a game; also only while other keys are held |
| **Stuck keys** | keys Windows still takes for held, when nobody holds them, are let go when the program in front changes |
| **Let through** | everything unchanged while a key is held |

How: in Keyrondo's own keyboard hook, before hotkeys, bindings and text snippets, which see the cleaned keys. What is let go
first is sent from inside the hook and reaches programs before the key that caused it (measured with raw input: the order is
kept). What is held back or sent again counts as sent by a program; a few games ignore that.

**Choosing keys.** Every setting that takes keys has *Choose…* beside it: a drawn keyboard and mouse to click, or *Press the keys
instead*. Pairs and groups get a colour and a number each; for combinations Ctrl, Shift, Alt and Win stay down on the picture for
the next key; one key is replaced by the next one clicked. Typing the names still works.

![Choosing keys on a drawn keyboard](assist-keypick.png)

## Mouse

| Feature | What it does |
|---|---|
| **Steadiness** | steady when slow, quick when fast (the 1€ filter); a moving average; a pulled string for drawing; a tremor filter |
| **Angle snapping**, **Axis lock**, **Hand angle** | straight lines when close to straight; only across or up and down while a key is held; every movement turned for a mouse held at a slant |
| **Slower when the path wobbles** | the Angle Mouse: slower as the direction keeps changing; in its study, 10.3 % more throughput for people with motor impairments |
| **Slower while held**, **Soft landing** | precision on a key; slower at the end of a quick movement |
| **Aim help** | while the aim button is held: slower, soft landing, slower on wobble. It knows no targets |
| **Slowdown over targets** | aim assist as consoles have it, without the pull: slower while the crosshair has the colour it has over an enemy. Only a few pixels in the middle are looked at. Only in games you add as played alone or with friends |
| **Pointer paths**, **Bumps**, **Steady clicks** | jumps and doubled reports left out; a small movement after a rest doesn't count; still while a button goes down, no second button by mistake, no clicks while moving fast (in its study 9 of 11 people with motor impairments preferred it) |
| **Wheel**, **Double clicks of a worn mouse**, **Holding a button** | wrong direction and doubled notches out, speed, sideways; chatter of a button; drag lock |
| **Monitors**, **Pointer stays in the game**, **Pointer speed** | sticky edges, going round, the same speed on monitors of different sizes; the pointer kept in the game's window; Windows' pointer speed while a program is in front, put back afterwards (also after a crash, at the next start) |
| **Dwell click**, **One-button pointer** | desktop only: holding still clicks; two lines run across the screen and a key stops them |
| **In games that read the mouse directly** | the changes go out as corrections that raw input reports. Measured: raw input reported exactly the movement asked for |
| **Sensitivity help** | DPI from a measured distance, centimetres per turn, the same feel in another game |
| **Raw input for old games** | for an old game that reads the pointer: one count of the mouse is one pixel while it's in front, the numbers raw input would give. Below |

### Raw input for old games

A game decides for itself how it reads the mouse, and nothing from outside can make it use raw input; Keyrondo doesn't go into
games. What it can do is give the pointer such a game reads the numbers raw input would: while the game is in front, Windows'
pointer speed is 6 of 11 (one count, one pixel) and *Enhance pointer precision* is off, and both are put back afterwards.
*Slower still* divides the movement exactly, carrying what's left to the next report, for a game that's too fast even at its
lowest setting. The *Old game, 1:1 mouse* preset turns it on.

- **What the game reads** is guessed from outside: DirectInput among the modules it has loaded, or a pointer it keeps putting
  back in the middle of its window. Raw input itself can't be seen, so it stays a guess. The Overview says when a game seems to
  read the pointer while *Enhance pointer precision* is on.
- **Windows' scaling.** At a display scale above 100 %, Windows may stretch an old game's picture, and the pointer then moves by
  more or less than a pixel a count. *Set it for this game* writes, after asking, the same setting as the game's *Properties ›
  Compatibility › Change high DPI settings › Override high DPI scaling behaviour: Application*, for you only. *Take it away*
  removes just that and leaves the game's other compatibility settings as they were. It counts from the game's next start.

## Controller

Games read controllers themselves, so nothing changes a controller inside a game. **Controller as keyboard and mouse** plays it as
keys and pointer, and then everything else works on it: **shape of the stick** (dead zone, circle put right, square, 4 or 8
directions, no snap-back, smoothing), **triggers** (where they count, letting go as soon as they ease off, a second stage),
**SOCD** for the D-pad and triggers, **hold becomes toggle**, **double presses**, **two controllers as one**, **one-handed** (sticks
swapped or moved), and the **gyro** of a DualSense, DualShock 4 or Switch Pro as a pointer. The game still sees the controller
too: turn it off there, or play that game with keyboard and mouse. Drift and noise are measured with the check on *Devices*.

**Bound on its picture.** With *Controller as keyboard and mouse* chosen, the controller is drawn: click a part, or press it on the
controller, then press the key it should play, or choose it on the drawn keyboard. What each part plays is written on the picture
and listed below it. A stick plays W A S D, the arrows, the pointer, the wheel or nothing; a trigger gets the point where it counts
and a second stage with a key of its own. A right click on a part offers *hold becomes toggle*, SOCD with its opposite and double
presses. *Type it instead* shows the buttons as text.

![The controller bound on its picture](assist-padbind.png)

Windows' own gamepad injection was tried for controllers in games: it made a controller that no program saw (XInput, raw
input, winmm, Windows.Gaming.Input), and it needs developer mode or a packaged app. It isn't used.

## Profiles and presets

![Profiles](assist-profiles.png)

The first profile whose program is in front counts; *Every program* for the rest. Presets add what they need to a profile:
fighting games, platformers, shooters (single-player), strategy, drawing, shaking hands, one hand, a worn keyboard, a worn mouse.

## Try it and Measure me

Assistance rests while *Try it* is open. Move the pointer and type in the area: grey is your hand, orange what the chosen profile
makes of it. *Measure me* looks for double presses, overlaps, very short taps, movement while clicking, shaking and a wheel that
jumps, and suggests settings; nothing is changed until you choose *Use*.

## Measured, and not tried

| | |
|---|---|
| Order | keys sent from inside the hook reach raw input before the key the hook was called for; sent after it returns, after it |
| SOCD | with the real hook and a window of its own: F21 held, F22 pressed: the window gets F21 let go, then F22; F22 let go: F21 again. 0.98 ms from the press to the window, against 0.71 ms without Assistance (median of 5) |
| Corrections | raw input reported exactly what was asked for (two thirds of each movement), each correction before the next movement |
| Cost | with every feature on: 0.34 µs for each movement of the mouse, 0.17 µs for each key |
| Old games | the scaling setting written, read and taken away again under a key of the tests' own, keeping what was there; the division: 101 counts at 50 % gave exactly 50.5 |
| Limit | in Keyrondo's own window, while the keyboard is also read as raw input (the *Devices* page, macros limited to certain keyboards), Windows leaves Keyrondo's hook out, and Assistance with it |
| Not tried | any game; a real controller as keyboard and mouse; the gyro (its scales are those others use); the crosshair in a real game; dwell clicks and the one-button pointer on several monitors; pointer speed after a crash; raw input for old games, and the guess of what a game reads, with any real game; choosing a part by pressing it on a real controller |
