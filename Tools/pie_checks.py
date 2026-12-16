"""The scenarios that check the game: every ability on a clean network, and the same abilities with lag and packet loss.
"""
import time

from pie_driver import (
    BAD_LAG_MILLISECONDS, BAD_LOSS_PERCENT, DASH_DISTANCE, DASH_LONGEST_DISTANCE, DASH_SECONDS, LANE_START, LANE_YAW,
    SAME_PLACE_CM, attribute_value, characters, check_agreement, check_positions_agree, client_worlds,
    copies_of_second_character, corrections, distance_2d, face_lane, face_to_face, has_respawned, has_tag, hold,
    lane_setup, let_frames_settle, local_character, make_network_bad, measure_frame_rate, place, press, release,
    same_character_in, screenshot, server_world, settle, start_play, stopwatch_mark, stopwatch_records,
    wait_for_stamina, wait_seconds, wait_until)


# ----------------------------------------------------------------------------------------------------------------------
# Every ability on a clean network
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
    yield from wait_for_stamina(on_server)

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
    report.check("dash: pressing again during the cooldown does nothing", moved < SAME_PLACE_CM, "moved %.0f cm" % moved)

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
    yield from wait_for_stamina(on_server)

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
    yield from wait_for_stamina(on_server)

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

    yield from wait_for_stamina(attacker_on_server)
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
    report.check("death: the dead character does not move", moved < SAME_PLACE_CM, "moved %.0f cm" % moved)
    yield from screenshot(first, "death")

    yield from wait_until(lambda: has_respawned(second, victim), 8.0, "the dead player to get a new character")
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
    report.check("respawn: owner and server agree on its position", error < SAME_PLACE_CM, "difference %.1f cm" % error)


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
    report.check("slow shot: the target's owner and the server agree on its position", error < SAME_PLACE_CM, "difference %.1f cm" % error)


def check_stun_strike(report):
    """E: a short-range hit after which the target can neither move nor use abilities for a while."""
    first, second = client_worlds()
    yield from face_to_face(200.0)
    victim, victim_on_server, victim_on_first = copies_of_second_character()
    yield from wait_for_stamina(victim_on_server)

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
    report.check("stun: the target can neither walk nor dash", moved < SAME_PLACE_CM, "moved %.0f cm" % moved)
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


def bad_network_dashes(report, count):
    first = client_worlds()[0]
    distances = []
    jumps = []
    for index in range(count):
        mine, on_server, on_second = yield from lane_setup()
        yield from wait_for_stamina(on_server)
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
    yield from wait_for_stamina(on_server)
    press(first, "LeftShift")
    press(first, "W")
    yield from wait_until(lambda: has_tag(on_server, "State.Exhausted"), 10.0, "the server to declare exhaustion")
    yield from wait_until(lambda: not has_tag(on_server, "State.Exhausted"), 5.0, "exhaustion to end")
    yield from wait_seconds(1.0)
    release(first, "W")
    release(first, "LeftShift")
    yield from check_agreement(report, "sprint through exhaustion", first)
    report.check("sprint: no sprinting tag left behind", not has_tag(on_server, "State.Sprinting"))
    yield from wait_for_stamina(on_server)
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

    yield from wait_until(lambda: has_respawned(first, old_character), 10.0, "the lagging client to get a new character")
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
    yield from make_network_bad(report, first, BAD_LOSS_PERCENT)

    yield from bad_network_dashes(report, 8)
    yield from bad_network_sprint(report)
    yield from bad_network_attacks(report)
    yield from bad_network_debuffs(report)
    yield from bad_network_death(report)
