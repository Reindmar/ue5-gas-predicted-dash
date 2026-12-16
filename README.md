# Dash without rubber-banding: GAS and character movement over a bad network (Unreal Engine 5.8)

In an online game your own computer shows your dash at once, but the server has the last word and hears about it a moment
later. If that message is lost on the way, the server does not know that you dashed and drags your character back; players
call this rubber-banding. This project changes how the dash travels to the server: with 10% of the network packets lost, the
server corrected about 36% of dashes in standard Unreal, and none here.

![A dash on the screen of the player who dashes, twice. Top: stock GAS, the character is pulled back. Bottom: this project, it is not.](Media/before_after.gif)

**A short dropout at the worst moment.** Both halves show the screen of the player who dashes, from the side, and are
aligned at the press of the dash key. With a 300 ms ping, a packet needs about 150 ms to the server and as long back, but what if
nothing gets through in either direction for 120 ms right after the press?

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
player for more than 1.7 cm of disagreement by default. Raising that limit does not help: even ten times larger, at the
speed of the dash it covers only about ten milliseconds. Delivering the request is not enough; the dash must also start and
end at the same moment on both sides.

## Result

The picture above is one dropout of 120 ms, chosen to show the problem. To see how often it happens, 100 dashes were
measured under two kinds of loss: 10% of packets lost at random, and a 50 ms blackout every 500 ms, in which no packet gets
through. Each row puts two runs of 50 together; every dash covers 1500 cm in 1 s, with 150 ms of lag each way. A correction is
an answer of the server that tells the player's computer "your character was not there but here".

| Packet loss | Dash | Dashes corrected, of 100 | Largest jump on screen | Corrections during the dash | Of them, moved the character | Latest start on the server after the key press |
|---|---|---|---|---|---|---|
| 10%, at random | BEFORE (stock GAS) | 36 | 182 cm | 207 | 103 | 824 ms |
| | **AFTER (this project)** | **0** | **0 cm** | **0** | **0** | 188 ms |
| 50 ms blackout every 500 ms | BEFORE (stock GAS) | 15 | 130 cm | 158 | 86 | 533 ms |
| | **AFTER (this project)** | **0** | **0 cm** | **0** | **0** | 216 ms |

- The median start on the server is the same for both, about 164-170 ms: the lag and a frame or two. The difference is in the
  dashes whose packets were lost.
- Dashing while running, under the 50 ms blackouts: a correction moved the character in 9 stock dashes of 100, in none with
  this project.
