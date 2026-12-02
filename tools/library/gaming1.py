"""Gaming: movement, holding, clicking, skills, fighting games."""
from lib import *

side("game")
RUN = K("run", "Key to run forward", "W")

# ================================================================================================ movement
cat("Movement", "keydown")
M("Auto-run", "Holds the run key until you press the hotkey again.", "+@run 1000", ps=[RUN], key="NumLock", mode="toggle", games="RPGs, survival, open worlds")
M("Auto-run with sprint", "Holds run and sprint together until you press the hotkey again.", "+@run 40 +@sprint 1000", ps=[RUN, K("sprint", "Key to sprint", "LShift")], key="F6", mode="toggle", games="RPGs, survival")
M("Run, with a tap of sprint now and then", "Runs forward and taps sprint again whenever stamina should be back.", "+@run 100 @sprint 2000 2000 2000", ps=[RUN, K("sprint", "Key to sprint", "LShift")], key="F6", mode="toggle", games="action RPGs")
M("Run until you touch the run key", "Runs by itself. Pressing the run key yourself takes over again.", "+@run 300", loop(held("@run", neg=True), "50"), "-@run", ps=[RUN], key="NumLock", games="any first or third person game")
M("Run in bursts", "Sprints for a while, walks for a while, so that stamina never runs out.", "+@run +@sprint :@on -@sprint :@off", ps=[RUN, K("sprint", "Key to sprint", "LShift"), N("on", "Sprint for", 4000), N("off", "Then walk for", 3000)], key="F6", mode="toggle", games="survival, action RPGs")
M("Walk toggle", "Holds the walk key until you press the hotkey again: quiet steps without a sore finger.", "+@walk 1000", ps=[K("walk", "Key to walk", "LAlt")], key="CapsLock", mode="toggle", games="stealth, RPGs")
M("Crouch toggle", "Turns a game's hold-to-crouch into press-to-crouch.", "+@crouch 1000", ps=[K("crouch", "Key to crouch", "LCtrl")], key="C", mode="toggle", games="shooters, stealth")
M("Prone toggle", "Turns hold-to-lie-down into press-to-lie-down.", "+@prone 1000", ps=[K("prone", "Key to lie down", "Z")], key="X", mode="toggle", games="shooters")
M("Sprint toggle", "Turns hold-to-sprint into press-to-sprint.", "+@sprint 1000", ps=[K("sprint", "Key to sprint", "LShift")], key="CapsLock", mode="toggle", games="any")
M("Sprint as long as you walk", "Holds sprint whenever the run key is down, and only then.", iff(held("@run"), "+@sprint", other=["-@sprint"]), "30", ps=[RUN, K("sprint", "Key to sprint", "LShift")], key="F7", mode="toggle", games="any")
M("Lean left, toggle", "Leans until you press again.", "+@lean 1000", ps=[K("lean", "Key to lean", "Q")], key="Alt+Q", mode="toggle", games="tactical shooters")
M("Lean right, toggle", "Leans until you press again.", "+@lean 1000", ps=[K("lean", "Key to lean", "E")], key="Alt+E", mode="toggle", games="tactical shooters")
M("Crouch jump", "Jumps and crouches in the air, for ledges that are a little too high.", "@jump:40 60 +@crouch 450 -@crouch", ps=[K("jump", "Key to jump", "Space"), K("crouch", "Key to crouch", "LCtrl")], key="M5", games="classic shooters, speedruns")
M("Long jump", "Run, crouch and jump in the rhythm old shooters want for a long jump.", "+@run 350 +@crouch 30 @jump:40 250 -@crouch -@run", ps=[RUN, K("jump", "Key to jump", "Space"), K("crouch", "Key to crouch", "LCtrl")], key="Alt+Space", games="classic shooters, speedruns", rules="online")
M("Jump again and again while held", "Keeps jumping as long as you hold the key.", "@jump:30 :@gap", ps=[K("jump", "Key to jump", "Space"), N("gap", "Between", 90)], key="M5", mode="hold", games="platformers, sandbox", rules="online")
M("Double jump", "Two jumps with the right pause in between.", "@jump:40 :@gap @jump:40", ps=[K("jump", "Key to jump", "Space"), N("gap", "Between", 180)], key="M5", games="platformers")
M("Triple jump", "Three jumps in the rhythm you set.", "@jump:40 :@one @jump:40 :@two @jump:60", ps=[K("jump", "Key to jump", "Space"), N("one", "Between the first two", 420), N("two", "Between the last two", 420)], key="Ctrl+Space", games="platformers")
M("Jump and dash", "Jumps, then dashes at the top.", "@jump:40 :@gap @dash:40", ps=[K("jump", "Key to jump", "Space"), K("dash", "Key to dash", "LShift"), N("gap", "Dash after", 190)], key="M5", games="platformers, action")
M("Wall jump, left and right", "Alternates direction and jump, to climb between two walls.", "+A @jump:50 -A :@gap +D @jump:50 -D :@gap", ps=[K("jump", "Key to jump", "Space"), N("gap", "Between", 260)], key="F8", mode="hold", games="platformers")
M("Dodge to the left", "Double tap to the left.", "@left:30 40 @left:30", ps=[K("left", "Left", "A")], key="Alt+A", games="action RPGs")
M("Dodge to the right", "Double tap to the right.", "@right:30 40 @right:30", ps=[K("right", "Right", "D")], key="Alt+D", games="action RPGs")
M("Dodge back", "Double tap backwards.", "@back:30 40 @back:30", ps=[K("back", "Back", "S")], key="Alt+S", games="action RPGs")
M("Dodge forward", "Double tap forward.", "@run:30 40 @run:30", ps=[RUN], key="Alt+W", games="action RPGs")
M("Roll through and come back", "Rolls forward, turns and rolls back to where you were.", "+W 20 @roll:40 -W 650 +S 20 @roll:40 -S", ps=[K("roll", "Key to roll", "Space")], key="M4", games="action RPGs")
M("Three rolls", "Rolls three times, as far apart as your game needs.", "@roll:40*3/@gap", ps=[K("roll", "Key to roll", "Space"), N("gap", "Between", 620)], key="M4", games="action RPGs")
M("Slide", "Sprints, then crouches into a slide.", "+@sprint 120 @crouch:350 60 -@sprint", ps=[K("sprint", "Key to sprint", "LShift"), K("crouch", "Key to crouch", "LCtrl")], key="M4", games="single-player shooters", rules="online")
M("Step left and right", "Moves from side to side while you aim, for solo target practice or an NPC fight.", "+A 260~420 -A +D 260~420 -D", key="F8", mode="toggle", games="single-player shooters, training", rules="online")
M("Circle around", "Keeps turning while it moves sideways: round a boss or a target dummy.", "+@side", a("mouse.turn", x=P("turn"), y=0, ms=40), "20", ps=[K("side", "Sideways key", "D"), N("turn", "Turn by", -14, "", -500, 500, "Negative: to the left")], key="F8", mode="hold", games="action RPGs, shooters", rules="alone")
M("Walk a square", "Forward, right, back, left, again and again. For steps counters, egg hatching and other walking quests.", "+W :@len -W 60 +D :@len -D 60 +S :@len -S 60 +A :@len -A 60", ps=[N("len", "Each side", 1200)], key="F8", mode="toggle", games="RPGs, monster collecting", rules="alone")
M("Back and forth", "Walks to and fro until you stop it.", "+@one :@len -@one 60 +@two :@len -@two 60", ps=[K("one", "First way", "Left"), K("two", "Second way", "Right"), N("len", "Each way", 900)], key="F8", mode="toggle", games="monster collecting, training", rules="alone")
M("Zigzag run", "Runs forward and weaves a little.", "+@run +A 300 -A +D 300 -D", ps=[RUN], key="F8", mode="hold", games="action", rules="online")
M("Swim up", "Holds the key that brings you to the surface until you press again.", "+@up 1000", ps=[K("up", "Key to swim up", "Space")], key="F8", mode="toggle", games="survival")
M("Climb by itself", "Holds forward and taps jump while climbing.", "+@run @jump:30 :@gap", ps=[RUN, K("jump", "Key to jump", "Space"), N("gap", "Between jumps", 700)], key="F8", mode="hold", games="open worlds, survival")
M("Glide and fall", "Opens and closes the glider in turns, to go down quickly without harm.", "@glide:40 :@open @glide:40 :@fall", ps=[K("glide", "Key of the glider", "Space"), N("open", "Open for", 350), N("fall", "Fall for", 700)], key="F8", mode="hold", games="open worlds")
M("Quick turn around", "Turns you by 180°. Set how far your game turns once.", a("mouse.turn", x=P("x"), y=0, ms=P("ms")), ps=[N("x", "Movement for 180°", 2400, "", -50000, 50000, "Try until it's exactly half a turn"), N("ms", "In", 60)], key="M4", games="shooters, horror", rules="online")
M("Run away", "Turns around, sprints, and jumps once.", a("mouse.turn", x=P("x"), y=0, ms=80), "+@run +LShift 400 Space:40 1600 -LShift -@run", ps=[N("x", "Movement for 180°", 2400, "", -50000, 50000), RUN], key="F9", games="survival, horror")
M("Peek and go back", "Steps out, waits, and steps back behind cover.", "+@side :@out -@side :@look +@other :@out -@other", ps=[K("side", "Out", "D"), K("other", "Back", "A"), N("out", "Step for", 260), N("look", "Stay for", 500)], key="M4", games="single-player shooters", rules="online")

