"""Plays the game without a person: starts Play In Editor with a dedicated server and two clients, presses keys in the
client windows and checks what happened on the server and on both clients.

Run Tools/RunPieTest.bat with the editor closed. It starts the editor with this script, waits for it to close itself,
prints the result lines and returns a non-zero exit code unless the run passed. "RunPieTest.bat badnet" plays the
bad-network scenario instead: the first client gets lag and packet loss, and the checks are about ending up in agreement.
"RunPieTest.bat series" measures a series of dashes, first on a clean network and then on the bad one, and prints a table.
"RunPieTest.bat bursts" measures the same series with lag and with packet loss that comes in short bursts.
"RunPieTest.bat runbursts" is the burst series with dashes made while running.
"RunPieTest.bat refusal" makes the server refuse dashes and measures how far the client got and how soon it was back.
"RunPieTest.bat replay" makes the server correct moves that need no correction and checks that the client's replay stays put.
"RunPieTest.bat outage after" cuts the connection at the key press and checks how the server catches up.
"RunPieTest.bat jumps" and "RunPieTest.bat jumpbursts" measure jumps the way "series" and "bursts" measure dashes.
A second word "after", as in "RunPieTest.bat series after", plays the scenario with netdemo.Mode 1: the dash's activation
request also travels inside the character moves. Without it the dash is the stock one (netdemo.Mode 0).

Every check writes one log line that starts with "NetDemoTest:"; the last one is the overall result.

A scenario is a Python generator: each "yield" hands control back to the editor until its next frame, so a scenario
reads top to bottom although it lasts many frames.
"""
import math
import os
import random
import re
import statistics
import sys
import time
import traceback

import unreal

PREFIX = "NetDemoTest: "
ATTRIBUTE_SET = "/Script/OnlineThirdPerson.NetDemoAttributeSet"
SCREENSHOT_FOLDER = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()), "PieTest")
# Which of the two dashes is played: "before" (stock GAS) or "after" (the activation request travels in moves).
MODE = "after" if "after" in sys.argv[2:] else "before"

level_editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


# ----------------------------------------------------------------------------------------------------------------------
# Report
# ----------------------------------------------------------------------------------------------------------------------

class Report:
    def __init__(self):
        self.passed = 0
        self.failed = []

    def info(self, message):
        unreal.log(PREFIX + message)

    def check(self, name, condition, details=""):
        if condition:
            self.passed += 1
            unreal.log(PREFIX + "PASS  %s  %s" % (name, details))
        else:
            self.failed.append(name)
            unreal.log_error(PREFIX + "FAIL  %s  %s" % (name, details))

    def finish(self):
        total = self.passed + len(self.failed)
        if self.failed:
            unreal.log_error(PREFIX + "RESULT FAIL  %d of %d checks failed: %s" % (len(self.failed), total, ", ".join(self.failed)))
        else:
            unreal.log(PREFIX + "RESULT PASS  %d checks" % total)


# ----------------------------------------------------------------------------------------------------------------------
# Waiting
# ----------------------------------------------------------------------------------------------------------------------

def wait_seconds(seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        yield


def wait_until(condition, timeout, what):
    end = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > end:
            raise TimeoutError("Timed out after %.0f s waiting for %s" % (timeout, what))
        yield


# ----------------------------------------------------------------------------------------------------------------------
# Worlds and characters
# ----------------------------------------------------------------------------------------------------------------------

def pie_worlds():
    return list(unreal.EditorLevelLibrary.get_pie_worlds(True))


def server_world():
    for world in pie_worlds():
        if unreal.SystemLibrary.is_dedicated_server(world):
            return world
    return None


def client_worlds():
    """Client worlds in the order the editor created them."""
    worlds = [world for world in pie_worlds() if not unreal.SystemLibrary.is_server(world)]
    return sorted(worlds, key=lambda world: world.get_path_name())


def characters(world):
    return list(unreal.GameplayStatics.get_all_actors_of_class(world, unreal.NetDemoCharacter))


def local_character(client_world):
    return unreal.GameplayStatics.get_player_character(client_world, 0)


def player_id(character):
    state = character.get_editor_property("player_state")
    return state.get_editor_property("player_id") if state else None


def same_character_in(world, character):
    """The copy of a character that another machine (server or client) has."""
    wanted = player_id(character)
    if wanted is None:
        return None
    for candidate in characters(world):
        if player_id(candidate) == wanted:
            return candidate
    return None


def attribute(name):
    result = unreal.GameplayAttribute()
    result.import_text('(AttributeName="%s",Attribute=%s:%s,AttributeOwner="/Script/CoreUObject.Class\'%s\'")'
                       % (name, ATTRIBUTE_SET, name, ATTRIBUTE_SET))
    return result


def attribute_value(character, name):
    value, found = unreal.AbilitySystemLibrary.get_float_attribute(character, attribute(name))
    return value if found else None


def has_tag(character, tag_name):
    tag = unreal.GameplayTag()
    tag.import_text('(TagName="%s")' % tag_name)
    ability_system = unreal.AbilitySystemLibrary.get_ability_system_component(character)
    return ability_system.get_gameplay_tag_count(tag) > 0


def distance_2d(a, b):
    return math.hypot(a.x - b.x, a.y - b.y)


def log_file_path():
    """The log this editor writes: the one named on the command line, or the project's default."""
    match = re.search(r'-abslog="?([^" ]+)', unreal.SystemLibrary.get_command_line(), re.IGNORECASE)
    if match:
        return match.group(1)
    return os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_log_dir()), "OnlineThirdPerson.log")


def log_lines_after(marker):
    """The rest of every log line that contains the marker, oldest first."""
    unreal.SystemLibrary.execute_console_command(None, "FLUSHLOG")
    with open(log_file_path(), encoding="utf-8", errors="replace") as log_file:
        return [line.split(marker, 1)[1].strip() for line in log_file if marker in line]


def measurement_lines(kind):
    """What the game itself measured: the LogNetDemo lines of one kind ("Stopwatch" or "Correction"), oldest first."""
    return log_lines_after("LogNetDemo: %s: " % kind)


def stopwatch_records(movement):
    """The stopwatch lines about one kind of movement: "RootMotion" (a dash) or "LeftGround" (a jump)."""
    return [line for line in measurement_lines("Stopwatch") if "movement=%s " % movement in line]


def stopwatch_mark(line, machine):
    """Milliseconds of one mark in a Stopwatch line ("owner", "server", "observer"), or None when it says "none"."""
    match = re.search(machine + r"=([+-][0-9.]+) ms", line)
    return float(match.group(1)) if match else None


def dash_setting(name):
    """A number of the dash ability as the designer set it, so the checks follow the asset."""
    return unreal.get_default_object(unreal.load_asset("/Game/NetDemo/Abilities/GA_Dash").generated_class()).get_editor_property(name)


DASH_DISTANCE = dash_setting("distance")
DASH_SECONDS = dash_setting("duration")

# After its full distance the character still slides to a stop, and a dash ends with a whole frame.
DASH_LONGEST_DISTANCE = DASH_DISTANCE + 120.0

# A correction that moves the character less than this is an echo: the server answers again while its first correction travels.
MOVED_CM = 0.5

# A correction belongs to a dash when the corrected move was made between the key press and this long after the dash's end.
# The moment of the move counts and not the arrival of the correction, which is later by the ping.
DASH_WINDOW_TAIL_SECONDS = 0.3


# How long to wait for all machines to agree after something changed. Longer when the network is made bad.
settle_seconds = 0.5


def settle():
    yield from wait_seconds(settle_seconds)


def place(client_world, x, y, yaw):
    """Moves the client's character on the server (the client is then corrected) and turns its camera."""
    on_server = same_character_in(server_world(), local_character(client_world))
    on_server.set_actor_location(unreal.Vector(x, y, on_server.get_actor_location().z), False, True)
    controller = unreal.GameplayStatics.get_player_controller(client_world, 0)
    controller.set_control_rotation(unreal.Rotator(pitch=0.0, yaw=yaw, roll=0.0))
    yield from settle()


