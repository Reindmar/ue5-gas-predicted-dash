# Predicted dash over a bad network: GAS and character movement in Unreal Engine 5.8

A player dashes; the packet that should tell the server about it is lost. With the stock Gameplay Ability System (GAS) the
server learns about the dash late and pulls the player back. This project keeps the same ability and changes how its request
and its moves travel, so the server makes the same dash as the client and has nothing to correct.

What makes it hard: abilities and character movement reach the server separately, and at dash speed the engine corrects the
client for about one millisecond of disagreement. Delivering the request is not enough; the dash must also start and end at
the same moment on both sides.

Result: with 10% of packets lost, the server corrected 17 and 19 dashes of 50 before, and none after.

One server, two clients, 150 ms of lag and 10% of packets lost each way:

| Before: stock GAS delivery (`netdemo.Mode 0`) | After: the request travels in the moves (`netdemo.Mode 1`) |
|---|---|
| ![Before](Media/before.gif) | ![After](Media/after.gif) |

## Result

"a / b" are two separate runs of 50 dashes, 1500 cm in 1 s each, on one PC.

| Packet loss | Mode | Dashes corrected, of 50 | Largest jump on screen | Corrections during the dash | Of them, moved the character | Latest start on the server after the key press |
|---|---|---|---|---|---|---|
| 10%, at random | before | 17 / 19 | 112 / 182 cm | 82 / 125 | 36 / 67 | 504 / 824 ms |
| 10%, at random | **after** | **0 / 0** | **0 / 0 cm** | **0 / 0** | **0 / 0** | 188 / 178 ms |
| bursts: nothing for 50 ms out of every 500 ms | before | 6 / 9 | 130 / 112 cm | 63 / 95 | 35 / 51 | 533 / 526 ms |
| bursts: nothing for 50 ms out of every 500 ms | **after** | **0 / 0** | **0 / 0 cm** | **0 / 0** | **0 / 0** | 216 / 211 ms |

The median start on the server is the same in both modes, about 164-170 ms: the 150 ms of lag and a frame or two. The difference is in the dashes
whose packets were lost. Bursts of 120 ms, one run per mode: 96 corrections in 15 dashes before, none after.

Dashing while running, under the 50 ms bursts: in 3 and 6 dashes of 50 a correction moved the character before, in none after.
Starting and stopping to run is still corrected under loss, in both modes: that is stock movement, which this project leaves
alone.

"Before" is the stock GAS delivery of the dash, but it already runs with the replay fixes described below. Without them its jumps are longer.

## Why the stock dash is corrected

GAS predicts the ability on the client and asks the server with a reliable RPC. Character movement travels separately, in
unreliable moves. Three things go wrong when packets are lost:

1. **The request is late.** A lost reliable RPC is resent about a round trip later. Until then the server simulates the
   client's moves without the dash. The client also reports the end of its dash, and that report cuts the late one short.
2. **The start is wrong even when the RPC arrives.** The move after a loss covers the lost time as well. The server starts
   the dash at the last move it has and dashes through time in which the client was still walking.
3. **The end is wrong.** Where the dash ends and braking begins, one long step and two short ones finish in different places.

The engine tolerates 1.7 cm of error. At 1500 cm/s that is about one millisecond of disagreement.

## How it is solved

- **The request rides in the moves.** Every move from the first one of the dash carries the ability, the prediction key, the
  direction and the client's time of the start, until the server answers such a move. The server serves the first copy through
  the same entry point as the RPC, so all GAS checks apply. GAS still sends its RPC, marked so that the server ignores it: it
  arrives first and cannot say when the dash started.
- **The server starts the dash when the client did.** If moves before the dash were lost, the server cuts its long step at the
  client's start time: ordinary movement before it, the dash after it. Within the engine's step of 0.22 s a wrong time gains
  the client nothing, because the two parts cover the same time as the uncut step; for longer gaps see the limit below.
- **Moves are repeated while the dash lasts**, until the server has answered its last move, for at most a second after it. Each
  packet brings the last eight moves again, and the server simulates those it is missing. This is input redundancy, limited to
  the moments that need it.
  A packet of moves then takes 121 bytes on average and 212 at most, instead of 16 for a character that mostly stands.