# ========================================================================================== hold and toggle
cat("Hold and toggle", "toggle")
for nm, btn, k, about in (("Left button held", "LMB", "F6", "mining, shooting, digging"), ("Right button held", "RMB", "F7", "aiming, blocking, eating"), ("Middle button held", "MMB", "F8", "turning the camera")):
    M(nm, f"Holds the {nm.split()[0].lower()} mouse button until you press again: {about}.", f"+{btn} 1000", key=k, mode="toggle", games="survival, sandbox, simulators")
M("Both mouse buttons held", "Holds left and right together, as some games walk with.", "+LMB 20 +RMB 1000", key="F8", mode="toggle", games="MMOs")
M("Any key held", "Holds whatever key you choose until you press again.", "+@key 1000", ps=[K("key", "Key to hold", "E")], key="F8", mode="toggle")
M("Two keys held", "Holds two keys together until you press again.", "+@one 30 +@two 1000", ps=[K("one", "First key", "W"), K("two", "Second key", "LMB".replace("LMB", "LButton"))], key="F8", mode="toggle", games="mining, vehicles")
M("Three keys held", "Holds three keys together until you press again.", "+@one 30 +@two 30 +@three 1000", ps=[K("one", "First key", "W"), K("two", "Second key", "LShift"), K("three", "Third key", "Space")], key="F8", mode="toggle")
M("Aim toggle", "Press once to aim, again to stop: for games that only know holding.", "+RMB 1000", key="V", mode="toggle", games="shooters")
M("Aim while held, for games that toggle", "The other way round: presses the aim key when you press, and again when you let go.", part("press", "@aim:30"), part("release", "@aim:30"), ps=[K("aim", "The game's aim key", "RButton")], key="M5", mode="sequence", games="shooters")
M("Crouch while held, for games that toggle", "Presses the crouch key when you press and again when you let go.", part("press", "@crouch:30"), part("release", "@crouch:30"), ps=[K("crouch", "The game's crouch key", "C")], key="M4", mode="sequence", games="shooters, stealth")
M("Anything while held, for games that toggle", "Presses a key when you press yours and again when you let go.", part("press", "@key:30"), part("release", "@key:30"), ps=[K("key", "The game's key", "Tab")], key="M5", mode="sequence")
M("Push to talk, toggle", "Press once to talk, again to stop. A tone says which.", beep(900, 80), "+@talk 1000", ps=[K("talk", "Push-to-talk key", "V")], key="M4", mode="toggle", games="voice chat", play={"gapMin": 3600000})
M("Push to mute", "Holds the mute key only while yours is held.", part("press", "+@mute"), part("release", "-@mute"), ps=[K("mute", "Mute key", "M")], key="M5", mode="sequence", games="voice chat")
M("Block until it's over", "Holds block for as long as you set, then lets go by itself.", "+@block :@ms -@block", ps=[K("block", "Key to block", "RButton"), N("ms", "Block for", 1500)], key="Q", games="action RPGs")
M("Charged attack", "Holds attack exactly as long as a full charge takes.", "+@attack :@ms -@attack", ps=[K("attack", "Key to attack", "LButton"), N("ms", "Charge for", 1200)], key="M4", games="action RPGs")
M("Charge, let go, charge again", "Full charges one after the other as long as you hold the key.", "+@attack :@ms -@attack :@rest", ps=[K("attack", "Key to attack", "LButton"), N("ms", "Charge for", 1200), N("rest", "Rest for", 250)], key="M4", mode="hold", games="action RPGs, bows")
M("Draw the bow and shoot", "Draws for as long as a full shot takes and lets go.", "+LMB :@ms -LMB 200", ps=[N("ms", "Draw for", 1100)], key="M4", mode="hold", games="RPGs, survival", rules="online")
M("Hold the map open", "Shows the map while your key is held, in games where the map toggles.", part("press", "@map:30"), part("release", "@map:30"), ps=[K("map", "Map key", "M")], key="Tab", mode="sequence")
M("Let go of everything", "Lets go of the keys that tend to get stuck: Shift, Ctrl, Alt, Win, W, A, S, D and both mouse buttons.", "-LShift -RShift -LCtrl -RCtrl -LAlt -RAlt -LWin -W -A -S -D -LMB -RMB", osd("Let go of everything", 900), key="Ctrl+Shift+F12", icon="shield")