def set_bad_network(client_world, lag_milliseconds, loss_percent):
    """Delays and drops this client's packets in both directions with the engine's own emulation commands."""
    global settle_seconds
    for command in ("NetEmulation.PktLag %d" % lag_milliseconds,
                    "NetEmulation.PktIncomingLagMin %d" % lag_milliseconds,
                    "NetEmulation.PktIncomingLagMax %d" % lag_milliseconds,
                    "NetEmulation.PktLoss %d" % loss_percent,
                    "NetEmulation.PktIncomingLoss %d" % loss_percent):
        unreal.SystemLibrary.execute_console_command(client_world, command)
    settle_seconds = 0.5 + 4.0 * lag_milliseconds / 1000.0


# Called once per editor frame while a scenario runs: the way to keep something going in the background of a scenario.
frame_hooks = []


def start_loss_bursts(client_world, burst_milliseconds, period_seconds):
    """From now on, once per period this client loses every packet in both directions for a moment.
    The loss itself is the engine's own "net pktlossburst" command; this only repeats it."""
    next_burst = [time.monotonic()]

    def burst_when_due():
        if time.monotonic() >= next_burst[0]:
            next_burst[0] += period_seconds
            unreal.SystemLibrary.execute_console_command(client_world, "net pktlossburst=%d" % burst_milliseconds)

    frame_hooks.append(burst_when_due)


def let_frames_settle():
    """Reading the log stalls the editor for one long frame, and a long frame is a long move. If the packet with that
    move were then lost, the server would simulate the next move, the first one of the dash, over all that time.
    A pause puts ordinary frames between the reading and the key press."""
    yield from wait_seconds(0.3)


def ping_milliseconds(client_world):
    state = local_character(client_world).get_editor_property("player_state")
    return state.get_ping_in_milliseconds()


def measure_frame_rate(seconds):
    frames = 0
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        frames += 1
        yield
    return frames / seconds


# ----------------------------------------------------------------------------------------------------------------------
# Input: the Enhanced Input console commands press a key for the first local player of the given world
# ----------------------------------------------------------------------------------------------------------------------

def press(client_world, key):
    unreal.SystemLibrary.execute_console_command(client_world, "Input.+key " + key)


def release(client_world, key):
    unreal.SystemLibrary.execute_console_command(client_world, "Input.-key " + key)


def hold(client_world, key, seconds):
    press(client_world, key)
    yield from wait_seconds(seconds)
    release(client_world, key)


def screenshot(client_world, name):
    os.makedirs(SCREENSHOT_FOLDER, exist_ok=True)
    path = os.path.join(SCREENSHOT_FOLDER, name + ".png").replace("\\", "/")
    unreal.SystemLibrary.execute_console_command(client_world, 'HighResShot 1 filename="%s"' % path)
    yield from wait_seconds(0.5)


# ----------------------------------------------------------------------------------------------------------------------
# Session
# ----------------------------------------------------------------------------------------------------------------------

def start_play(report):
    """Starts Play with the settings saved in the editor: a dedicated server and two clients in this process."""
    yield from wait_seconds(3.0)
    level_editor.editor_request_begin_play()
    yield from wait_until(lambda: server_world() is not None and len(client_worlds()) == 2, 60.0, "a dedicated server and two clients")
    yield from wait_until(lambda: all(local_character(world) for world in client_worlds()), 30.0, "both clients to possess a character")
    yield from wait_until(lambda: len(characters(server_world())) == 2 and all(len(characters(world)) == 2 for world in client_worlds()),
                          30.0, "both characters to exist on every machine")
    # Lets the first replication of attributes and abilities arrive.
    yield from wait_seconds(1.0)
    # One console variable for the whole editor process, so it covers the server and both clients.
    unreal.SystemLibrary.execute_console_command(server_world(), "netdemo.Mode %d" % (1 if MODE == "after" else 0))
    report.info("play started: server and %d clients, dash mode: %s" % (len(client_worlds()), MODE))


def run(scenario):
    """Advances the scenario one step per editor frame, then stops Play, prints the result and closes the editor."""
    report = Report()

    def session():
        try:
            yield from scenario(report)
        except Exception:
            report.check("scenario ran to the end", False, traceback.format_exc())
        frame_hooks.clear()
        if level_editor.is_in_play_in_editor():
            level_editor.editor_request_end_play()
            yield from wait_until(lambda: not level_editor.is_in_play_in_editor(), 30.0, "Play to stop")
        report.finish()
        unreal.SystemLibrary.quit_editor()

    steps = session()
    handle = None

    def tick(delta_seconds):
        try:
            for hook in list(frame_hooks):
                hook()
            next(steps)
        except StopIteration:
            unreal.unregister_slate_post_tick_callback(handle)
        except Exception:
            unreal.log_error(PREFIX + "RESULT FAIL  the test driver itself failed:\n" + traceback.format_exc())
            unreal.unregister_slate_post_tick_callback(handle)
            unreal.SystemLibrary.quit_editor()

    handle = unreal.register_slate_post_tick_callback(tick)


# ----------------------------------------------------------------------------------------------------------------------
# Scenarios
# ----------------------------------------------------------------------------------------------------------------------

def check_connection_and_attributes(report):
    server = server_world()
    for index, client in enumerate(client_worlds()):
        mine = local_character(client)
        on_server = same_character_in(server, mine)
        report.check("client %d: its character exists on the server" % index, on_server is not None)
        if on_server is None:
            continue

        for name, expected in (("MaxHealth", 100.0), ("Health", 100.0), ("MaxStamina", 100.0), ("Stamina", 100.0), ("MoveSpeed", 500.0)):
            server_value = attribute_value(on_server, name)
            client_value = attribute_value(mine, name)
            report.check("client %d: %s set on the server and replicated" % (index, name),
                         server_value == expected and client_value == expected,
                         "server=%s client=%s expected=%s" % (server_value, client_value, expected))

        others = [character for character in characters(client) if character != mine]
        other_health = attribute_value(others[0], "Health") if others else None
        report.check("client %d: sees the other player's health" % index, other_health == 100.0, "value=%s" % other_health)


# Movement checks run along an empty lane of the map: they start here and head along +X.
LANE_START = (-3000.0, 2500.0)
LANE_YAW = 0.0


def lane_setup():
    """Puts the first client's character at the start of the lane and returns its copies: owner, server, other client."""
    server = server_world()
    first, second = client_worlds()
    yield from place(first, LANE_START[0], LANE_START[1], LANE_YAW)
    mine = local_character(first)
    return mine, same_character_in(server, mine), same_character_in(second, mine)


def face_lane(client_world):
    """Turns the body of the client's character along the lane: a dash without movement input goes where the body faces.
    Right before the key press, and until the turn has lasted a whole frame: the client's movement undoes it when it
    combines a held-back move with the next one, and a late correction of the teleport undoes it too."""
    mine = local_character(client_world)
    facing = False
    while not facing:
        for copy in (mine, same_character_in(server_world(), mine)):
            copy.set_actor_rotation(unreal.Rotator(pitch=0.0, yaw=LANE_YAW, roll=0.0), True)
        yield
        facing = abs(mine.get_actor_rotation().yaw - LANE_YAW) < 1.0


def check_positions_agree(report, name, mine, on_server, on_second):
    owner_error = distance_2d(mine.get_actor_location(), on_server.get_actor_location())
    other_error = distance_2d(on_second.get_actor_location(), on_server.get_actor_location())
    report.check("%s: owner and server agree on the final position" % name, owner_error < 5.0, "difference %.1f cm" % owner_error)
    report.check("%s: the other client sees the same final position" % name, other_error < 5.0, "difference %.1f cm" % other_error)