- **A late dash is caught up with, up to a limit.** When the connection is gone for longer, the server gives the dash the
  client's clock, so both end together, and simulates the part it has missed at once: at most 1 s of it, which is the whole
  dash (`MaxAbilityCatchUpTime`). The price is paid by the other players, who may see the character jump by up to 1500 cm. A
  lower limit favours them, and the player with the bad connection loses the rest of the distance.

  | Nothing gets through, from the key press on | Limit | Distance on the server | Corrections that move the character |
  |---|---|---|---|
  | 0.3 s | 1.0 s | 1518-1522 cm | none |
  | 0.7 s | 1.0 s | 1515-1524 cm | none |
  | 1.3 s, longer than the dash | 1.0 s | 1511 cm | one, 3-14 cm |
  | 0.7 s | 0.5 s | 1336-1354 cm | one, 168-178 cm |
  | 1.3 s, longer than the dash | 0.5 s | 761 cm | one, 752-757 cm |

  While nothing arrives, the engine walks the silent client's character on by itself, every 0.25 s for at most a second. A dash
  pressed on the run would then count that time twice, as walking and as dash, and end 38-147 cm too far after an outage of
  0.7 s. So the server first goes back to where that walk began and repeats it only up to the start of the dash. Dashes pressed
  0.2 and 0.4 s into such an outage are no longer corrected (`RunPieTest.bat runoutage after`).

  The client names the start, so the server does not take its word for it. The start cannot lie before the last move that came
  without the request. The walk up to the start and the dash together take no more time than the server has heard nothing by
  its own clock, plus 0.1 s because packets arrive unevenly. Beyond that 0.1 s a modified client gains only what silence would
  give it.

- **A replay repeats the moves as they were made**, in both modes. After a correction the client replays its unanswered moves, and three
  details of the engine made that jump further than the mistake it corrected. They are worked around in the project's movement
  component; the engine is not modified:
  - a move recorded without root motion inherits the finished dash of the move before it, and the replay dashes on;
  - the server removes a finished dash only when the next move begins, and a correction sent in between loses its horizontal
    velocity;
  - a correction carries the position of one move and the dash time of the moment it is sent. With several moves in one
    frame these differ, because the engine's check for "the same frame" compares a `float` with a `double`.

  Test: the server is forced to send corrections as often as the engine allows, about 20 a second, although nothing is wrong.
  The character used to jump by 250-300 cm; now by 0.

## Code tour

In reading order; each header explains its part before the code in the `.cpp` next to it.

1. [`NetDemoAbility_Dash`](Source/OnlineThirdPerson/AbilitySystem/Abilities/NetDemoAbility_Dash.h): the dash itself, a predicted
   ability with a stock root motion task. It is the same in both modes.
2. [`NetDemoAbilitySystemComponent`](Source/OnlineThirdPerson/AbilitySystem/NetDemoAbilitySystemComponent.h): from a key press to
   an activation. In the `.cpp`, `ActivateWithPayload` sends the request, `ServeActivationRequestFromMove` receives it.
3. [`NetDemoCharacterMovementComponent`](Source/OnlineThirdPerson/Movement/NetDemoCharacterMovementComponent.h): the whole story
   of a dash over a bad network, listed at the top of the header. In the `.cpp`, `ServerMove_PerformMovement` and
   `CatchUpWithClient` are the heart of it.
4. [`NetDemoCharacterMoves`](Source/OnlineThirdPerson/Movement/NetDemoCharacterMoves.h): what a move and a packet look like, and
   how moves are repeated.
5. [`NetDemoCorrections`](Source/OnlineThirdPerson/Movement/NetDemoCorrections.h): three work-arounds for the engine, each with
   the reason and the engine's lines.
6. [`NetDemoGameplayAbility`](Source/OnlineThirdPerson/AbilitySystem/NetDemoGameplayAbility.h): shared effects with numbers
   given by the ability, the cooldown included.

## Architecture

Two modules. `OnlineThirdPerson` is the game; inside it dependencies go one way: tags ← attributes ← movement ← abilities ←
character. `OnlineThirdPersonDiagnostics` is the measuring stand: stopwatch, corrections, HUD and the keys below. It depends on the
game and listens to its events; the game's code does not know it exists, only the game mode asset names the HUD class.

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