# ================================================================================================= clicking
cat("Clicking", "mouse")
for nm, ms, k in (("10 clicks a second", 100, "F8"), ("20 clicks a second", 50, "F8"), ("5 clicks a second", 200, "F8"), ("One click a second", 1000, "F8")):
    M("Auto clicker: " + nm, f"Clicks {nm.lower().replace(' clicks', ' times').replace('one click', 'once')} until you press again.", "LMB:10", key=k, mode="toggle", play={"gapMin": max(0, ms - 10)}, games="clickers, crafting", rules="online")
M("Auto clicker with your own speed", "Clicks as often as you set until you press again.", "LMB:@hold :@gap", ps=[N("hold", "Hold each for", 15), N("gap", "Between", 85)], key="F8", mode="toggle", games="clickers", rules="online")
M("Auto clicker with changing pauses", "Every pause is a little different.", "LMB:20 :@lo~@hi", ps=[N("lo", "Pause at least", 70), N("hi", "At most", 140)], key="F8", mode="toggle", games="clickers", rules="online")
M("Click only while held", "Clicks quickly as long as you hold the key.", "LMB:12 :@gap", ps=[N("gap", "Between", 60)], key="M5", mode="hold", games="single-player", rules="online")
M("Right clicks only while held", "Right-clicks quickly as long as you hold the key.", "RMB:12 :@gap", ps=[N("gap", "Between", 80)], key="M4", mode="hold", games="MOBAs alone, strategy", rules="online")
M("Auto right clicker", "Right-clicks until you press again: placing blocks, feeding, trading.", "RMB:15 :@gap", ps=[N("gap", "Between", 150)], key="F9", mode="toggle", games="survival, sandbox", rules="online")
M("Click this many times", "Clicks as often as you set and stops.", rep("n", "LMB:15 :@gap"), ps=[N("n", "Clicks", 100, "", 1, 100000), N("gap", "Between", 60)], key="F8", games="clickers, shops")
M("Double click", "Two quick clicks with one press.", "LMB:20*2/60", key="M5", games="inventories")
M("Triple click", "Three quick clicks with one press.", "LMB:20*3/60", key="M5")
M("Three-round burst", "Three shots a press, as fast as your weapon can.", "LMB:20*3/@gap", ps=[N("gap", "Between shots", 70)], key="M5", games="single-player shooters", rules="alone")
M("Burst while held", "Bursts of three with a pause, as long as you hold.", "LMB:20*3/@gap :@rest", ps=[N("gap", "Between shots", 70), N("rest", "Between bursts", 260)], key="M5", mode="hold", games="single-player shooters", rules="alone")
M("Semi-automatic made automatic", "Pulls the trigger again and again while you hold the button.", "LMB:15 :@gap", ps=[N("gap", "Between shots", 110)], key="M5", mode="hold", games="single-player shooters", rules="alone")
M("Left, then right", "Left and right clicks in turns while held.", "LMB:20 :@gap RMB:20 :@gap", ps=[N("gap", "Between", 90)], key="M5", mode="hold", games="action", rules="online")
M("Click and hold in turns", "A click, then a long hold, again and again: light and heavy attacks.", "LMB:20 :@gap LMB:@long :@gap", ps=[N("gap", "Between", 250), N("long", "Hold for", 700)], key="M5", mode="hold", games="action RPGs", rules="alone")
M("Click in one place", "Clicks at a place on the screen until you press again, then your pointer is free.", a("mouse.click", button="LButton", at="point", x=P("spotx"), y=P("spoty"), rel="screen", back=True, hold=15), ":@gap", ps=[PT("spot", "Where"), N("gap", "Between", 250)], key="F8", mode="toggle", games="clickers, farming", rules="online")
M("Click in two places in turns", "One place, then the other.", a("mouse.click", button="LButton", at="point", x=P("onex"), y=P("oney"), rel="screen"), ":@gap", a("mouse.click", button="LButton", at="point", x=P("twox"), y=P("twoy"), rel="screen"), ":@gap", ps=[PT("one", "First place", 800, 500), PT("two", "Second place", 1100, 500), N("gap", "Between", 300)], key="F8", mode="toggle", games="clickers, shops", rules="online")
M("Click in four places in turns", "Goes round four places, for upgrades that are always in the same spot.", *[[a("mouse.click", button="LButton", at="point", x=P(f"p{i}x"), y=P(f"p{i}y"), rel="screen"), ":@gap"] for i in (1, 2, 3, 4)], ps=[PT(f"p{i}", f"Place {i}", 700 + 120 * i, 500) for i in (1, 2, 3, 4)] + [N("gap", "Between", 300)], key="F8", mode="toggle", games="idle games", rules="online")
M("Click along a row", "Clicks one place after the other, always the same distance further right.", rep("n", a("mouse.click", button="LButton", at="point", x="{@@startx@@ + (i - 1) * @@step@@}", y=P("starty"), rel="screen"), ":@gap", var="i"), ps=[PT("start", "The first place", 600, 500), N("step", "Distance", 64, "px", -4000, 4000), N("n", "How many", 10, "", 1, 1000), N("gap", "Between", 120)], key="F9", games="inventories, shops")
M("Click through a grid", "Every slot of an inventory, row by row.", rep("rows", rep("cols", a("mouse.click", button="LButton", at="point", x="{@@startx@@ + (c - 1) * @@step@@}", y="{@@starty@@ + (r - 1) * @@step@@}", rel="screen"), ":@gap", var="c"), var="r"), ps=[PT("start", "First slot", 600, 400), N("step", "Slot size", 64, "px", 1, 1000), N("cols", "Columns", 9, "", 1, 100), N("rows", "Rows", 4, "", 1, 100), N("gap", "Between", 60)], key="F9", games="inventories")
M("Shift-click through a grid", "Moves every item of a chest across: Shift and a click on each slot.", "+LShift 40", rep("rows", rep("cols", a("mouse.click", button="LButton", at="point", x="{@@startx@@ + (c - 1) * @@step@@}", y="{@@starty@@ + (r - 1) * @@step@@}", rel="screen"), ":@gap", var="c"), var="r"), "-LShift", ps=[PT("start", "First slot", 600, 400), N("step", "Slot size", 54, "px", 1, 1000), N("cols", "Columns", 9, "", 1, 100), N("rows", "Rows", 3, "", 1, 100), N("gap", "Between", 50)], key="F9", games="survival, sandbox")
M("Right-click through a grid", "Uses or equips every slot of an inventory.", rep("rows", rep("cols", a("mouse.click", button="RButton", at="point", x="{@@startx@@ + (c - 1) * @@step@@}", y="{@@starty@@ + (r - 1) * @@step@@}", rel="screen"), ":@gap", var="c"), var="r"), ps=[PT("start", "First slot", 600, 400), N("step", "Slot size", 54, "px", 1, 1000), N("cols", "Columns", 6, "", 1, 100), N("rows", "Rows", 4, "", 1, 100), N("gap", "Between", 90)], key="F9", games="RPGs", rules="online")
M("Ctrl-click many", "Holds Ctrl and clicks quickly: sells or moves as long as you hold.", "+LCtrl LMB:20 :@gap", ps=[N("gap", "Between", 70)], key="F9", mode="hold", games="RPGs, shops", rules="online")
M("Shift-click many", "Holds Shift and clicks quickly as long as you hold.", "+LShift LMB:20 :@gap", ps=[N("gap", "Between", 70)], key="F9", mode="hold", games="crafting, inventories")
M("Drag again and again", "Drags from one place to another as often as you like.", a("mouse.drag", button="LButton", ax=P("onex"), ay=P("oney"), bx=P("twox"), by=P("twoy"), rel="screen", ms=P("ms"), style="smooth"), ":@gap", ps=[PT("one", "From", 700, 500), PT("two", "To", 1100, 500), N("ms", "In", 250), N("gap", "Between", 200)], key="F8", mode="toggle", games="card games, crafting")
M("Scroll quickly while held", "Turns the wheel again and again.", "wheeldown*3 :@gap", ps=[N("gap", "Between", 40)], key="M4", mode="hold", games="menus, weapon wheels")
M("Scroll up and down in turns", "Wheel up, wheel down, again and again: quick weapon changes.", "wheelup :@gap wheeldown :@gap", ps=[N("gap", "Between", 120)], key="F8", mode="toggle")
M("Press one key again and again", "Any key, as often as you set, until you press again.", "@key:20 :@gap", ps=[K("key", "Key", "E"), N("gap", "Between", 100)], key="F8", mode="toggle", games="crafting, dialogues")
M("Turbo: a key while held", "Turns holding a key into pressing it very quickly.", "@key:15 :@gap", ps=[K("key", "Key", "F"), N("gap", "Between", 45)], key="M5", mode="hold", games="action, quick-time events")
M("Mash two keys in turns", "For events that want left and right as quickly as possible.", "@one:20 :@gap @two:20 :@gap", ps=[K("one", "First key", "A"), K("two", "Second key", "D"), N("gap", "Between", 40)], key="Space", mode="hold", games="quick-time events, sports")
M("Mash four keys in turns", "Goes round four keys as quickly as you set.", "@one:20 :@gap @two:20 :@gap @three:20 :@gap @four:20 :@gap", ps=[K("one", "First key", "Up"), K("two", "Second key", "Right"), K("three", "Third key", "Down"), K("four", "Fourth key", "Left"), N("gap", "Between", 35)], key="F8", mode="hold", games="quick-time events, party games")
M("Skip the dialogue", "Presses the key that goes on, until you press again.", "@key:20 :@gap", ps=[K("key", "Key", "Space"), N("gap", "Between", 120)], key="F10", mode="toggle", games="visual novels, RPGs")
M("Hold to skip a scene", "Holds the skip key for as long as a scene wants.", "+@key :@ms -@key", ps=[K("key", "Key", "Esc"), N("ms", "Hold for", 2500)], key="F10", games="any")
M("Read on every few seconds", "Goes on in a visual novel at your reading speed.", ":@wait @key:30", ps=[K("key", "Key", "Enter"), N("wait", "Read for", 4000)], key="F10", mode="toggle", games="visual novels")
M("Wait for the colour, then click", "Waits until a place on the screen has a colour and clicks there once: a button that isn't ready yet.", a("wait.until", cond=cond("pixel", x=P("spotx"), y=P("spoty"), rel="screen", color=P("color"), tol=20), timeout=120, every=60, fail="stop"), a("mouse.click", button="LButton", at="point", x=P("spotx"), y=P("spoty"), rel="screen", hold=30), ps=[PT("spot", "Where"), COL("color", "Colour when ready", "#5FC48A")], key="F9", games="menus, queues", rules="alone")

