"""Plays the game without a person: starts Play In Editor with a dedicated server and two clients, presses keys in the
client windows and checks what happened on the server and on both clients.

Run Tools/RunPieTest.bat with the editor closed. It starts the editor with this script, waits for it to close itself,
prints the result lines and returns a non-zero exit code unless the run passed.

Every check writes one log line that starts with "NetDemoTest:"; the last one is the overall result.

A scenario is a Python generator: each "yield" hands control back to the editor until its next frame, so a scenario
reads top to bottom although it lasts many frames.
"""
import math
import os
import time
import traceback

import unreal

PREFIX = "NetDemoTest: "
ATTRIBUTE_SET = "/Script/OnlineThirdPerson.NetDemoAttributeSet"
SCREENSHOT_FOLDER = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()), "PieTest")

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


def place(client_world, x, y, yaw):
    """Moves the client's character on the server (the client is then corrected) and turns its camera."""
    on_server = same_character_in(server_world(), local_character(client_world))
    on_server.set_actor_location(unreal.Vector(x, y, on_server.get_actor_location().z), False, True)
    controller = unreal.GameplayStatics.get_player_controller(client_world, 0)
    controller.set_control_rotation(unreal.Rotator(pitch=0.0, yaw=yaw, roll=0.0))
    yield from wait_seconds(0.5)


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
    report.info("play started: server and %d clients" % len(client_worlds()))


def run(scenario):
    """Advances the scenario one step per editor frame, then stops Play, prints the result and closes the editor."""
    report = Report()

    def session():
        try:
            yield from scenario(report)
        except Exception:
            report.check("scenario ran to the end", False, traceback.format_exc())
        if level_editor.is_in_play_in_editor():
            level_editor.editor_request_end_play()
            yield from wait_until(lambda: not level_editor.is_in_play_in_editor(), 30.0, "Play to stop")
        report.finish()
        unreal.SystemLibrary.quit_editor()

    steps = session()
    handle = None

    def tick(delta_seconds):
        try:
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
    yield from wait_seconds(1.0)


def check_dash(report):
    """Q with no movement input: a dash straight ahead that costs stamina and starts a cooldown."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until(lambda: attribute_value(on_server, "Stamina") >= 99.0, 15.0, "stamina to refill")

    start = on_server.get_actor_location()
    yield from hold(first, "Q", 0.1)
    report.check("dash: the owner shows the cooldown at once", has_tag(mine, "Cooldown.Dash"))
    owner_stamina = attribute_value(mine, "Stamina")
    report.check("dash: the owner shows the stamina cost at once", owner_stamina < 80.0, "stamina %.1f" % owner_stamina)

    yield from wait_seconds(0.9)
    dashed = distance_2d(start, on_server.get_actor_location())
    report.check("dash: the server moved the character the dash distance", 590.0 < dashed < 720.0, "moved %.0f cm" % dashed)
    check_positions_agree(report, "dash", mine, on_server, on_second)
    server_stamina = attribute_value(on_server, "Stamina")
    report.check("dash: the server took the stamina", 75.0 <= server_stamina < 95.0, "stamina %.1f" % server_stamina)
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

    # The direction is chosen on the client and sent with the activation: steering right must dash to the right.
    press(first, "D")
    yield from wait_seconds(0.3)
    start = on_server.get_actor_location()
    yield from hold(first, "Q", 0.1)
    release(first, "D")
    yield from wait_seconds(0.9)
    end = on_server.get_actor_location()
    report.check("dash: steering right sends the server to the right", end.y - start.y > 550.0 and abs(end.x - start.x) < 60.0,
                 "moved %.0f cm right, %.0f cm forward" % (end.y - start.y, end.x - start.x))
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
    report.check("exhaustion: pressing sprint again does not get around it", has_tag(on_server, "State.Exhausted")
                 and not has_tag(on_server, "State.Sprinting"))

    yield from wait_until(lambda: not has_tag(on_server, "State.Exhausted"), 4.0, "exhaustion to end")
    yield from wait_seconds(0.5)
    report.check("exhaustion: sprint resumes by itself when it ends", has_tag(on_server, "State.Sprinting"))
    release(first, "W")
    release(first, "LeftShift")
    yield from wait_seconds(1.0)
    check_positions_agree(report, "exhaustion", mine, on_server, on_second)


def scenario_all(report):
    yield from start_play(report)
    frame_rate = yield from measure_frame_rate(2.0)
    report.info("frame rate with a server and two clients: %.0f frames per second" % frame_rate)

    check_connection_and_attributes(report)
    yield from check_walking(report)
    yield from check_jump(report)
    yield from check_dash(report)
    yield from check_sprint(report)
    yield from check_exhaustion(report)
    # Only the client that plays inside the editor's own viewport can be captured this way.
    yield from screenshot(client_worlds()[0], "client_0")


run(scenario_all)