def check_walking(report):
    """Holds W on the first client and compares where its character ends up on each machine."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()

    start = on_server.get_actor_location()
    yield from hold(first, "W", 1.0)
    yield from wait_seconds(1.0)

    walked = distance_2d(start, on_server.get_actor_location())
    report.check("walking: 1 s of W moves the character on the server", 350.0 < walked < 560.0, "moved %.0f cm" % walked)
    check_positions_agree(report, "walking", mine, on_server, on_second)


def check_jump(report):
    first = client_worlds()[0]
    on_server = same_character_in(server_world(), local_character(first))

    ground = on_server.get_actor_location().z
    highest = ground
    press(first, "SpaceBar")
    end = time.monotonic() + 0.8
    while time.monotonic() < end:
        highest = max(highest, on_server.get_actor_location().z)
        yield
    release(first, "SpaceBar")
    report.check("jump: Space lifts the character on the server", highest - ground > 30.0, "rose %.0f cm" % (highest - ground))

    # The stopwatch times a jump like a dash. Its record closes about 2 s after the first mark.
    yield from wait_seconds(2.5)
    records = stopwatch_records("LeftGround")
    marks = [stopwatch_mark(records[-1], machine) for machine in ("owner", "server", "observer")] if records else []
    report.check("jump: the stopwatch wrote one record with all three marks in order",
                 len(records) == 1 and None not in marks and marks[0] <= marks[1] <= marks[2], "records: %s" % records)


def check_dash(report):
    """Q with no movement input: a dash straight ahead that costs stamina and starts a cooldown."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")

    start = on_server.get_actor_location()
    yield from face_lane(first)
    yield from hold(first, "Q", 0.1)
    report.check("dash: the owner shows the cooldown at once", has_tag(mine, "Cooldown.Dash"))
    owner_stamina = attribute_value(mine, "Stamina")
    report.check("dash: the owner shows the stamina cost at once", owner_stamina < 80.0, "stamina %.1f" % owner_stamina)
    server_stamina = attribute_value(on_server, "Stamina")
    report.check("dash: the server took the stamina", 75.0 <= server_stamina < 80.0, "stamina %.1f" % server_stamina)

    yield from wait_seconds(DASH_SECONDS + 0.5)
    dashed = distance_2d(start, on_server.get_actor_location())
    report.check("dash: the server moved the character the dash distance", DASH_DISTANCE - 10.0 < dashed < DASH_LONGEST_DISTANCE, "moved %.0f cm" % dashed)
    check_positions_agree(report, "dash", mine, on_server, on_second)
    report.check("dash: cooldown is on the server and on the other client",
                 has_tag(on_server, "Cooldown.Dash") and has_tag(on_second, "Cooldown.Dash"))

    # A second press during the cooldown must do nothing anywhere.
    before_second_press = on_server.get_actor_location()
    yield from hold(first, "Q", 0.1)
    yield from wait_seconds(0.5)
    moved = distance_2d(before_second_press, on_server.get_actor_location())
    report.check("dash: pressing again during the cooldown does nothing", moved < 5.0, "moved %.0f cm" % moved)

    yield from wait_seconds(1.5)
    report.check("dash: the cooldown ends on the server and on the owner",
                 not has_tag(on_server, "Cooldown.Dash") and not has_tag(mine, "Cooldown.Dash"))

    # The game's own stopwatch: one record for the one dash that happened, complete about 2 s after it.
    records = stopwatch_records("RootMotion")
    report.check("dash: the stopwatch wrote one record", len(records) == 1, "records: %s" % records)
    if records:
        marks = [stopwatch_mark(records[-1], machine) for machine in ("owner", "server", "observer")]
        report.check("dash: the record has all three marks in order, the owner's within a frame of the key press",
                     None not in marks and "InputTag.Ability.Dash" in records[-1] and 0.0 <= marks[0] < 5.0 and marks[0] <= marks[1] <= marks[2],
                     records[-1])

    # The direction is chosen on the client and sent with the activation: steering left must dash to the left.
    # Left and not right: there the floor is wide enough for a whole dash.
    press(first, "A")
    yield from wait_seconds(0.3)
    start = on_server.get_actor_location()
    yield from hold(first, "Q", 0.1)
    release(first, "A")
    yield from wait_seconds(DASH_SECONDS + 0.5)
    end = on_server.get_actor_location()
    report.check("dash: steering left sends the server to the left", start.y - end.y > DASH_DISTANCE - 50.0 and abs(end.x - start.x) < 60.0,
                 "moved %.0f cm left, %.0f cm forward" % (start.y - end.y, end.x - start.x))
    check_positions_agree(report, "steered dash", mine, on_server, on_second)


def check_sprint(report):
    """Left Shift with W: faster movement that drains stamina on the server while it lasts."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")

    start = on_server.get_actor_location()
    press(first, "LeftShift")
    press(first, "W")
    yield from wait_seconds(1.0)
    report.check("sprint: the server marks the character as sprinting", has_tag(on_server, "State.Sprinting"))
    report.check("sprint: the other client sees the sprinting tag", has_tag(on_second, "State.Sprinting"))
    yield from wait_seconds(1.0)
    release(first, "W")
    release(first, "LeftShift")

    ran = distance_2d(start, on_server.get_actor_location())
    report.check("sprint: 2 s of sprint cover more ground than walking could", 1300.0 < ran < 1700.0, "moved %.0f cm" % ran)
    server_stamina = attribute_value(on_server, "Stamina")
    report.check("sprint: stamina drained on the server", 40.0 < server_stamina < 65.0, "stamina %.1f" % server_stamina)

    yield from wait_seconds(1.0)
    report.check("sprint: the tag is gone after release", not has_tag(on_server, "State.Sprinting") and not has_tag(on_second, "State.Sprinting"))
    check_positions_agree(report, "sprint", mine, on_server, on_second)
    owner_stamina = attribute_value(mine, "Stamina")
    report.check("sprint: the owner sees stamina coming back", owner_stamina > server_stamina, "stamina %.1f" % owner_stamina)


def check_exhaustion(report):
    """Sprinting until stamina runs out: the server forbids sprinting for a while, whatever the client asks."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")

    press(first, "LeftShift")
    press(first, "W")
    yield from wait_until(lambda: has_tag(on_server, "State.Exhausted"), 8.0, "the server to declare exhaustion")
    yield from wait_seconds(0.3)
    report.check("exhaustion: the owner learns about it", has_tag(mine, "State.Exhausted"))
    report.check("exhaustion: sprinting stops on the server", not has_tag(on_server, "State.Sprinting"))

    start = on_server.get_actor_location()
    yield from wait_seconds(1.0)
    walked = distance_2d(start, on_server.get_actor_location())
    report.check("exhaustion: the character only walks although sprint is held", 420.0 < walked < 560.0, "moved %.0f cm in 1 s" % walked)

    # Letting go of sprint and pressing it again while still exhausted must end the same way as holding it through.
    release(first, "LeftShift")
    yield from wait_seconds(0.2)
    press(first, "LeftShift")
    yield from wait_seconds(0.2)
    report.check("exhaustion: pressing sprint again does not get around it", has_tag(on_server, "State.Exhausted")
                 and not has_tag(on_server, "State.Sprinting"))

    yield from wait_until(lambda: not has_tag(on_server, "State.Exhausted"), 4.0, "exhaustion to end")
    yield from wait_seconds(0.5)
    report.check("exhaustion: sprint resumes by itself when it ends", has_tag(on_server, "State.Sprinting"))
    release(first, "W")
    release(first, "LeftShift")
    yield from wait_seconds(1.0)
    check_positions_agree(report, "exhaustion", mine, on_server, on_second)


def copies_of_second_character():
    """The second client's character as its owner, the server and the first client have it."""
    first, second = client_worlds()
    victim = local_character(second)
    return victim, same_character_in(server_world(), victim), same_character_in(first, victim)


def face_to_face(distance):
    """Stands the first client's character at the lane start and the second client's character in front of it."""
    first, second = client_worlds()
    yield from place(second, LANE_START[0] + distance, LANE_START[1], LANE_YAW + 180.0)
    yield from place(first, LANE_START[0], LANE_START[1], LANE_YAW)