# =================================================================================================== skills
cat("Skills and combos", "bolt")
KEYS4 = [K("one", "First", "1"), K("two", "Second", "2"), K("three", "Third", "3"), K("four", "Fourth", "4")]
M("One skill more with each press", "Each press of your key uses the next skill, and after the last the first again.", steps("@one:30", "@two:30", "@three:30", "@four:30"), ps=KEYS4, key="F", mode="cycle", games="MMOs, RPGs")
M("Skills one after the other", "Four skills in a row with the pause you set.", "@one:30 :@gap @two:30 :@gap @three:30 :@gap @four:30", ps=KEYS4 + [N("gap", "Between", 1200)], key="F", games="RPGs", rules="online")
M("Skills in a loop while held", "Goes through four skills as long as you hold the key.", "@one:30 :@gap @two:30 :@gap @three:30 :@gap @four:30 :@gap", ps=KEYS4 + [N("gap", "Between", 1200)], key="F", mode="hold", games="RPGs", rules="online")
M("Skills in a loop until stopped", "Goes through four skills until you press again.", "@one:30 :@gap @two:30 :@gap @three:30 :@gap @four:30 :@gap", ps=KEYS4 + [N("gap", "Between", 1500)], key="F8", mode="toggle", games="RPGs, training dummies", rules="alone")
M("Six skills in a row", "Keys 1 to 6 with one press.", "1:30 :@gap 2:30 :@gap 3:30 :@gap 4:30 :@gap 5:30 :@gap 6:30", ps=[N("gap", "Between", 250)], key="F", games="RPGs", rules="online")
M("Skills with their own pauses", "Three skills, each with its own cooldown, until you press again.", let("t1", "0"), let("t2", "0"), let("t3", "0"), forever(
    iff("epoch() - t1 >= @@c1@@", "@one:30", let("t1", "epoch()"), "150"), iff("epoch() - t2 >= @@c2@@", "@two:30", let("t2", "epoch()"), "150"), iff("epoch() - t3 >= @@c3@@", "@three:30", let("t3", "epoch()"), "150"), "60"),
  ps=[K("one", "First", "1"), N("c1", "every", 4, "s", 0.1, 3600), K("two", "Second", "2"), N("c2", "every", 9, "s", 0.1, 3600), K("three", "Third", "3"), N("c3", "every", 30, "s", 0.1, 3600)], key="F8", mode="toggle", games="RPGs, idle RPGs", rules="alone")