- The project also fixes a few engine bugs that made corrections pull the character further than needed (see
  [Corrections that moved the character too far](#corrections-that-moved-the-character-too-far)). All measurements were
  made with these fixes on, including the "stock GAS" rows. So the whole difference in the table comes from the new way of
  sending the dash.

Measured with Unreal's own network emulation, a dedicated server and two clients on one PC (see
[How it is measured](#how-it-is-measured)).

## Why the stock dash is corrected

The player's computer is the *client*. It *predicts*: it plays the dash without waiting and asks the server at the same time.
GAS sends that request as a *reliable RPC*, a message the engine repeats until it arrives. Movement travels apart from it, as
*moves*: small records of the player's input with the client's time, sent all the time and without a guarantee that they
arrive. Three things go wrong when packets are lost:

1. **The server starts the dash late.** If the packet with the request is lost, the engine sends it again only about a
   round trip later. Until then the server moves the character without the dash. When the request finally arrives, the
   server starts the dash that much later, so the client finishes first, and its message "my dash is over" stops the
   server's dash before it covers the full distance.
2. **The server starts the dash too early.** After a loss, the next move covers all the lost time at once, say 40 ms. The
   client walked for 30 ms of them and pressed the key only in the last 10 ms. The server cannot see where inside those 40 ms
   the press was, so it dashes through all of them, and the character goes too far.
3. **The server ends the dash in another place.** Movement is calculated in steps, and the result depends on their length.
   If the dash ends in the middle of the server's long step, the server counts it as dash to the end, while the client had
   already started braking. They stop a few centimeters apart, and that is enough for a correction.

## How it is solved

- **The request rides in the moves.** Every move from the first one of the dash carries the ability, its prediction key (the
  number by which client and server recognise the same activation), the direction and the client's time of the start, until
  the server answers such a move. The server serves the first copy through the same entry point as the RPC, so all GAS checks
  apply. (GAS still sends its RPC, as it must for every prediction key; the server ignores it, since it cannot say when the
  dash started.)
- **The server starts the dash when the client did.** When a move covers lost time, the server splits it at the moment
  of the key press: first it moves the character as usual, then it starts the dash.
- **Only during the dash, moves are repeated.** Each packet brings the last eight moves again, until the server has answered
  the last move of the dash, for at most a second after it, and the server simulates those it is missing. A packet then takes
  121 bytes on average and 212 at most, instead of 16 for a character that mostly stands (at most about 21 KB/s, a fifth
  of Unreal's default limit).
- **A late dash is caught up with.** After a longer dropout the server counts the dash from the moment the client pressed
  the key, not from the moment the request arrived, so both end together. The part it has missed it simulates at once, up
  to `MaxAbilityCatchUpTime` (1 s, the whole dash).

  | Blackout (on the key press) | Catch-up limit | Distance on the server | Corrections that move the character |
  |---|---|---|---|
  | 0.7 s | 1.0 s | 1515-1524 cm | none |
  | 1.3 s, longer than the dash | 1.0 s | 1511 cm | one, 3-14 cm |
  | 0.7 s | 0.5 s | 1336-1354 cm | one, 168-178 cm |
  | 1.3 s, longer than the dash | 0.5 s | 761 cm | one, 752-757 cm |

- **Time on the run is counted once.** By default, if no moves arrive for 0.25 s, the server stops waiting and moves the
  character itself, with the last input it has. Say the player was running and pressed the dash during that silence. By the
  time the request arrives, the server has already counted that time as running, and the dash would count it again, so the
  character would end too far. So the server goes back to where it began moving the character itself, runs it again up to
  the moment of the key press with its own guessed input (even if the client's input was different), and starts the dash
  from there.

![A run, a dropout and a dash on the screen of the player who dashes, twice. Top: stock GAS, the character is pulled back and stops short. Bottom: this project.](Media/run_outage.gif)

**A longer dropout, on the run.** The same view, the screen of the player who dashes, and the same 150 ms each way. The character runs straight ahead for a second,
then nothing gets through for 0.7 s, and the dash is pressed 0.2 s into that silence. CONNECTION LOST counts how long the player's
computer has heard nothing.

- **Top, stock GAS.** The player runs and dashes. The server has received neither the request nor the moves, so after 0.25 s,
  by default, it moves the character on by itself, with the last input it had. When the connection returns, the player is
  pulled back to where the run alone would have taken the character, by a large jump and then by smaller ones. The request
  arrives after that. The server starts the dash late, and the client's report that its dash is over stops it soon after, so
  the server dashes for only part of the distance, and on the player's screen the dash looks hardly faster than the run.
- **Bottom, this project.** The first packet after the silence says when the dash began and in which direction. By then the
  server has already moved the character on by itself from the point where it stopped hearing the client, and a dash added on
  top would count that time twice, as running and as dash. So the server goes back to where, after 0.25 s of silence, it began
  moving the character itself, runs the character again up to the moment of the key press with its own guessed input (even if
  the client's input was different), makes up for the missed part of the dash and goes on together with the player.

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

To check this, the server was made to send a correction about 20 times a second even when the client was right. Such a
correction should move nothing. Before these fixes the character jumped by 250-300 cm; now it moves by 0.

## Code tour

In reading order; each header explains its part before the code in the `.cpp` next to it.

1. [`NetDemoAbility_Dash`](Source/OnlineThirdPerson/AbilitySystem/Abilities/NetDemoAbility_Dash.h): the dash itself, a predicted
   ability with a stock root motion task. It is the same in both modes.
2. [`NetDemoAbilitySystemComponent`](Source/OnlineThirdPerson/AbilitySystem/NetDemoAbilitySystemComponent.h): from a key press to
   an activation. In the `.cpp`, `ActivateWithPayload` sends the request, `HandleActivationRequestFromMove` receives it.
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
| `RunPieTest.bat bursts after` | 50 dashes, a 50 ms blackout every 500 ms |
| `RunPieTest.bat runbursts after` | the same blackouts, dashing while running |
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
| 3 | the same lag, a 50 ms blackout every 500 ms |
| B | drops this client's connection for 0.7 s |

The network keys act on both clients, so the other player sees a late picture as well. The automatic tests make only the first
client's network bad and keep its lag at 150 ms, so the numbers on screen differ a little from the tables above.
