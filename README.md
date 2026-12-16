# Dash without rubber-banding: GAS and character movement over a bad network (Unreal Engine 5.8)

In an online game your own computer shows your dash at once, but the server has the last word and hears about it a moment
later. If that message is lost on the way, the server does not know that you dashed and drags your character back; players
call this rubber-banding. This project changes how the dash travels to the server: with 10% of the network packets lost, the
server corrected 17 and 19 dashes of 50 in standard Unreal (two runs), and none here.

![A dash seen from the side, twice. Top: stock GAS, the character is pulled back. Bottom: this project, it is not.](Media/before_after.gif)

**A short dropout at the worst moment.** Both halves show the screen of the player who dashes, from the side, and are
aligned at the press of Q. A packet needs about 150 ms to the server and as long back, and for 120 ms from the press nothing
gets through in either direction.

- **Top, stock GAS** (Unreal's Gameplay Ability System, its standard way to make abilities). The character dashes at once,
  because the player's computer does not wait for the server. The message "I dash" was in a lost packet, and the engine sends
  it again only about a round trip later. Until it arrives, the server sees a character that stands still, and every answer
  puts it back: a red capsule is where the player's computer had the character, a green one where the server put it, and each
  red line on the left says how far it was moved. When the message arrives at last, the server starts the dash too, and the
  character gets to its end late.
- **Bottom, this project.** The same press and the same dropout. The request to dash is part of every movement packet, so the
  first packet that gets through brings it, together with the moment the dash began and the last moves that were lost. The
  server starts the dash at the player's moment, arrives at the same place, and has nothing to correct.

**Why it is hard.** In Unreal, abilities and character movement reach the server separately, and the engine corrects the
player for more than 1.7 cm of disagreement. At the speed of the dash that is about one millisecond. Delivering the request is
not enough; the dash must also start and end at the same moment on both sides.

## Result

Each cell holds two separate runs of 50 dashes ("a / b"), 1500 cm in 1 s each, with 150 ms of lag each way. A correction is an
answer of the server that tells the player's computer "your character is not there but here".

| Packet loss | Dash | Dashes corrected, of 50 | Largest jump on screen | Corrections during the dash | Of them, moved the character | Latest start on the server after the key press |
|---|---|---|---|---|---|---|
| 10%, at random | stock GAS | 17 / 19 | 112 / 182 cm | 82 / 125 | 36 / 67 | 504 / 824 ms |
| 10%, at random | **this project** | **0 / 0** | **0 / 0 cm** | **0 / 0** | **0 / 0** | 188 / 178 ms |
| bursts: nothing for 50 ms out of every 500 ms | stock GAS | 6 / 9 | 130 / 112 cm | 63 / 95 | 35 / 51 | 533 / 526 ms |
| bursts: nothing for 50 ms out of every 500 ms | **this project** | **0 / 0** | **0 / 0 cm** | **0 / 0** | **0 / 0** | 216 / 211 ms |

- The median start on the server is the same for both, about 164-170 ms: the lag and a frame or two. The difference is in the
  dashes whose packets were lost.
- Bursts of 120 ms, one run each: 96 corrections in 15 stock dashes, none with this project.
- Dashing while running, under the 50 ms bursts: a correction moved the character in 3 and 6 stock dashes of 50, in none with
  this project.
- The stock dash here already has the replay fixes described below; without them its jumps are longer.

Measured with Unreal's own network emulation, a dedicated server and two clients on one PC (see
[How it is measured](#how-it-is-measured)).

## Why the stock dash is corrected

The player's computer is the *client*. It *predicts*: it plays the dash without waiting and asks the server at the same time.
GAS sends that request as a *reliable RPC*, a message the engine repeats until it arrives. Movement travels apart from it, as
*moves*: small records of the player's input with the client's time, sent all the time and without a guarantee that they
arrive. Three things go wrong when packets are lost:

1. **The request is late.** A lost reliable RPC is resent about a round trip later. Until then the server simulates the
   client's moves without the dash. The client also reports the end of its dash, and that report cuts the late one short.
2. **The start is wrong even when the RPC arrives.** The move after a loss covers the lost time as well. The server starts
   the dash at the last move it has and dashes through time in which the client was still walking.
3. **The end is wrong.** Where the dash ends and braking begins, one long step and two short ones finish in different places.

## How it is solved

- **The request rides in the moves.** Every move from the first one of the dash carries the ability, its prediction key (the
  number by which client and server recognise the same activation), the direction and the client's time of the start, until
  the server answers such a move. The server serves the first copy through the same entry point as the RPC, so all GAS checks
  apply. GAS still sends its RPC, marked so that the server ignores it: it arrives first and cannot say when the dash started.
- **The server starts the dash when the client did.** If moves before the dash were lost, the server cuts its long step at
  the client's start time: ordinary movement before it, the dash after it.
- **Moves are repeated while the dash lasts.** Each packet brings the last eight moves again, until the server has answered
  the last move of the dash, for at most a second after it, and the server simulates those it is missing. A packet then takes
  121 bytes on average and 212 at most, instead of 16 for a character that mostly stands.
- **A late dash is caught up with.** After a longer dropout the server gives the dash the client's clock, so both end
  together, and simulates the part it has missed at once, up to `MaxAbilityCatchUpTime` (1 s, the whole dash).

  | Nothing gets through, from the key press on | Catch-up limit | Distance on the server | Corrections that move the character |
  |---|---|---|---|
  | 0.3 s | 1.0 s | 1518-1522 cm | none |
  | 0.7 s | 1.0 s | 1515-1524 cm | none |
  | 1.3 s, longer than the dash | 1.0 s | 1511 cm | one, 3-14 cm |
  | 0.7 s | 0.5 s | 1336-1354 cm | one, 168-178 cm |
  | 1.3 s, longer than the dash | 0.5 s | 761 cm | one, 752-757 cm |

- **Time on the run is counted once.** While nothing arrives, the engine lets the silent player's character run on by itself.
  A dash pressed during that run would count the same time twice, as running and as dash, and end 38-147 cm too far. So the
  server first goes back to where its own run began, repeats it up to the start of the dash, and dashes from there.

![A run, a dropout and a dash, twice. Top: stock GAS, the character is pulled back and stops short. Bottom: this project.](Media/run_outage.gif)

**A longer dropout, on the run.** The same view and the same 150 ms each way. The character runs straight ahead for a second,
then nothing gets through for 0.7 s, and Q is pressed 0.2 s into that silence. CONNECTION LOST counts how long the player's
computer has heard nothing.

- **Top, stock GAS.** The player sees a run and a dash. The server has received neither the request nor the moves; it only lets
  the character run on. When the connection returns, the player is thrown back by a large jump and then by smaller ones. The
  request arrives after that, and the dash it starts on the server is soon cut short by the client's report that its own dash
  is over, so the character stops far short of the one below.
- **Bottom, this project.** The first packet after the silence says when the dash began and in which direction. The server
  returns to the point from which it had let the character run, runs it up to that moment, makes up for the missed part of the
  dash and goes on together with the player.

**This does not mean that any dropout goes unnoticed.** There is no correction in the lower half because the character ran
straight: the server guessed that run correctly from the last input it had received. For the lost time it took only two things
from the client, the moment the dash started and its direction. **If the player turns during the dropout, the guess is wrong,
and the character is pulled back in both versions.**

### What the server believes

Not positions: the server simulates all movement itself and only compares the client's position with its own. The direction of
the dash is the player's input like any other. The time of its start is checked: it cannot lie before the last move that came
without the request, and the run up to the start and the dash together take no more time than the server has heard nothing by
its own clock, plus 0.1 s because packets arrive unevenly.

### Corrections that moved the character too far

After a correction the client *replays* its unanswered moves from the corrected place. Three details of the engine made that
jump further than the mistake it corrected. They are worked around in the project's movement component, for both dashes; the
engine is not modified. *Root motion* here is the engine's way to let an ability move the character:

- a move recorded without root motion inherits the finished dash of the move before it, and the replay dashes on;
- the server removes a finished dash only when the next move begins, and a correction sent in between loses its horizontal
  velocity;
- a correction carries the position of one move and the dash time of the moment it is sent. With several moves in one frame
  these differ, because the engine's check for "the same frame" compares a `float` with a `double`.

Test: the server is forced to send corrections about 20 times a second although nothing is wrong. The character used to jump
by 250-300 cm; now by 0.

## Code tour

In reading order; each header explains its part before the code in the `.cpp` next to it.

1. [`NetDemoAbility_Dash`](Source/OnlineThirdPerson/AbilitySystem/Abilities/NetDemoAbility_Dash.h): the dash itself, a predicted
   ability with a stock root motion task. It is the same in both modes.
2. [`NetDemoAbilitySystemComponent`](Source/OnlineThirdPerson/AbilitySystem/NetDemoAbilitySystemComponent.h): from a key press to
   an activation. In the `.cpp`, `ActivateWithPayload` sends the request, `ServeActivationRequestFromMove` receives it.
3. [`NetDemoCharacterMovementComponent`](Source/OnlineThirdPerson/Movement/NetDemoCharacterMovementComponent.h): the whole story
   of a dash over a bad network, listed at the top of the header. In the `.cpp`, `ServerMove_PerformMovement`,
   `GoBackToStart` and `CatchUpWithClient` are the heart of it.
4. [`NetDemoCharacterMoves`](Source/OnlineThirdPerson/Movement/NetDemoCharacterMoves.h): what a move and a packet look like, and
   how moves are repeated.
5. [`NetDemoCorrections`](Source/OnlineThirdPerson/Movement/NetDemoCorrections.h): three work-arounds for the engine, each with
   the reason and the engine's lines.
6. [`NetDemoGameplayAbility`](Source/OnlineThirdPerson/AbilitySystem/NetDemoGameplayAbility.h): shared effects with numbers
   given by the ability, the cooldown included.

## Architecture

Two modules. `OnlineThirdPerson` is the game; inside it dependencies go one way: tags ← attributes ← movement ← abilities ←
character. `OnlineThirdPersonDiagnostics` is the measuring stand: stopwatch, corrections, HUD and the filming keys. It depends
on the game and listens to its events; the game's code does not know it exists, only the game mode asset names the HUD class.

Abilities differ in how their activation travels, and each takes the cheapest way that works for it:

| Ability | Delivery | Why |
|---|---|---|
| Dash | request inside the moves, predicted | it moves the character, so it must start in the same move on both sides |
| Sprint | one flag in every move, no RPC at all | it is a held key; the server decides from tags and stamina |
| Attack, slowing shot, stun | reliable RPC with the target inside, predicted swing | being late costs little; the server checks range and walls and applies the damage |
| Regeneration | reliable RPC, predicted buff | changes only the owner |
| Death, exhaustion | started by the server on a gameplay event | no client may ask for them |

Gameplay effects are shared. There is one cooldown, one damage, one stun and one slow effect; they take their numbers from the
ability through SetByCaller, and the ability adds its own cooldown tag. A new attack is a new asset with its tags and its input,
without code and without new effects.

The assets are built by a script, [`Tools/create_netdemo_assets.py`](Tools/create_netdemo_assets.py); its tables are the
readable description of what the binary assets contain.

## Design trade-offs

Choices made on purpose.

- **Eight repeated moves, only during a dash** (`MaxRepeatedMoves` in `NetDemoCharacterMoves.h`). At 100 frames per second
  that covers 80 ms of loss in a row, less at a higher frame rate. More moves would cost bytes in every packet; ordinary
  running is left to the engine, which covers a lost move with a longer step of the next one.
- **Catch-up of up to 1 s** (`MaxAbilityCatchUpTime`, also the console variable `netdemo.MaxAbilityCatchUpTime`). A longer
  limit is kinder to the player with the bad connection; the other players pay for it, because they may see the character
  jump by up to the whole dash, 1500 cm. A competitive game can lower it; the table above shows what 0.5 s costs.
- **Up to 192 unanswered moves are kept instead of the engine's 96** (`MaxSavedMoveCount`, set in `NetDemoCharacterMoves.cpp`).
  A full list makes the engine forget all of them at once, and 96 last only about a second at 100 frames per second.

## Unchanged engine behaviour

Stock Unreal behaves this way, and the project leaves it so:

- After more than 1.25 s of silence the engine gives the remaining moves of the first packet no time. A dash still running
  then stays up to 80 ms behind on the server until a correction.
- The jump of a correction can be longer than the error: by up to 8 cm on a stock dash, and by up to 24 cm with either dash when
  the character starts to run.
- A dash the server refuses is rolled back by GAS: with 150 ms of lag each way the client gets about 490 cm and is back 0.7 s
  after the key press. Cost and cooldown do not stay.
- Stun, slow and exhaustion reach the player's computer by replication, the server's copying of its state to the clients, so
  for about one round trip it predicts the old speed.
- Starting and stopping to run is corrected under loss.

## Known limitations

- **A turn during a dropout is corrected**, as said above: the server goes on with the last input it knows. In the air it does
  not go back either, and the dash comes on top of the way the engine has already moved the character.
- If more than eight moves are lost in a row while the dash ends, the server covers the gap with one long step, and a
  correction is possible.
- With a short ping the server answers the last move of the dash before the character has stopped, and the repeats end there.
  A packet lost in the last 80 ms of sliding can then cost a correction of a few centimetres.
- Going back rewrites up to a second of running that the other players have already seen. A client that stops sending on
  purpose still receives, and can then claim a start within that silence; it pays for this with the stamina and the cooldown
  of a dash.
- The engine's check of the client's clock (`bMovementTimeDiscrepancyDetection`) is off by default, and the project leaves it
  off; a sped-up client is as possible here as in any project with stock character movement. Turned on, the check does not see
  the time by which a catch-up moves the client's clock, so a client whose clock runs ahead could hide that jump inside a dash.
  The dash itself stays limited by the silence the server has heard.
- Hits are checked by distance and line of sight when the request arrives. There is no lag compensation, and the direction of
  the attack is not checked.
- All numbers come from one PC that runs the server and both clients.
- Prediction keys inside moves were checked with the default replication system, not with Iris, the engine's newer one.

## How it is measured

`Tools\RunPieTest.bat` starts Play In Editor with a dedicated server and two clients on one PC, makes the network bad with
Unreal's own emulation, presses keys in the client windows and reads the game's own log. A stopwatch records when the dash
starts on the client, on the server and on the other client; one PC means one clock for all three. Every position
correction is logged with the server's error and with the jump on screen. A correction belongs to a dash if the corrected
move was made between the key press and 0.3 s after the end of the dash.

| Command | What it does |
|---|---|
| `RunPieTest.bat` | plays every ability on a clean network and checks server and both clients |
| `RunPieTest.bat badnet` | the same with lag and loss: everybody must agree again after every action |
| `RunPieTest.bat series after` | 50 dashes, 10% of packets lost at random |
| `RunPieTest.bat bursts after` | 50 dashes, no packets for 50 ms out of every 500 ms |
| `RunPieTest.bat runbursts after` | the same bursts, dashing while running |
| `RunPieTest.bat replay` | forced corrections without an error: the replay must not shift the character |
| `RunPieTest.bat outage after` | the connection is lost at the key press for 0.3, 0.7 and 1.3 s |
| `RunPieTest.bat runoutage after` | the same for 0.7 s on the run, with the dash pressed 0.2 and 0.4 s into it |
| `RunPieTest.bat refusal` | the server refuses the dash |
| `RunPieTest.bat capture`, `capturerun` | film the two pictures above; run each with and without `after`, then `python Tools/make_gif.py` (needs ffmpeg) |

Without the word `after` the stock dash is measured. Close the editor first. The scripts expect the engine in
`C:\Program Files\Epic Games\UE_5.8`; the path is at the top of each `.bat` file.

## Where this goes next

Ideas that build on what is here, and how each could be done.

- **A turn during a dropout without a correction.** The client still has its unanswered moves when the connection returns. It
  could send all of them instead of the last eight, and the server, which already goes back to where its guess began, would
  repeat the real input instead of the guess, within the same limit of the silence it has heard.
- **Sprinting into exhaustion without a correction.** Keep stamina in every saved move, next to the sprint flag, and spend it
  inside the movement step. Client and server would then run out of it in the same move.
- **A slow or a stun that both sides feel at the same moment.** The server could announce the effect for a time stamp slightly
  ahead, and both sides would apply it in the move with that time, the way the dash already starts by the client's time.
- **A faster way back from a refused dash.** The server already answers the moves that carry the request. One more field in that
  answer could say "refused", so the ability and the position would be rolled back together, and a lost answer would be made up
  for by the next one.
- **Catching up under the engine's clock check.** Add the time by which going back and catching up have moved the client's clock
  to the engine's own count (`TimeDiscrepancy`) right after the dash starts. The check would then see all of the client's time.

## Build and run

Unreal Engine 5.8, Visual Studio 2022 with the C++ game workload.

1. Clone the repository.
2. Copy `Content/Characters` from a new Third Person template project of the same engine version into `Content`. The mannequin
   belongs to Epic and is not part of this repository.
3. Open `OnlineThirdPerson.uproject` and agree to build the module.
4. Press Play. The project settings start a dedicated server and two clients in one process.

Keys: WASD, Space, Q dash, Shift sprint, left mouse attack, right mouse slowing shot, E stun, R regeneration.

To see the difference, press 2, dash a few times, press M and dash again:

| Key | What it does |
|---|---|
| M | switches between the stock dash and this project's (console variable `netdemo.Mode`, 0 and 1) |
| 1 | good network |
| 2 | 140-160 ms of lag each way, 10% of packets lost at random |
| 3 | the same lag, no packets for 50 ms out of every 500 ms |
| B | drops this client's connection for 0.7 s |

The network keys act on both clients, so the other player sees a late picture as well. The automatic tests make only the first
client's network bad and keep its lag at 150 ms, so the numbers on screen differ a little from the tables above.