M("The most important one first", "Presses the strongest skill more often than the filler: one of every four presses is the big one.", "@big:30 :@gap", rep(3, "@small:30 :@gap"), ps=[K("big", "Strong skill", "R"), K("small", "Filler", "1"), N("gap", "Between", 1000)], key="F8", mode="hold", games="RPGs", rules="online")
M("Keep a buff up", "Uses a skill again whenever its time is over.", "@key:30 :@every", ps=[K("key", "Skill", "B"), N("every", "Every", 60000)], key="F8", mode="toggle", games="RPGs", rules="alone")
M("All buffs at once", "Four buffs in a row before a fight.", "@one:30 :@gap @two:30 :@gap @three:30 :@gap @four:30", osd("Buffed", 900), ps=[K("one", "First", "5"), K("two", "Second", "6"), K("three", "Third", "7"), K("four", "Fourth", "8"), N("gap", "Between", 1500)], key="F5", games="RPGs", rules="online")
M("Cast on yourself", "Presses the skill with the key for yourself held.", "+@self 25 @key:30 25 -@self", ps=[K("self", "Key for yourself", "LAlt"), K("key", "Skill", "4")], key="Shift+4", games="MOBAs, MMOs")
M("Skill where you stand", "Puts a ground skill at your feet: skill, then a click at your own place, and the pointer comes back.", a("mouse.pos", do="save"), "@key:30 40", a("mouse.click", button="LButton", at="point", x=P("mex"), y=P("mey"), rel="screen", hold=20), a("mouse.pos", do="restore"), ps=[K("key", "Skill", "G"), PT("me", "Where you stand", 960, 560)], key="Shift+G", games="MMOs", rules="online")
M("Skill and click", "Presses the skill and clicks at once, for games that want a confirmation.", "@key:25 30 LMB:25", ps=[K("key", "Skill", "Q")], key="Shift+Q", games="MOBAs, RPGs", rules="online")
M("Quick cast while held", "Skill when you press, the click when you let go: aim in between.", part("press", "@key:25"), part("release", "LMB:25"), ps=[K("key", "Skill", "R")], key="M5", mode="sequence", games="MOBAs, RPGs", rules="online")
M("Swap weapons, shoot, swap back", "The other weapon for one shot.", "@other:30 :@swap LMB:30 :@after @own:30", ps=[K("other", "Other weapon", "2"), K("own", "Own weapon", "1"), N("swap", "Swapping takes", 450), N("after", "After the shot", 200)], key="M4", games="single-player shooters", rules="online")
M("Cancel the reload", "Reload, and swap to and fro when the magazine is in.", "R:30 :@mag 2:30 60 1:30", ps=[N("mag", "The magazine is in after", 1400)], key="Ctrl+R", games="single-player shooters", rules="online")
M("Quick melee", "Melee weapon, one hit, back to the gun.", "@knife:30 :@swap LMB:30 :@after @gun:30", ps=[K("knife", "Melee weapon", "3"), K("gun", "Gun", "1"), N("swap", "Swapping takes", 300), N("after", "After the hit", 350)], key="V", games="single-player shooters", rules="online")
M("Quick grenade", "Grenade, throw, back to the gun.", "@nade:30 :@pull LMB:40 :@after @gun:30", ps=[K("nade", "Grenade", "4"), K("gun", "Gun", "1"), N("pull", "Pulling takes", 500), N("after", "After the throw", 450)], key="G", games="shooters", rules="online")
M("Last weapon and back", "Swaps to the last weapon and back, to skip the end of an animation.", "@last:25 40 @last:25", ps=[K("last", "Key for the last weapon", "Q")], key="M4", games="shooters", rules="online")
M("Three light attacks, one heavy", "The classic combo, with the pauses of your game.", "LMB:30*3/@gap :@gap RMB:40", ps=[N("gap", "Between", 380)], key="M4", games="action RPGs")
M("Light, light, dodge", "Two attacks and out of the way.", "LMB:30*2/@gap :@gap @dodge:40", ps=[N("gap", "Between", 350), K("dodge", "Key to dodge", "Space")], key="M4", games="action RPGs")
M("Dodge, then strike back", "Dodges and attacks as soon as it's over.", "@dodge:40 :@wait LMB:40", ps=[K("dodge", "Key to dodge", "Space"), N("wait", "Dodging takes", 520)], key="M4", games="action RPGs", rules="online")
M("Jump attack", "Jumps and attacks on the way down.", "@jump:40 :@wait LMB:40", ps=[K("jump", "Key to jump", "Space"), N("wait", "Attack after", 320)], key="M4", games="action RPGs, platformers")
M("Plunge", "Jumps, waits for the highest point, and attacks downwards.", "@jump:60 :@wait +S LMB:60 -S", ps=[K("jump", "Key to jump", "Space"), N("wait", "Highest after", 420)], key="M4", games="action RPGs")
M("Parry and counter", "Parry, then attack in the opening.", "@parry:40 :@wait LMB:40", ps=[K("parry", "Key to parry", "F"), N("wait", "Opening after", 450)], key="M5", games="action RPGs", rules="online")
M("Stance, skill, stance back", "Changes the stance for one skill.", "@stance:30 :@gap @skill:30 :@gap @stance:30", ps=[K("stance", "Stance", "T"), K("skill", "Skill", "E"), N("gap", "Between", 350)], key="M4", games="action RPGs")
M("Drink a potion when health is low", "Watches a place on your health bar and presses the potion when it isn't red any more.", iff(cond("pixel", neg=True, x=P("spotx"), y=P("spoty"), rel="screen", color=P("color"), tol=45), "@potion:30 :@wait"), "120", ps=[PT("spot", "Where the bar should still be full", 300, 1000), COL("color", "Its colour there", "#B02020"), K("potion", "Potion", "1"), N("wait", "Not again for", 4000)], key="F8", mode="toggle", games="action RPGs", rules="alone")
M("Drink a potion when mana is low", "Watches a place on your mana bar and presses the potion when it isn't blue any more.", iff(cond("pixel", neg=True, x=P("spotx"), y=P("spoty"), rel="screen", color=P("color"), tol=45), "@potion:30 :@wait"), "120", ps=[PT("spot", "Where the bar should still be full", 1600, 1000), COL("color", "Its colour there", "#2040B0"), K("potion", "Potion", "2"), N("wait", "Not again for", 4000)], key="F8", mode="toggle", games="action RPGs", rules="alone")
M("All potions at once", "Presses 1 to 5 in a moment.", "1:20 15 2:20 15 3:20 15 4:20 15 5:20", key="M4", games="action RPGs", rules="online")
M("Potions in turns", "Each press drinks the next one, so that none is drunk twice.", steps("1:20", "2:20", "3:20", "4:20", "5:20"), key="M4", mode="cycle", games="action RPGs")
M("Summon everything", "Presses the summoning key as often as you can have companions.", "@key:30*@n/@gap", ps=[K("key", "Skill", "E"), N("n", "How many", 5, "", 1, 50), N("gap", "Between", 700)], key="F6", games="RPGs")
M("Totem, totem, attack", "Two totems, then the attack held for a while.", "@totem:30*2/@gap :@gap +RMB :@hold -RMB", ps=[K("totem", "Totem", "W"), N("gap", "Between", 450), N("hold", "Attack for", 3000)], key="F", games="action RPGs", rules="online")
M("Channel without moving", "Holds the skill with the stand-still key.", part("press", "+@still 20 +@skill"), part("release", "-@skill 20 -@still"), ps=[K("still", "Stand still", "LShift"), K("skill", "Skill", "RButton")], key="M4", mode="sequence", games="action RPGs")
M("Number keys held by NumLock", "Holds a skill on the numeric pad by turning NumLock off while it's down. An old trick of action RPGs: the game believes it's still held.", a("key.lock", key="NumLock", to="on"), "+Num1 60", a("key.lock", key="NumLock", to="off"), "60 -NumEnd 60", a("key.lock", key="NumLock", to="on"), ps=[], key="F8", games="action RPGs", rules="alone")