def check_attack(report):
    """Left mouse button: the client names the target, the server takes its health, everybody sees the new value."""
    first = client_worlds()[0]
    yield from face_to_face(200.0)
    attacker = local_character(first)
    victim, victim_on_server, victim_on_first = copies_of_second_character()

    yield from hold(first, "LeftMouseButton", 0.1)
    report.check("attack: the attacker shows the cooldown at once", has_tag(attacker, "Cooldown.Attack"))
    yield from screenshot(first, "attack")
    health = [attribute_value(character, "Health") for character in (victim_on_server, victim, victim_on_first)]
    report.check("attack: the server takes 20 health from the target", health[0] == 80.0, "health %s" % health[0])
    report.check("attack: the target's owner and the attacker see the new health", health[1] == 80.0 and health[2] == 80.0,
                 "owner %s, attacker %s" % (health[1], health[2]))
    yield from wait_seconds(1.0)

    yield from face_to_face(700.0)
    yield from hold(first, "LeftMouseButton", 0.1)
    yield from wait_seconds(0.5)
    health = attribute_value(victim_on_server, "Health")
    report.check("attack: a target out of range keeps its health", health == 80.0, "health %s" % health)
    yield from wait_seconds(1.0)

    # The swing is an animation only: it must neither stop a walking character nor swallow a dash.
    attacker_on_server = same_character_in(server_world(), attacker)
    yield from place(first, LANE_START[0], LANE_START[1] + 400.0, LANE_YAW)
    press(first, "W")
    yield from wait_seconds(0.5)
    start = attacker_on_server.get_actor_location()
    yield from hold(first, "LeftMouseButton", 0.1)
    yield from wait_seconds(0.7)
    walked = distance_2d(start, attacker_on_server.get_actor_location())
    release(first, "W")
    report.check("attack: swinging does not stop a walking character", walked > 330.0, "moved %.0f cm in 0.8 s" % walked)
    yield from wait_seconds(1.0)

    yield from wait_until(lambda: attribute_value(attacker_on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")
    start = attacker_on_server.get_actor_location()
    yield from hold(first, "LeftMouseButton", 0.1)
    yield from hold(first, "Q", 0.1)
    yield from wait_seconds(DASH_SECONDS + 0.5)
    dashed = distance_2d(start, attacker_on_server.get_actor_location())
    report.check("attack: a dash during the swing covers its full distance", dashed > DASH_DISTANCE - 10.0, "moved %.0f cm" % dashed)
    check_positions_agree(report, "dash during a swing", attacker, attacker_on_server, same_character_in(client_worlds()[1], attacker))
    yield from wait_seconds(2.0)


def check_death_and_respawn(report):
    """Attacks until the target dies: it stops moving, turns into a body, and the player gets a new character."""
    first, second = client_worlds()
    yield from face_to_face(200.0)
    victim, victim_on_server, victim_on_first = copies_of_second_character()

    for _ in range(4):
        yield from hold(first, "LeftMouseButton", 0.1)
        yield from wait_seconds(1.0)
    report.check("death: the server marks the target dead", has_tag(victim_on_server, "State.Dead"),
                 "health %s" % attribute_value(victim_on_server, "Health"))
    report.check("death: its owner and the attacker see the dead tag", has_tag(victim, "State.Dead") and has_tag(victim_on_first, "State.Dead"))

    before = victim_on_server.get_actor_location()
    yield from hold(second, "W", 0.5)
    moved = distance_2d(before, victim_on_server.get_actor_location())
    report.check("death: the dead character does not move", moved < 5.0, "moved %.0f cm" % moved)
    yield from screenshot(first, "death")

    def respawned():
        character = local_character(second)
        return character is not None and character != victim and player_id(character) is not None \
            and attribute_value(character, "Health") == 100.0

    yield from wait_until(respawned, 8.0, "the dead player to get a new character")
    yield from wait_seconds(0.5)
    new_character = local_character(second)
    new_on_server = same_character_in(server_world(), new_character)
    report.check("respawn: the new character is alive with full health on the server",
                 new_on_server is not None and attribute_value(new_on_server, "Health") == 100.0 and not has_tag(new_on_server, "State.Dead"))
    report.check("respawn: every machine has two characters again",
                 all(len(characters(world)) == 2 for world in [server_world()] + client_worlds()))

    start = new_on_server.get_actor_location()
    yield from hold(second, "W", 1.0)
    yield from wait_seconds(0.5)
    walked = distance_2d(start, new_on_server.get_actor_location())
    report.check("respawn: the new character obeys input", walked > 300.0, "moved %.0f cm" % walked)
    error = distance_2d(new_character.get_actor_location(), new_on_server.get_actor_location())
    report.check("respawn: owner and server agree on its position", error < 5.0, "difference %.1f cm" % error)


def check_slow_shot(report):
    """Right mouse button: a long-range hit that damages the target and halves its speed for a while."""
    first, second = client_worlds()
    yield from face_to_face(800.0)
    victim, victim_on_server, victim_on_first = copies_of_second_character()
    health_before = attribute_value(victim_on_server, "Health")

    yield from hold(first, "RightMouseButton", 0.1)
    yield from wait_seconds(0.4)
    report.check("slow shot: the server damages the far target", attribute_value(victim_on_server, "Health") == health_before - 10.0,
                 "health %s -> %s" % (health_before, attribute_value(victim_on_server, "Health")))
    report.check("slow shot: every machine sees the slowed tag",
                 has_tag(victim_on_server, "State.Slowed") and has_tag(victim, "State.Slowed") and has_tag(victim_on_first, "State.Slowed"))
    speeds = [attribute_value(character, "MoveSpeed") for character in (victim_on_server, victim)]
    report.check("slow shot: move speed is halved on the server and for the target's owner", speeds == [250.0, 250.0], "speeds %s" % speeds)

    start = victim_on_server.get_actor_location()
    yield from hold(second, "W", 1.0)
    walked = distance_2d(start, victim_on_server.get_actor_location())
    report.check("slow shot: the slowed character covers half the usual ground", 180.0 < walked < 270.0, "moved %.0f cm in 1 s" % walked)

    yield from wait_seconds(2.5)
    speeds = [attribute_value(character, "MoveSpeed") for character in (victim_on_server, victim)]
    report.check("slow shot: speed returns when the effect ends", speeds == [500.0, 500.0] and not has_tag(victim_on_server, "State.Slowed"),
                 "speeds %s" % speeds)
    error = distance_2d(victim.get_actor_location(), victim_on_server.get_actor_location())
    report.check("slow shot: the target's owner and the server agree on its position", error < 5.0, "difference %.1f cm" % error)


def check_stun_strike(report):
    """E: a short-range hit after which the target can neither move nor use abilities for a while."""
    first, second = client_worlds()
    yield from face_to_face(200.0)
    victim, victim_on_server, victim_on_first = copies_of_second_character()
    yield from wait_until(lambda: attribute_value(victim_on_server, "Stamina") >= 99.0, 15.0, "the target's stamina to refill")

    yield from hold(first, "E", 0.1)
    yield from wait_seconds(0.3)
    report.check("stun: every machine sees the stunned tag",
                 has_tag(victim_on_server, "State.Stunned") and has_tag(victim, "State.Stunned") and has_tag(victim_on_first, "State.Stunned"))

    start = victim_on_server.get_actor_location()
    press(second, "W")
    yield from hold(second, "Q", 0.1)
    yield from wait_seconds(0.5)
    release(second, "W")
    moved = distance_2d(start, victim_on_server.get_actor_location())
    report.check("stun: the target can neither walk nor dash", moved < 5.0, "moved %.0f cm" % moved)
    report.check("stun: the refused dash costs nothing", attribute_value(victim_on_server, "Stamina") >= 99.0
                 and not has_tag(victim_on_server, "Cooldown.Dash") and not has_tag(victim, "Cooldown.Dash"))

    yield from wait_seconds(1.2)
    report.check("stun: the tag is gone when the effect ends", not has_tag(victim_on_server, "State.Stunned") and not has_tag(victim, "State.Stunned"))
    start = victim_on_server.get_actor_location()
    yield from place(second, start.x, start.y, 0.0)
    yield from hold(second, "W", 0.5)
    yield from wait_seconds(0.3)
    moved = distance_2d(start, victim_on_server.get_actor_location())
    report.check("stun: the target moves again afterwards", moved > 100.0, "moved %.0f cm" % moved)


def check_regeneration(report):
    """R: a self buff. The owner shows it at once, the server heals in ticks, everybody sees the tag."""
    first, second = client_worlds()
    yield from face_to_face(200.0)
    victim, victim_on_server, victim_on_first = copies_of_second_character()
    for _ in range(2):
        yield from hold(first, "LeftMouseButton", 0.1)
        yield from wait_seconds(1.0)
    health_before = attribute_value(victim_on_server, "Health")

    yield from hold(second, "R", 0.1)
    report.check("regeneration: the owner shows the buff and the cooldown at once",
                 has_tag(victim, "State.Regenerating") and has_tag(victim, "Cooldown.Regeneration"))
    yield from wait_seconds(0.4)
    report.check("regeneration: the server and the other client see the buff",
                 has_tag(victim_on_server, "State.Regenerating") and has_tag(victim_on_first, "State.Regenerating"))

    yield from wait_seconds(5.2)
    healed = attribute_value(victim_on_server, "Health") - health_before
    report.check("regeneration: five ticks of 8 health on the server", healed == 40.0, "health %s -> %s" % (health_before, health_before + healed))
    report.check("regeneration: the owner sees the same health", attribute_value(victim, "Health") == health_before + healed)
    report.check("regeneration: the buff is gone, the cooldown is not",
                 not has_tag(victim_on_server, "State.Regenerating") and not has_tag(victim, "State.Regenerating")
                 and has_tag(victim_on_server, "Cooldown.Regeneration"))


def scenario_all(report):
    yield from start_play(report)
    frame_rate = yield from measure_frame_rate(2.0)
    report.info("frame rate with a server and two clients: %.0f frames per second" % frame_rate)

    check_connection_and_attributes(report)
    yield from check_walking(report)
    yield from check_jump(report)
    yield from check_dash(report)
    yield from screenshot(client_worlds()[0], "hud")
    yield from check_sprint(report)
    yield from check_exhaustion(report)
    yield from check_attack(report)
    yield from check_death_and_respawn(report)
    yield from check_slow_shot(report)
    yield from check_stun_strike(report)
    yield from check_regeneration(report)
    # Only the client that plays inside the editor's own viewport can be captured this way.
    yield from screenshot(client_worlds()[0], "client_0")


# ----------------------------------------------------------------------------------------------------------------------
# Bad network: the first client has lag and loss. The checks are not about timing but about the end state:
# after every action all machines must agree again and nothing may stay stuck.
# ----------------------------------------------------------------------------------------------------------------------

BAD_LAG_MILLISECONDS = 150
BAD_LOSS_PERCENT = 10


def check_agreement(report, name, client_world):
    """Owner, server and the other client must hold the client's character in the same place."""
    yield from settle()
    server = server_world()
    mine = local_character(client_world)
    on_server = same_character_in(server, mine)
    other_world = [world for world in client_worlds() if world != client_world][0]
    on_other = same_character_in(other_world, mine)
    owner_error = distance_2d(mine.get_actor_location(), on_server.get_actor_location())
    other_error = distance_2d(on_other.get_actor_location(), on_server.get_actor_location())
    report.check("%s: owner and server agree afterwards" % name, owner_error < 5.0, "difference %.1f cm" % owner_error)
    report.check("%s: the other client agrees afterwards" % name, other_error < 5.0, "difference %.1f cm" % other_error)


def corrections():
    """All position corrections the game has logged so far: the jump on screen and the server's disagreement it made up
    for (both cm), and the moment the client had made the corrected move (the PC's clock, seconds)."""
    found = [re.search(r"jump=([0-9.]+) cm error=([0-9.]+) cm moved=([0-9.]+)", line) for line in measurement_lines("Correction")]
    return [dict(jump=float(match.group(1)), error=float(match.group(2)), moved=float(match.group(3))) for match in found]


def dash_window(record):
    """The moves made between these two moments belong to the dash of this stopwatch record."""
    pressed = float(re.search(r"pressed=([0-9.]+)", record).group(1))
    return pressed, pressed + DASH_SECONDS + DASH_WINDOW_TAIL_SECONDS


def bad_network_dashes(report, count):
    first = client_worlds()[0]
    distances = []
    jumps = []
    for index in range(count):
        mine, on_server, on_second = yield from lane_setup()
        yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")
        start = on_server.get_actor_location()
        # Corrections are counted from here, so those caused by moving the character to the lane are left out.
        corrections_before = len(corrections())
        yield from let_frames_settle()
        yield from face_lane(first)
        yield from hold(first, "Q", 0.1)
        yield from wait_seconds(DASH_SECONDS + 0.75)
        yield from check_agreement(report, "dash %d" % index, first)
        distances.append(distance_2d(start, on_server.get_actor_location()))
        jumps += [correction["jump"] for correction in corrections()[corrections_before:]]
        yield from wait_seconds(2.0)
        report.check("dash %d: no cooldown left behind" % index, not has_tag(mine, "Cooldown.Dash") and not has_tag(on_server, "Cooldown.Dash"))
    report.info("position corrections on the lagging client during %d dashes: %d, largest jump %.0f cm"
                % (count, len(jumps), max(jumps, default=0.0)))
    report.info("dash distance on the server over %d dashes: %.0f to %.0f cm (%.0f plus the stop on a clean network)"
                % (count, min(distances), max(distances), DASH_DISTANCE))

    yield from wait_seconds(2.0)
    records = stopwatch_records("RootMotion")[-count:]
    for record in records:
        report.info("stopwatch: " + record)
    # A dash without a server mark is one the server never moved: the stock dash loses it when the packet with the
    # activation is lost. That is a measurement, not a failure of the test.
    server_marks = [stopwatch_mark(record, "server") for record in records]
    applied = [mark for mark in server_marks if mark is not None]
    report.info("the server moved the character in %d of %d dashes" % (len(applied), count))
    report.check("dashes: the stopwatch recorded each one, and no server mark is earlier than the lag",
                 len(records) == count and all(mark >= BAD_LAG_MILLISECONDS for mark in applied),
                 "server marks: %s" % server_marks)


def bad_network_sprint(report):
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")
    press(first, "LeftShift")
    press(first, "W")
    yield from wait_until(lambda: has_tag(on_server, "State.Exhausted"), 10.0, "the server to declare exhaustion")
    yield from wait_until(lambda: not has_tag(on_server, "State.Exhausted"), 5.0, "exhaustion to end")
    yield from wait_seconds(1.0)
    release(first, "W")
    release(first, "LeftShift")
    yield from check_agreement(report, "sprint through exhaustion", first)
    report.check("sprint: no sprinting tag left behind", not has_tag(on_server, "State.Sprinting"))
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")
    yield from settle()
    owner_stamina = attribute_value(mine, "Stamina")
    report.check("sprint: the owner ends with the server's stamina", owner_stamina >= 99.0, "stamina %.1f" % owner_stamina)


def bad_network_attacks(report):
    """The lagging client attacks a standing target: every hit must land, late but exactly once."""
    first = client_worlds()[0]
    yield from face_to_face(200.0)
    victim, victim_on_server, victim_on_first = copies_of_second_character()
    health_before = attribute_value(victim_on_server, "Health")
    for _ in range(3):
        yield from hold(first, "LeftMouseButton", 0.1)
        # Far longer than the cooldown: the client does not predict its end and, after a lost packet, keeps it
        # for several round trips more than the server does. A press made too early would simply not start.
        yield from wait_seconds(3.0)
    yield from settle()
    health = [attribute_value(character, "Health") for character in (victim_on_server, victim, victim_on_first)]
    report.check("attack: three hits from the lagging client cost exactly 60 health everywhere",
                 health == [health_before - 60.0] * 3, "before %s, now %s" % (health_before, health))


def bad_network_debuffs(report):
    """The clean client slows and stuns the lagging one while it walks: the server's word must win everywhere."""
    first, second = client_worlds()
    yield from place(first, LANE_START[0] + 200.0, LANE_START[1], LANE_YAW)
    yield from place(second, LANE_START[0], LANE_START[1], LANE_YAW)
    press(first, "W")
    yield from hold(second, "RightMouseButton", 0.1)
    yield from wait_seconds(3.5)
    yield from hold(second, "E", 0.1)
    yield from wait_seconds(2.5)
    release(first, "W")
    mine = local_character(first)
    on_server = same_character_in(server_world(), mine)
    yield from check_agreement(report, "walking through slow and stun", first)
    report.check("debuffs: nothing left on the lagging client",
                 not has_tag(mine, "State.Slowed") and not has_tag(mine, "State.Stunned") and attribute_value(mine, "MoveSpeed") == 500.0)
    report.check("debuffs: the server did damage the lagging client", attribute_value(on_server, "Health") < 100.0)


def bad_network_death(report):
    """The clean client kills the lagging one: it must get a new, working character."""
    first, second = client_worlds()
    yield from place(first, LANE_START[0] + 200.0, LANE_START[1], LANE_YAW)
    yield from place(second, LANE_START[0], LANE_START[1], LANE_YAW)
    old_character = local_character(first)
    old_on_server = same_character_in(server_world(), old_character)
    for _ in range(6):
        if has_tag(old_on_server, "State.Dead"):
            break
        yield from hold(second, "LeftMouseButton", 0.1)
        yield from wait_seconds(1.0)
    report.check("death: the lagging client's character dies on the server", has_tag(old_on_server, "State.Dead"))

    def respawned():
        character = local_character(first)
        return character is not None and character != old_character and player_id(character) is not None \
            and attribute_value(character, "Health") == 100.0

    yield from wait_until(respawned, 10.0, "the lagging client to get a new character")
    yield from settle()
    new_on_server = same_character_in(server_world(), local_character(first))
    start = new_on_server.get_actor_location()
    yield from hold(first, "W", 1.0)
    yield from check_agreement(report, "walking after respawn", first)
    walked = distance_2d(start, new_on_server.get_actor_location())
    report.check("respawn: the new character obeys the lagging client", walked > 300.0, "moved %.0f cm" % walked)


def scenario_bad_network(report):
    yield from start_play(report)
    first = client_worlds()[0]
    set_bad_network(first, BAD_LAG_MILLISECONDS, BAD_LOSS_PERCENT)
    yield from wait_seconds(4.0)
    ping = ping_milliseconds(first)
    report.info("first client: %d ms of lag each way, %d%% loss each way, measured ping %.0f ms"
                % (BAD_LAG_MILLISECONDS, BAD_LOSS_PERCENT, ping))
    report.check("the emulation is on", ping > 1.5 * BAD_LAG_MILLISECONDS, "ping %.0f ms" % ping)

    yield from bad_network_dashes(report, 8)
    yield from bad_network_sprint(report)
    yield from bad_network_attacks(report)
    yield from bad_network_debuffs(report)
    yield from bad_network_death(report)


# ----------------------------------------------------------------------------------------------------------------------
# Series: many dashes in a row, measured by the game's own stopwatch and correction counter and summed up in a table
# ----------------------------------------------------------------------------------------------------------------------

CLEAN_SERIES_DASHES = 10
BAD_SERIES_DASHES = 50


# In a running series W is held from before the press until the dash is over and the character runs on.
RUN_ON_SECONDS = DASH_SECONDS + 0.5


def movement_series(report, name, count, key, movement, running=False):
    """Presses the key count times on the first client ("Q" for a dash, "SpaceBar" for a jump), standing still or while
    running, and returns one row of measurements per press."""
    first = client_worlds()[0]
    rows = []
    # One round of this loop lasts almost a whole number of burst periods. Without a random pause the key presses would
    # keep the same distance from the bursts and miss the worst one, a burst right at the start of the dash.
    pauses = random.Random(1)
    for index in range(count):
        mine, on_server, on_second = yield from lane_setup()
        # The client keeps its cooldown longer than the server on a bad network; a press made too early would not start.
        yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0 and not has_tag(mine, "Cooldown.Dash"),
                              20.0, "stamina to refill and the cooldown to end")
        start = on_server.get_actor_location()
        corrections_before = len(corrections())
        records_before = len(stopwatch_records(movement))
        step_cuts_before = len(measurement_lines("Activation"))
        yield from let_frames_settle()
        yield from wait_seconds(pauses.uniform(0.0, BURST_PERIOD_SECONDS))
        if running:
            press(first, "W")
            yield from wait_seconds(0.3)
        else:
            yield from face_lane(first)
        press(first, key)
        pressed_at = time.monotonic()
        highest = start.z
        # The server closes a stopwatch record 2 s after its first mark, and marks can be late by a resend.
        while time.monotonic() - pressed_at < 3.2:
            if time.monotonic() - pressed_at > 0.1:
                release(first, key)
            if running and time.monotonic() - pressed_at > RUN_ON_SECONDS:
                release(first, "W")
            highest = max(highest, on_server.get_actor_location().z)
            yield

        records = stopwatch_records(movement)[records_before:]
        # In a standing series nothing else moves the character, so a correction outside the window is the dash's late
        # echo. In a running series it can also come from plain running. Either way it is counted apart, not hidden.
        window = dash_window(records[-1]) if records and movement == "RootMotion" else (0.0, 0.0)
        seen = corrections()[corrections_before:]
        in_window = [correction for correction in seen if window[0] <= correction["moved"] <= window[1]]
        rows.append(dict(
            press=index + 1,
            server_distance=distance_2d(start, on_server.get_actor_location()),
            server_rise=highest - start.z,
            # Off the lane the character meets walls and the edge of the map, and the row measures them instead of the network.
            end=on_server.get_actor_location(),
            on_lane=abs(on_server.get_actor_location().z - start.z) < 5.0 and abs(on_server.get_actor_location().y - LANE_START[1]) < 60.0,
            end_error=distance_2d(mine.get_actor_location(), on_server.get_actor_location()),
            corrections=len(seen),
            in_window=len(in_window),
            moved_in_window=len([correction for correction in in_window if correction["jump"] > MOVED_CM]),
            largest_jump=max((correction["jump"] for correction in seen), default=0.0),
            largest_error=max((correction["error"] for correction in seen), default=0.0),
            # How much longer a jump was than the disagreement it made up for: what the replay added by itself.
            replay_excess=max((correction["jump"] - correction["error"] for correction in seen), default=0.0),
            started=bool(records),
            timed=movement != "RootMotion" or window[0] > 0.0,
            # The server logs a line when moves around the start were lost and it had to cut its step there or catch up.
            step_cut=len(measurement_lines("Activation")) > step_cuts_before,
            owner=stopwatch_mark(records[-1], "owner") if records else None,
            server=stopwatch_mark(records[-1], "server") if records else None,
            observer=stopwatch_mark(records[-1], "observer") if records else None))
    report.check("%s series: after every press owner and server agree again" % name,
                 all(row["end_error"] < 5.0 for row in rows), "largest difference %.1f cm" % max(row["end_error"] for row in rows))
    # Without the key press in the record the window is unknown and the row would count no corrections in it.
    report.check("%s series: the stopwatch timed every press" % name, all(row["timed"] for row in rows))
    report.check("%s series: the character never left the lane" % name, all(row["on_lane"] for row in rows),
                 "off it ended presses: %s" % ["%d at (%.0f, %.0f, %.0f)" % (row["press"], row["end"].x, row["end"].y, row["end"].z)
                                              for row in rows if not row["on_lane"]])
    return rows


def describe(values, unit):
    if not values:
        return "no data"
    return "median %.0f, least %.0f, most %.0f %s" % (statistics.median(values), min(values), max(values), unit)


def report_series(report, name, rows):
    count = len(rows)
    started = [row for row in rows if row["started"]]
    moved = [row for row in rows if row["server"] is not None]
    report.info("%s series: %d presses, %d started on the pressing client, %d moved by the server (%d%%)"
                % (name, count, len(started), len(moved), round(100.0 * len(moved) / count)))
    report.info("%s series: presses where moves around the start were lost for good and the server cut its step or caught up: %d"
                % (name, len([row for row in rows if row["step_cut"]])))
    report.info("%s series: server start after the key press: %s" % (name, describe([row["server"] for row in moved], "ms")))
    report.info("%s series: other client start after the key press: %s"
                % (name, describe([row["observer"] for row in rows if row["observer"] is not None], "ms")))
    report.info("%s series: distance covered on the server: %s" % (name, describe([row["server_distance"] for row in rows], "cm")))
    report.info("%s series: height gained on the server: %s" % (name, describe([row["server_rise"] for row in rows], "cm")))
    report.info("%s series: position corrections per press: %s; presses followed by a jump of position over 50 cm: %d; largest %.0f cm"
                % (name, describe([row["corrections"] for row in rows], ""), len([row for row in rows if row["largest_jump"] > 50.0]),
                   max(row["largest_jump"] for row in rows)))

    report.info("%s series: corrections inside the dash window: %d, in %d presses; of them %d moved the character, in %d presses"
                % (name, sum(row["in_window"] for row in rows), len([row for row in rows if row["in_window"]]),
                   sum(row["moved_in_window"] for row in rows), len([row for row in rows if row["moved_in_window"]])))
    report.info("%s series: corrections outside the dash window: %d; the largest jump beyond the server's disagreement: %.0f cm"
                % (name,
                   sum(row["corrections"] - row["in_window"] for row in rows), max(row["replay_excess"] for row in rows)))

    os.makedirs(SCREENSHOT_FOLDER, exist_ok=True)
    path = os.path.join(SCREENSHOT_FOLDER, "series_%s_%s.csv" % (name, MODE))
    columns = ["press", "started", "step_cut", "owner", "server", "observer", "server_distance", "server_rise", "corrections", "in_window",
               "moved_in_window", "largest_jump", "largest_error", "replay_excess", "end_error"]
    with open(path, "w", encoding="utf-8") as table:
        table.write(",".join(columns) + "\n")
        for row in rows:
            table.write(",".join("" if row[column] is None else str(round(row[column], 1) if isinstance(row[column], float) else row[column])
                                 for column in columns) + "\n")
    report.info("%s series: every press is in %s" % (name, path.replace("\\", "/")))


def series_with_loss(report, key, movement, label):
    """The series on a clean network and then with lag and evenly spread loss."""
    yield from start_play(report)
    first = client_worlds()[0]

    rows = yield from movement_series(report, "clean %s" % label, CLEAN_SERIES_DASHES, key, movement)
    report_series(report, "clean_%s" % label, rows)

    set_bad_network(first, BAD_LAG_MILLISECONDS, BAD_LOSS_PERCENT)
    yield from wait_seconds(4.0)
    report.info("first client: %d ms of lag each way, %d%% loss each way, measured ping %.0f ms"
                % (BAD_LAG_MILLISECONDS, BAD_LOSS_PERCENT, ping_milliseconds(first)))
    rows = yield from movement_series(report, "bad %s" % label, BAD_SERIES_DASHES, key, movement)
    report_series(report, "bad_%s" % label, rows)


def scenario_series(report):
    yield from series_with_loss(report, "Q", "RootMotion", "dash")


def scenario_jumps(report):
    yield from series_with_loss(report, "SpaceBar", "LeftGround", "jump")


# Loss in bursts: a starting point for the numbers, 50 ms without packets out of every 500 ms (10% of the time).
BURST_MILLISECONDS = 50
BURST_PERIOD_SECONDS = 0.5


def series_with_bursts(report, key, movement, label, running=False):
    """The series with lag and with packet loss in bursts instead of loss spread evenly."""
    yield from start_play(report)
    first = client_worlds()[0]
    set_bad_network(first, BAD_LAG_MILLISECONDS, 0)
    start_loss_bursts(first, BURST_MILLISECONDS, BURST_PERIOD_SECONDS)
    yield from wait_seconds(4.0)
    bursts = log_lines_after("simulating packet loss burst")
    report.check("the burst command reaches the client's net driver", len(bursts) >= 4, "bursts so far: %d" % len(bursts))
    report.info("first client: %d ms of lag each way, no packets for %d ms out of every %.0f ms, measured ping %.0f ms"
                % (BAD_LAG_MILLISECONDS, BURST_MILLISECONDS, BURST_PERIOD_SECONDS * 1000.0, ping_milliseconds(first)))

    rows = yield from movement_series(report, "bursts %s" % label, BAD_SERIES_DASHES, key, movement, running)
    report_series(report, "bursts_%s" % label, rows)


def scenario_bursts(report):
    yield from series_with_bursts(report, "Q", "RootMotion", "dash")


def scenario_run_bursts(report):
    yield from series_with_bursts(report, "Q", "RootMotion", "running_dash", running=True)


def scenario_jump_bursts(report):
    yield from series_with_bursts(report, "SpaceBar", "LeftGround", "jump")


# ----------------------------------------------------------------------------------------------------------------------
# Refusal: the server rejects the activation the client has already predicted (the engine's own test switch)
# ----------------------------------------------------------------------------------------------------------------------

REFUSED_DASHES = 5

# A refusal on a clean network comes within about two frames, so the client gets no further than this is meant to notice.
REFUSED_DASH_LEAST_DISTANCE = 8.0


def refused_dash(report):
    """One dash the server refuses. Returns how far the client's character got (cm) and when it was back (ms after the press)."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0 and not has_tag(mine, "Cooldown.Dash"),
                          20.0, "stamina to refill and the cooldown to end")
    # The server will answer the next activation request from any client with "failed".
    unreal.SystemLibrary.execute_console_command(server_world(), "AbilitySystem.DenyClientActivations 1")

    start = mine.get_actor_location()
    server_start = on_server.get_actor_location()
    yield from face_lane(first)
    pressed_at = time.monotonic()
    press(first, "Q")
    farthest = 0.0
    back_after = None
    trace = []
    while time.monotonic() - pressed_at < 3.0:
        if time.monotonic() - pressed_at > 0.1:
            release(first, "Q")
        away = distance_2d(mine.get_actor_location(), start)
        farthest = max(farthest, away)
        # "Back" is the last return to the place the server never let the character leave.
        if away > 5.0:
            back_after = None
        elif farthest > REFUSED_DASH_LEAST_DISTANCE and back_after is None:
            back_after = (time.monotonic() - pressed_at) * 1000.0
        trace.append("%.0f:%.0f" % ((time.monotonic() - pressed_at) * 1000.0, away))
        yield

    return dict(farthest=farthest, back_after=back_after, trace=trace,
                server_moved=distance_2d(server_start, on_server.get_actor_location()),
                left_behind=has_tag(mine, "Cooldown.Dash") or has_tag(on_server, "Cooldown.Dash") or attribute_value(mine, "Stamina") < 99.0)


def refused_series(report, name, count):
    rows = []
    for _ in range(count):
        rows.append((yield from refused_dash(report)))
    report.check("%s refusal: the server never moves the character" % name, all(row["server_moved"] < 5.0 for row in rows))
    report.check("%s refusal: the client always starts the dash and always comes back" % name,
                 all(row["farthest"] > REFUSED_DASH_LEAST_DISTANCE and row["back_after"] is not None for row in rows),
                 "farthest: %s" % [round(row["farthest"]) for row in rows])
    # One dash frame by frame, "milliseconds after the press : centimetres from the start", until it is back for good.
    first_row = rows[0]
    last_frame = next((index for index, point in enumerate(first_row["trace"])
                       if first_row["back_after"] is not None and float(point.split(":")[0]) > first_row["back_after"]), len(first_row["trace"]))
    report.info("%s refusal: first dash frame by frame (ms:cm): %s" % (name, " ".join(first_row["trace"][:last_frame + 1])))
    report.check("%s refusal: no cost and no cooldown are left on either side" % name, not any(row["left_behind"] for row in rows))
    report.info("%s refusal: the client got %s before the refusal arrived"
                % (name, describe([row["farthest"] for row in rows], "cm")))
    report.info("%s refusal: the client was back where the server holds it %s after the key press"
                % (name, describe([row["back_after"] for row in rows if row["back_after"] is not None], "ms")))


def scenario_refusal(report):
    yield from start_play(report)
    first = client_worlds()[0]
    yield from refused_series(report, "clean", REFUSED_DASHES)

    # Lag only: with loss on top, a refusal could not be told apart from a lost activation.
    set_bad_network(first, BAD_LAG_MILLISECONDS, 0)
    yield from wait_seconds(4.0)
    report.info("first client: %d ms of lag each way, measured ping %.0f ms" % (BAD_LAG_MILLISECONDS, ping_milliseconds(first)))
    yield from refused_series(report, "lagging", REFUSED_DASHES)


# ----------------------------------------------------------------------------------------------------------------------
# Replay: the server corrects every move although nothing is wrong (the engine's own test switch). The client then
# replays the whole dash again and again and must end every replay exactly where it already stood.
# ----------------------------------------------------------------------------------------------------------------------

REPLAYED_DASHES = 20


def scenario_replay(report):
    yield from start_play(report)
    first = client_worlds()[0]
    # Lag only: it keeps many unanswered moves to replay, and without loss there are no real errors.
    set_bad_network(first, BAD_LAG_MILLISECONDS, 0)
    yield from wait_seconds(4.0)
    unreal.SystemLibrary.execute_console_command(server_world(), "p.NetForceClientAdjustmentPercent 1")
    rows = yield from movement_series(report, "replay dash", REPLAYED_DASHES, "Q", "RootMotion", running=True)
    unreal.SystemLibrary.execute_console_command(server_world(), "p.NetForceClientAdjustmentPercent 0")
    report_series(report, "replay_dash", rows)
    report.check("replay: corrections did arrive during every dash", all(row["in_window"] > 5 for row in rows))
    report.check("replay: a correction without an error does not move the character", all(row["largest_jump"] < 5.0 for row in rows),
                 "largest jumps: %s cm" % [round(row["largest_jump"]) for row in rows])


# ----------------------------------------------------------------------------------------------------------------------
# Outage: the connection is lost at the key press and comes back during the dash or after it. The server then makes up for
# a limited part of the way at once and goes on together with the client ("after" mode).
# ----------------------------------------------------------------------------------------------------------------------

DASHES_PER_OUTAGE = 4

# The first packet after an outage repeats the last eight moves, about this much time at 100 frames per second.
REPEATED_SECONDS = 0.08

# (how long nothing gets through, how much of the way the server may make up for), seconds. 1.0 is the character's default
# and covers a whole dash; 0.5 shows what a tighter limit costs the player.
OUTAGES = [(0.3, 1.0), (0.7, 1.0), (1.3, 1.0), (0.7, 0.5), (1.3, 0.5)]


def outage_dash(outage):
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0 and not has_tag(mine, "Cooldown.Dash"),
                          25.0, "stamina to refill and the cooldown to end")
    corrections_before = len(corrections())
    lines_before = len(measurement_lines("Activation"))
    yield from let_frames_settle()
    yield from face_lane(first)
    unreal.SystemLibrary.execute_console_command(first, "net pktlossburst=%d" % (outage * 1000.0))
    start = on_server.get_actor_location().x
    press(first, "Q")
    pressed_at = time.monotonic()
    steps = []
    trace = []
    last = mine.get_actor_location().x
    while time.monotonic() - pressed_at < outage + 2.5:
        if time.monotonic() - pressed_at > 0.1:
            release(first, "Q")
        yield
        now = mine.get_actor_location().x
        # A frame of the dash is about 15 cm; anything that far back or that much longer is a step the player sees.
        if now - last < -5.0 or now - last > 60.0:
            steps.append(round(now - last))
        last = now
        if len(trace) <= (time.monotonic() - pressed_at) / 0.1:
            trace.append("%.0f/%.0f" % (now - start, on_server.get_actor_location().x - start))
    seen = [correction for correction in corrections()[corrections_before:] if correction["jump"] > MOVED_CM]
    return dict(way=on_server.get_actor_location().x - start, end_error=distance_2d(mine.get_actor_location(), on_server.get_actor_location()),
                moving=len(seen), largest=max((correction["jump"] for correction in seen), default=0.0), steps=steps, trace=trace,
                lines=measurement_lines("Activation")[lines_before:])


def two_dashes_in_one_outage(report):
    """The second press replaces a request the server has not heard of; the client must not go on paying for the first."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0 and not has_tag(mine, "Cooldown.Dash"),
                          25.0, "stamina to refill and the cooldown to end")
    unreal.SystemLibrary.execute_console_command(first, "net pktlossburst=2800")
    yield from hold(first, "Q", 0.1)
    yield from wait_until(lambda: not has_tag(mine, "Cooldown.Dash"), 5.0, "the client's cooldown to end")
    yield from hold(first, "Q", 0.1)
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0 and not has_tag(mine, "Cooldown.Dash"),
                          25.0, "stamina to refill and the cooldown to end")
    yield from wait_seconds(2.0)
    stamina = [attribute_value(character, "Stamina") for character in (mine, on_server)]
    report.check("outage with two dashes: the client pays for neither twice", stamina == [100.0, 100.0], "client, server: %s" % stamina)


