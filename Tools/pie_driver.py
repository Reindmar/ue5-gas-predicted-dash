"""What every scenario of pie_test.py needs: a report, waiting, finding characters on every machine, pressing keys, reading the
game's log, making the network bad, and running a scenario one step per editor frame.
"""
import math
import os
import re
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


def measure_frame_rate(seconds):
    frames = 0
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        frames += 1
        yield
    return frames / seconds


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


def wait_for_stamina(on_server):
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")


def wait_until_dash_is_ready(mine, on_server):
    """The client keeps its cooldown longer than the server on a bad network; a press made too early would not start."""
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0 and not has_tag(mine, "Cooldown.Dash"),
                          25.0, "stamina to refill and the cooldown to end")


def distance_2d(a, b):
    return math.hypot(a.x - b.x, a.y - b.y)


# ----------------------------------------------------------------------------------------------------------------------
# The game's log
# ----------------------------------------------------------------------------------------------------------------------

def log_file_path():
    """The log this editor writes: the one named on the command line, or the project's default."""
    match = re.search(r'-abslog=(?:"([^"]+)"|(\S+))', unreal.SystemLibrary.get_command_line(), re.IGNORECASE)
    if match:
        return match.group(1) or match.group(2)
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


def corrections():
    """All position corrections the game has logged so far: the jump on screen and the server's disagreement it made up
    for (both cm), and the moment the client had made the corrected move (the PC's clock, seconds)."""
    found = [re.search(r"jump=([0-9.]+) cm error=([0-9.]+) cm moved=([0-9.]+)", line) for line in measurement_lines("Correction")]
    return [dict(jump=float(match.group(1)), error=float(match.group(2)), moved=float(match.group(3))) for match in found]


def dash_window(record):
    """The moves made between these two moments belong to the dash of this stopwatch record."""
    pressed = float(re.search(r"pressed=([0-9.]+)", record).group(1))
    return pressed, pressed + DASH_SECONDS + DASH_WINDOW_TAIL_SECONDS


# ----------------------------------------------------------------------------------------------------------------------
# The dash's numbers and the tolerances
# ----------------------------------------------------------------------------------------------------------------------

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


# Two positions closer than this are the same place: the engine itself tolerates 1.7 cm between client and server.
SAME_PLACE_CM = 5.0

# ----------------------------------------------------------------------------------------------------------------------
# The network: waiting for agreement, lag and loss
# ----------------------------------------------------------------------------------------------------------------------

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


# The bad network of every scenario: the lag always, the loss either at random or in bursts. Both lose about 10% of packets.
BAD_LAG_MILLISECONDS = 150
BAD_LOSS_PERCENT = 10
BURST_MILLISECONDS = 50
BURST_PERIOD_SECONDS = 0.5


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


def make_network_bad(report, client_world, loss_percent=0, bursts=False):
    """Turns the emulation on for this client and waits until the ping shows it. The lag is the same in every scenario."""
    set_bad_network(client_world, BAD_LAG_MILLISECONDS, loss_percent)
    loss = "%d%% loss each way" % loss_percent
    if bursts:
        start_loss_bursts(client_world, BURST_MILLISECONDS, BURST_PERIOD_SECONDS)
        loss = "no packets for %d ms out of every %.0f ms" % (BURST_MILLISECONDS, BURST_PERIOD_SECONDS * 1000.0)
    yield from wait_seconds(4.0)
    ping = ping_milliseconds(client_world)
    report.info("first client: %d ms of lag each way, %s, measured ping %.0f ms" % (BAD_LAG_MILLISECONDS, loss, ping))
    report.check("the emulation is on", ping > 1.5 * BAD_LAG_MILLISECONDS, "ping %.0f ms" % ping)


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
# The lane and the characters on it
# ----------------------------------------------------------------------------------------------------------------------

# Movement checks run along an empty lane of the map: they start here and head along +X.
LANE_START = (-3000.0, 2500.0)
LANE_YAW = 0.0


def lane_setup(player=0):
    """Puts a client's character at the start of the lane and returns its copies: owner, server, other client."""
    client, other_client = client_worlds()[player], client_worlds()[1 - player]
    yield from place(client, LANE_START[0], LANE_START[1], LANE_YAW)
    mine = local_character(client)
    return mine, same_character_in(server_world(), mine), same_character_in(other_client, mine)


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
    report.check("%s: owner and server agree on the final position" % name, owner_error < SAME_PLACE_CM, "difference %.1f cm" % owner_error)
    report.check("%s: the other client sees the same final position" % name, other_error < SAME_PLACE_CM, "difference %.1f cm" % other_error)


def copies_of_second_character():
    """The second client's character as its owner, the server and the first client have it."""
    first, second = client_worlds()
    victim = local_character(second)
    return victim, same_character_in(server_world(), victim), same_character_in(first, victim)


def has_respawned(client_world, old_character):
    character = local_character(client_world)
    return character is not None and character != old_character and player_id(character) is not None \
        and attribute_value(character, "Health") == 100.0


def face_to_face(distance):
    """Stands the first client's character at the lane start and the second client's character in front of it."""
    first, second = client_worlds()
    yield from place(second, LANE_START[0] + distance, LANE_START[1], LANE_YAW + 180.0)
    yield from place(first, LANE_START[0], LANE_START[1], LANE_YAW)


def check_agreement(report, name, client_world):
    """Owner, server and the other client must hold the client's character in the same place, once things have settled."""
    yield from settle()
    mine = local_character(client_world)
    other_world = [world for world in client_worlds() if world != client_world][0]
    check_positions_agree(report, name, mine, same_character_in(server_world(), mine), same_character_in(other_world, mine))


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