# =========================================================================================== fighting games
cat("Fighting games", "game")
DIR = [K("f", "Forward", "D", "Facing left: swap forward and back"), K("b", "Back", "A"), K("d", "Down", "S"), K("u", "Up", "W")]
BTN = [K("p", "Attack button", "U")]
FT = "Timed in frames at 60 a second. Facing left, swap forward and back."


def F_(*xs):
    """a direction held for n frames: ('d', 3), ('df', 3) ..."""
    out, down = [], set()
    for x, n in xs:
        want = set(x) if x != "n" else set()
        for k in sorted(down - want):
            out += [a("key.up", key=P(k))]
        for k in sorted(want - down):
            out += [a("key.down", key=P(k))]
        down = want
        out += [a("delay", ms=n)]
    return out, down


def motion(name, txt, seq, button="p", hold=3, after=2, ps=None, key="F9", games="fighting games", mode="once"):
    acts, down = F_(*seq)
    acts += [a("key.down", key=P(x)) for x in (button.split("+") if button else [])]
    acts += [a("delay", ms=hold)] if button else []
    acts += [a("key.up", key=P(x)) for x in (button.split("+") if button else [])]
    acts += [a("key.up", key=P(k)) for k in sorted(down)]
    acts += [a("delay", ms=after)]
    used = str(acts)
    M(name, txt, acts, ps=[q for q in (ps if ps is not None else DIR[:3] + BTN) if P(q["id"]) in used], key=key, mode=mode, play=FRAMES, games=games, rules="online", tip=FT)