def scenario_outage(report):
    if MODE != "after":
        raise ValueError("only the dash of the after mode catches up: RunPieTest.bat outage after")
    yield from start_play(report)
    set_bad_network(client_worlds()[0], BAD_LAG_MILLISECONDS, 0)
    yield from wait_seconds(4.0)
    for outage, limit in OUTAGES:
        name = "outage %.1f s, limit %.1f s" % (outage, limit)
        unreal.SystemLibrary.execute_console_command(server_world(), "netdemo.MaxAbilityCatchUpTime %.2f" % limit)
        rows = []
        for _ in range(DASHES_PER_OUTAGE):
            rows.append((yield from outage_dash(outage)))
        # The way that is lost lies between the limit and the moment from which the server has the client's moves again.
        server_hears_again = min(outage - REPEATED_SECONDS, DASH_SECONDS)
        expected = DASH_DISTANCE * (1.0 - max(0.0, server_hears_again - limit) / DASH_SECONDS)
        for row in rows:
            report.info("%s: way on the server %.0f cm, corrections that moved the character %d, largest %.0f cm, steps %s; %s"
                        % (name, row["way"], row["moving"], row["largest"], row["steps"], " | ".join(row["lines"])))
        report.info("%s: first dash, client/server cm every 0.1 s: %s" % (name, " ".join(rows[0]["trace"])))
        report.check("%s: at most one correction moves the character" % name, all(row["moving"] <= 1 for row in rows))
        report.check("%s: the player sees at most one step" % name, all(len(row["steps"]) <= 1 for row in rows))
        report.check("%s: owner and server agree afterwards" % name, all(row["end_error"] < 5.0 for row in rows))
        report.check("%s: the way that counts is right" % name, all(abs(row["way"] - expected) < 60.0 for row in rows),
                     "expected about %.0f cm" % expected)
    unreal.SystemLibrary.execute_console_command(server_world(), "netdemo.MaxAbilityCatchUpTime -1")
    yield from two_dashes_in_one_outage(report)


SCENARIOS = {
    "all": scenario_all,
    "badnet": scenario_bad_network,
    "series": scenario_series,
    "bursts": scenario_bursts,
    "runbursts": scenario_run_bursts,
    "outage": scenario_outage,
    "replay": scenario_replay,
    "refusal": scenario_refusal,
    "jumps": scenario_jumps,
    "jumpbursts": scenario_jump_bursts,
}


def main():
    """Anything wrong before the first frame must also close the editor, or the .bat would wait for it forever."""
    try:
        name = sys.argv[1] if len(sys.argv) > 1 else "all"
        if name not in SCENARIOS or sys.argv[2:] not in ([], ["after"]):
            raise ValueError("unknown arguments %s; see RunPieTest.bat" % sys.argv[1:])
        run(SCENARIOS[name])
    except Exception:
        unreal.log_error(PREFIX + "RESULT FAIL  could not start: " + traceback.format_exc())
        unreal.SystemLibrary.quit_editor()


main()