## How it is measured

`Tools\RunPieTest.bat` starts Play In Editor with a dedicated server and two clients, presses keys in the client windows and
reads the game's own log. A stopwatch records when the dash starts on the client, on the server and on the other client.
Every position correction is logged with the server's error and with the jump on screen. A correction belongs to a dash if
the corrected move was made between the key press and 0.3 s after the end of the dash; the rest are counted separately.

| Command | What it does |
|---|---|
| `RunPieTest.bat` | plays every ability on a clean network and checks server and both clients |
| `RunPieTest.bat badnet` | the same idea with lag and loss: everybody must agree again after every action |
| `RunPieTest.bat series after` | 50 dashes, 10% of packets lost at random |
| `RunPieTest.bat bursts after` | 50 dashes, no packets for 50 ms out of every 500 ms |
| `RunPieTest.bat runbursts after` | the same bursts, dashing while running |
| `RunPieTest.bat replay` | forced corrections without an error: the replay must not shift the character |
| `RunPieTest.bat outage after` | the connection is lost at the key press for 0.3, 0.7 and 1.3 s |
| `RunPieTest.bat runoutage after` | the same for 0.7 s on the run, with the dash pressed 0.2 and 0.4 s into it |
| `RunPieTest.bat refusal` | the server refuses the dash |

Without the word `after` the stock dash is measured. Close the editor first. The scripts expect the engine in
`C:\Program Files\Epic Games\UE_5.8`; the path is at the top of each `.bat` file.

## Known limitations

- A packet repeats eight moves: 80 ms at 100 frames per second, less at a higher frame rate. If more are lost in a row while
  the dash ends, the server covers the gap with one long step and a correction is possible.
- With a short ping the server answers the last move of the dash before the character has stopped, and the repeats end there. A
  packet lost in the last 80 ms of sliding can then cost a correction of a few centimetres.
- Walking that is lost before the dash is made up for only within the engine's own step, 0.22 s. For longer gaps the
  server repeats the walk with the last input it knows, so a turn made during the outage is corrected. In the air it does not
  go back at all, and the dash comes on top of the way the engine has already moved the character.
- Going back undoes up to a second of walking that the other players have already seen. A client that goes silent on purpose can
  use this only by paying for a dash.
- After more than 1.25 s of silence the engine gives the remaining moves of the first packet no time. If a dash is still running
  then, the server stays up to 80 ms behind until a correction.
- A jump can still be longer than the error it corrects: by up to 8 cm on a dash in the "before" mode, and by up to 24 cm in
  either mode when the character starts to run.
- A refused dash looks the same in both modes: with 150 ms of lag each way the client gets about
  490 cm before it learns of the refusal and is back 0.7 s after the key press. Cost and cooldown do not stay.
- Stun, slow and exhaustion reach the owning client by replication, so for about one round trip it predicts the old speed.
- Hits are checked by distance and line of sight at the moment the request arrives. There is no lag compensation, and the
  direction of the attack is not checked.
- The engine's check of the client's clock (`bMovementTimeDiscrepancyDetection`) is off by default and the project leaves it
  off; a sped-up client is as possible here as in any project with stock character movement. A project that turns the check on
  has to count the time of a catch-up for it as well.
- All numbers come from one PC that runs the server and both clients. That is also why the stopwatch can compare clocks.
- Prediction keys inside moves were checked with the default replication system, not with Iris.

## Next steps

- Predict stamina inside the movement component, so that sprinting into exhaustion needs no correction.
- Let a slow or a stun take effect at a moment the client confirms, instead of whenever it replicates.
- Send the reason of a refused dash together with the answer to the move, so the client can roll back sooner.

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
| M | switches between the dash before and after |
| 1 | good network |
| 2 | 140-160 ms of lag each way, 10% of packets lost at random |
| 3 | the same lag, no packets for 50 ms out of every 500 ms |
| B | drops this client's connection for 0.7 s |

The network keys act on both clients, so the other player sees a late picture as well. The automatic tests make only the first
client's network bad and keep its lag at 150 ms, so the numbers on screen differ a little from the table above.