motion("Quarter circle forward (236)", "Down, down-forward, forward and the attack.", [("d", 3), ("df", 3), ("f", 2)])
motion("Quarter circle back (214)", "Down, down-back, back and the attack.", [("d", 3), ("db", 3), ("b", 2)])
motion("Dragon punch (623)", "Forward, down, down-forward and the attack.", [("f", 3), ("d", 3), ("df", 2)])
motion("Reverse dragon punch (421)", "Back, down, down-back and the attack.", [("b", 3), ("d", 3), ("db", 2)])
motion("Half circle forward (41236)", "From back through down to forward.", [("b", 3), ("db", 2), ("d", 2), ("df", 2), ("f", 2)])
motion("Half circle back (63214)", "From forward through down to back.", [("f", 3), ("df", 2), ("d", 2), ("db", 2), ("b", 2)])
motion("Half circle back, forward (632146)", "A half circle back and forward again.", [("f", 3), ("df", 2), ("d", 2), ("db", 2), ("b", 3), ("n", 1), ("f", 2)])
motion("Double quarter circle forward (236236)", "Two quarter circles: the usual super.", [("d", 2), ("df", 2), ("f", 2), ("d", 2), ("df", 2), ("f", 2)])
motion("Double quarter circle back (214214)", "Two quarter circles back.", [("d", 2), ("db", 2), ("b", 2), ("d", 2), ("db", 2), ("b", 2)])
motion("Full circle (360)", "All round, ending with the attack before a jump can come out.", [("f", 2), ("df", 2), ("d", 2), ("db", 2), ("b", 2), ("bu", 2), ("u", 1)], ps=DIR + BTN)
motion("Double full circle (720)", "Twice all round. Best out of a jump or a dash.", [("f", 2), ("df", 1), ("d", 2), ("db", 1), ("b", 2), ("bu", 1), ("u", 2), ("fu", 1), ("f", 2), ("df", 1), ("d", 2), ("db", 1), ("b", 2), ("bu", 1), ("u", 1)], ps=DIR + BTN)
motion("Charge back, forward", "Charges for as long as it takes and goes forward with the attack.", [("b", 48), ("f", 2)], ps=DIR[:2] + BTN)
motion("Charge down, up", "Charges down and goes up with the attack.", [("d", 48), ("u", 2)], ps=[DIR[2], DIR[3]] + BTN)
motion("Charge back, forward, back, forward", "The super of characters that charge.", [("b", 48), ("f", 3), ("b", 3), ("f", 2)], ps=DIR[:2] + BTN)
motion("Pretzel (1632143)", "Down-back, half circle back, down-forward.", [("db", 3), ("f", 2), ("df", 2), ("d", 2), ("db", 2), ("b", 2), ("df", 2)])
motion("Down, down (22)", "Twice down and the attack.", [("d", 3), ("n", 2), ("d", 3)], ps=[DIR[2]] + BTN)
motion("Dash", "Forward twice.", [("f", 3), ("n", 2), ("f", 3)], button="", ps=DIR[:1], key="Alt+D")
motion("Back dash", "Back twice.", [("b", 3), ("n", 2), ("b", 3)], button="", ps=[DIR[1]], key="Alt+A")
motion("Run", "Forward, and forward held.", [("f", 3), ("n", 2), ("f", 30)], button="", ps=DIR[:1], key="Alt+D")
motion("Wave dash (6n23)", "Forward, neutral, down, down-forward. Hold the key to go on.", [("f", 2), ("n", 2), ("d", 2), ("df", 2), ("n", 10)], button="", ps=DIR[:3], mode="hold", key="F8", games="3D fighting games")
motion("Korean back dash", "Back dash, cancelled by down-back, and again.", [("b", 2), ("n", 2), ("b", 3), ("db", 3), ("n", 1)], button="", ps=DIR[1:3], mode="hold", key="F8", games="3D fighting games")
motion("Electric timing", "Forward, neutral, down, and down-forward with the attack in the same frame.", [("f", 3), ("n", 2), ("d", 3), ("df", 1)], games="3D fighting games")
motion("Instant air dash", "Up-forward, neutral, forward at once.", [("fu", 3), ("n", 2), ("f", 3)], button="", ps=[DIR[0], DIR[3]], key="M4", games="air dashers")
motion("Super jump", "Down, then up-forward.", [("d", 3), ("fu", 4)], button="", ps=[DIR[0], DIR[2], DIR[3]], key="M4")
motion("Short hop", "The shortest jump the game knows.", [("fu", 2)], button="", ps=[DIR[0], DIR[3]], key="M4")
motion("Tiger knee (2369)", "A quarter circle that ends in a jump: the special comes out just above the ground.", [("d", 2), ("df", 2), ("f", 2), ("fu", 2)], ps=DIR + BTN)
motion("Throw", "Two buttons in the same frame.", [("n", 1)], button="p+k", ps=[K("p", "First button", "U"), K("k", "Second button", "J")], key="M5")
motion("Throw escape while blocking", "Blocks low and presses throw at the same time.", [("db", 3)], button="p+k", ps=[DIR[1], DIR[2], K("p", "First button", "U"), K("k", "Second button", "J")], key="M5")
motion("Three buttons at once", "For supers and bursts that want three.", [("n", 1)], button="p+k+s", ps=[K("p", "First button", "U"), K("k", "Second button", "I"), K("s", "Third button", "O")], key="M5")
M("Plink: two buttons, a frame apart", "The second one a frame after the first: two chances to hit the link.", a("key.down", key=P("p")), a("delay", ms=1), a("key.down", key=P("k")), a("delay", ms=3), a("key.up", key=P("p")), a("key.up", key=P("k")), ps=[K("p", "First button", "I"), K("k", "Second button", "U")], key="M5", play=FRAMES, games="fighting games", rules="online", tip=FT)
M("Link of two attacks", "The second attack after exactly as many frames as you set.", a("key.tap", keys=P("p"), hold=3), a("delay", ms=P("gap")), a("key.tap", keys=P("k"), hold=3), ps=[K("p", "First attack", "U"), N("gap", "Frames between", 14, "frames", 0, 600), K("k", "Second attack", "I")], key="F9", play=FRAMES, games="fighting games, training", rules="online", tip="Change the frames until it links, then learn the rhythm.")
M("Combo of three attacks", "Three attacks with their frames in between: to see whether a combo works at all.", a("key.tap", keys=P("p"), hold=3), a("delay", ms=P("g1")), a("key.tap", keys=P("k"), hold=3), a("delay", ms=P("g2")), a("key.tap", keys=P("s"), hold=3), ps=[K("p", "First", "U"), N("g1", "Frames", 12, "frames", 0, 600), K("k", "Second", "I"), N("g2", "Frames", 16, "frames", 0, 600), K("s", "Third", "O")], key="F9", play=FRAMES, games="fighting games, training", rules="online", tip=FT)
M("Training: the dummy attacks every two seconds", "Presses the dummy's attack in an even rhythm, to practise against.", "@key:40 :@every", ps=[K("key", "Second player's attack", "Num4"), N("every", "Every", 2000)], key="F8", mode="toggle", games="fighting games, training")
M("Training: the dummy attacks at random", "Waits between one and four seconds, then one of two attacks: overhead or low?", "1000~4000", pick("@one:40", "@two:40"), ps=[K("one", "One attack", "Num4"), K("two", "Another one", "Num1")], key="F8", mode="toggle", games="fighting games, training")
M("Training: block high and low at random", "The dummy blocks high or low for a while, without a pattern.", pick([a("key.down", key=P("back")), "700~1600", a("key.up", key=P("back"))], [a("key.down", key=P("back")), a("key.down", key=P("down")), "700~1600", a("key.up", key=P("down")), a("key.up", key=P("back"))]), ps=[K("back", "Second player: back", "Right"), K("down", "Second player: down", "Down")], key="F8", mode="toggle", games="fighting games, training")
M("Training: reset the position", "The shortcut of many training modes: two buttons with a direction.", a("key.down", key=P("dir")), a("delay", ms=40), a("key.down", key=P("one")), a("key.down", key=P("two")), a("delay", ms=80), a("key.up", key=P("two")), a("key.up", key=P("one")), a("key.up", key=P("dir")), ps=[K("dir", "Direction", "S"), K("one", "First button", "F1"), K("two", "Second button", "F2")], key="F5", games="fighting games, training")
M("Metronome for links", "A click on every beat, as many frames apart as you set: press along with it.", beep(1200, 30), a("delay", ms="{max(1, @@frames@@ * 1000 / 60 - 30)}"), ps=[N("frames", "Every", 20, "frames", 4, 600)], key="F8", mode="toggle", games="fighting games, rhythm", icon="clock")
