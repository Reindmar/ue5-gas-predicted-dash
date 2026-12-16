"""The scenarios that measure the dash: series with packet loss, a refusal by the server, replays after corrections, and a
connection lost at the key press. The tables in README.md come from here.
"""
import ctypes
import ctypes.wintypes
import json
import os
import random
import re
import shutil
import statistics
import subprocess
import time

import unreal

from pie_driver import (
    BAD_LOSS_PERCENT, BURST_PERIOD_SECONDS, DASH_DISTANCE, DASH_SECONDS, LANE_START, MODE, MOVED_CM, SAME_PLACE_CM,
    SCREENSHOT_FOLDER, attribute_value, client_worlds, corrections, dash_window, distance_2d, face_lane, has_tag,
    hold, lane_setup, let_frames_settle, local_character, log_lines_after, make_network_bad, measurement_lines, press,
    release, same_character_in, server_world, start_play, stopwatch_mark, stopwatch_records, wait_seconds, wait_until,
    wait_until_dash_is_ready)


# ----------------------------------------------------------------------------------------------------------------------
# Series: many dashes in a row, measured by the game's own stopwatch and correction counter and summed up in a table
# ----------------------------------------------------------------------------------------------------------------------

CLEAN_SERIES_DASHES = 10
BAD_SERIES_DASHES = 50


# In a running series W is held from before the press until the dash is over and the character runs on.
RUN_ON_SECONDS = DASH_SECONDS + 0.5


# What a series can measure: the key to press and the name the stopwatch gives to the movement it causes.
DASH = ("Q", "RootMotion")
JUMP = ("SpaceBar", "LeftGround")


def press_and_watch(key, running):
    """Presses the key on the first client and lets everything it causes happen. Returns the greatest height on the server."""
    first = client_worlds()[0]
    on_server = same_character_in(server_world(), local_character(first))
    if running:
        press(first, "W")
        yield from wait_seconds(0.3)
    else:
        yield from face_lane(first)
    press(first, key)
    pressed_at = time.monotonic()
    highest = on_server.get_actor_location().z
    # The server closes a stopwatch record 2 s after its first mark, and marks can be late by a resend.
    while time.monotonic() - pressed_at < 3.2:
        if time.monotonic() - pressed_at > 0.1:
            release(first, key)
        if running and time.monotonic() - pressed_at > RUN_ON_SECONDS:
            release(first, "W")
        highest = max(highest, on_server.get_actor_location().z)
        yield
    return highest


def measure_press(index, what, running, pause):
    """One press and everything the game logged about it, as a row of the table."""
    key, movement = what
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until_dash_is_ready(mine, on_server)
    start = on_server.get_actor_location()
    corrections_before = len(corrections())
    records_before = len(stopwatch_records(movement))
    step_cuts_before = len(measurement_lines("Activation"))
    yield from let_frames_settle()
    yield from wait_seconds(pause)
    highest = yield from press_and_watch(key, running)

    end = on_server.get_actor_location()
    records = stopwatch_records(movement)[records_before:]
    marks = {machine: stopwatch_mark(records[-1], machine) if records else None for machine in ("owner", "server", "observer")}

    # In a standing series nothing else moves the character, so a correction outside the window is the dash's late
    # echo. In a running series it can also come from plain running. Either way it is counted apart, not hidden.
    window = dash_window(records[-1]) if records and what == DASH else (0.0, 0.0)
    seen = corrections()[corrections_before:]
    in_window = [correction for correction in seen if window[0] <= correction["moved"] <= window[1]]
    return dict(
        press=index + 1,
        started=bool(records),
        timed=what != DASH or window[0] > 0.0,
        # The server logs a line when moves around the start were lost and it had to cut its step there or catch up.
        step_cut=len(measurement_lines("Activation")) > step_cuts_before,
        owner=marks["owner"],
        server=marks["server"],
        observer=marks["observer"],
        end=end,
        # Off the lane the character meets walls and the edge of the map, and the row measures them instead of the network.
        on_lane=abs(end.z - start.z) < SAME_PLACE_CM and abs(end.y - LANE_START[1]) < 60.0,
        end_error=distance_2d(mine.get_actor_location(), end),
        server_distance=distance_2d(start, end),
        server_rise=highest - start.z,
        corrections=len(seen),
        in_window=len(in_window),
        moved_in_window=len([correction for correction in in_window if correction["jump"] > MOVED_CM]),
        largest_jump=max((correction["jump"] for correction in seen), default=0.0),
        largest_error=max((correction["error"] for correction in seen), default=0.0),
        # How much longer a jump was than the disagreement it made up for: what the replay added by itself.
        replay_excess=max((correction["jump"] - correction["error"] for correction in seen), default=0.0))


def movement_series(report, name, count, what, running=False):
    """Makes the first client dash or jump count times, standing still or while running. Returns one row per press."""
    # One round of this loop lasts almost a whole number of burst periods. Without a random pause the key presses would
    # keep the same distance from the bursts and miss the worst one, a burst right at the start of the dash.
    pauses = random.Random(1)
    rows = []
    for index in range(count):
        rows.append((yield from measure_press(index, what, running, pauses.uniform(0.0, BURST_PERIOD_SECONDS))))

    report.check("%s series: after every press owner and server agree again" % name,
                 all(row["end_error"] < SAME_PLACE_CM for row in rows),
                 "largest difference %.1f cm" % max(row["end_error"] for row in rows))
    # Without the key press in the record the window is unknown and the row would count no corrections in it.
    report.check("%s series: the stopwatch timed every press" % name, all(row["timed"] for row in rows))
    strays = ["%d at (%.0f, %.0f, %.0f)" % (row["press"], row["end"].x, row["end"].y, row["end"].z) for row in rows if not row["on_lane"]]
    report.check("%s series: the character never left the lane" % name, not strays, "off it ended presses: %s" % strays)
    return rows


def describe(values, unit):
    if not values:
        return "no data"
    return "median %.0f, least %.0f, most %.0f %s" % (statistics.median(values), min(values), max(values), unit)


def csv_cell(value):
    if value is None:
        return ""
    return str(round(value, 1)) if isinstance(value, float) else str(value)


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
            table.write(",".join(csv_cell(row[column]) for column in columns) + "\n")
    report.info("%s series: every press is in %s" % (name, path.replace("\\", "/")))


def series_with_loss(report, what, label):
    """The series on a clean network and then with lag and evenly spread loss."""
    yield from start_play(report)
    first = client_worlds()[0]

    rows = yield from movement_series(report, "clean %s" % label, CLEAN_SERIES_DASHES, what)
    report_series(report, "clean_%s" % label, rows)

    yield from make_network_bad(report, first, BAD_LOSS_PERCENT)
    rows = yield from movement_series(report, "bad %s" % label, BAD_SERIES_DASHES, what)
    report_series(report, "bad_%s" % label, rows)


def scenario_series(report):
    yield from series_with_loss(report, DASH, "dash")


def scenario_jumps(report):
    yield from series_with_loss(report, JUMP, "jump")


def series_with_bursts(report, what, label, running=False):
    """The series with lag and with packet loss in bursts instead of loss spread evenly."""
    yield from start_play(report)
    first = client_worlds()[0]
    yield from make_network_bad(report, first, bursts=True)
    bursts = log_lines_after("simulating packet loss burst")
    report.check("the burst command reaches the client's net driver", len(bursts) >= 4, "bursts so far: %d" % len(bursts))

    rows = yield from movement_series(report, "bursts %s" % label, BAD_SERIES_DASHES, what, running)
    report_series(report, "bursts_%s" % label, rows)


def scenario_bursts(report):
    yield from series_with_bursts(report, DASH, "dash")


def scenario_run_bursts(report):
    yield from series_with_bursts(report, DASH, "running_dash", running=True)


def scenario_jump_bursts(report):
    yield from series_with_bursts(report, JUMP, "jump")


# ----------------------------------------------------------------------------------------------------------------------
# Refusal: the server rejects the activation the client has already predicted (the engine's own test switch)
# ----------------------------------------------------------------------------------------------------------------------

REFUSED_DASHES = 5

# A refusal on a clean network comes within about two frames, so the client gets no further than this is meant to notice.
REFUSED_DASH_LEAST_DISTANCE = 8.0


def refused_dash():
    """One dash the server refuses. Returns how far the client's character got (cm) and when it was back (ms after the press)."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until_dash_is_ready(mine, on_server)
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
        rows.append((yield from refused_dash()))
    report.check("%s refusal: the server never moves the character" % name, all(row["server_moved"] < SAME_PLACE_CM for row in rows))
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
    yield from make_network_bad(report, first)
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
    yield from make_network_bad(report, first)
    unreal.SystemLibrary.execute_console_command(server_world(), "p.NetForceClientAdjustmentPercent 1")
    rows = yield from movement_series(report, "replay dash", REPLAYED_DASHES, DASH, running=True)
    unreal.SystemLibrary.execute_console_command(server_world(), "p.NetForceClientAdjustmentPercent 0")
    report_series(report, "replay_dash", rows)
    report.check("replay: corrections did arrive during every dash", all(row["in_window"] > 5 for row in rows))
    report.check("replay: a correction without an error does not move the character", all(row["largest_jump"] < SAME_PLACE_CM for row in rows),
                 "largest jumps: %s cm" % [round(row["largest_jump"]) for row in rows])


# ----------------------------------------------------------------------------------------------------------------------
# Outage: the connection is lost at the key press and comes back during the dash or after it. The server then makes up for
# a limited part of the way at once and goes on together with the client ("after" mode).
# ----------------------------------------------------------------------------------------------------------------------

DASHES_PER_OUTAGE = 4

# (how long nothing gets through, how much of the way the server may make up for), seconds. 1.0 is the character's default
# and covers a whole dash; 0.5 shows what a tighter limit costs the player.
OUTAGES = [(0.3, 1.0), (0.7, 1.0), (1.3, 1.0), (0.7, 0.5), (1.3, 0.5)]


def outage_dash(outage):
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until_dash_is_ready(mine, on_server)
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


def seconds_late(activation_lines):
    """How late the dash's request was by the server's own account, or None when the engine's step covered the delay."""
    match = re.search(r"came ([0-9]+) ms after the start", " ".join(activation_lines))
    return float(match.group(1)) / 1000.0 if match else None


def way_that_counts(late, limit):
    """The rule of catching up: of the time by which the request was late, the server makes up for no more than the limit."""
    return DASH_DISTANCE * (1.0 - max(0.0, min(late or 0.0, DASH_SECONDS) - limit) / DASH_SECONDS)


def two_dashes_in_one_outage(report):
    """The second press replaces a request the server has not heard of; the client must not go on paying for the first."""
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until_dash_is_ready(mine, on_server)
    unreal.SystemLibrary.execute_console_command(first, "net pktlossburst=2800")
    yield from hold(first, "Q", 0.1)
    yield from wait_until(lambda: not has_tag(mine, "Cooldown.Dash"), 5.0, "the client's cooldown to end")
    yield from hold(first, "Q", 0.1)
    yield from wait_until_dash_is_ready(mine, on_server)
    yield from wait_seconds(2.0)
    stamina = [attribute_value(character, "Stamina") for character in (mine, on_server)]
    report.check("outage with two dashes: the client pays for neither twice", stamina == [100.0, 100.0], "client, server: %s" % stamina)


def scenario_outage(report):
    if MODE != "after":
        raise ValueError("only the dash of the after mode catches up: RunPieTest.bat outage after")
    yield from start_play(report)
    yield from make_network_bad(report, client_worlds()[0])
    for outage, limit in OUTAGES:
        name = "outage %.1f s, limit %.1f s" % (outage, limit)
        unreal.SystemLibrary.execute_console_command(server_world(), "netdemo.MaxAbilityCatchUpTime %.2f" % limit)
        rows = []
        for _ in range(DASHES_PER_OUTAGE):
            rows.append((yield from outage_dash(outage)))
        for row in rows:
            report.info("%s: way on the server %.0f cm, corrections that moved the character %d, largest %.0f cm, steps %s; %s"
                        % (name, row["way"], row["moving"], row["largest"], row["steps"], " | ".join(row["lines"])))
        report.info("%s: first dash, client/server cm every 0.1 s: %s" % (name, " ".join(rows[0]["trace"])))
        report.check("%s: at most one correction moves the character" % name, all(row["moving"] <= 1 for row in rows))
        report.check("%s: the player sees at most one step" % name, all(len(row["steps"]) <= 1 for row in rows))
        report.check("%s: owner and server agree afterwards" % name, all(row["end_error"] < SAME_PLACE_CM for row in rows))
        late = [seconds_late(row["lines"]) for row in rows]
        # The repeated moves bring the request back to before the end of the outage.
        report.check("%s: the repeated moves shorten the delay" % name,
                     all(value is None or outage - 0.3 < value < outage for value in late), "late by %s s" % late)
        report.check("%s: the way that counts is right" % name,
                     all(abs(row["way"] - way_that_counts(value, limit)) < 40.0 for row, value in zip(rows, late)),
                     "expected %s cm and a short slide" % [round(way_that_counts(value, limit)) for value in late])
    unreal.SystemLibrary.execute_console_command(server_world(), "netdemo.MaxAbilityCatchUpTime -1")
    yield from two_dashes_in_one_outage(report)


# ----------------------------------------------------------------------------------------------------------------------
# Outage on the run: the connection is lost while the character runs, and the dash is pressed a moment later. The server
# has moved the silent client's character by itself meanwhile, so part of that time is already spent when the dash arrives.
# ----------------------------------------------------------------------------------------------------------------------

RUN_OUTAGE = 0.7

# How long the character has been running without a connection when the dash is pressed, seconds.
RUN_BEFORE_DASH = (0.2, 0.4)

# The step a player may see after such an outage, cm.
RUN_OUTAGE_STEP_CM = 20.0


def run_outage_dash(run_before_dash):
    first = client_worlds()[0]
    mine, on_server, on_second = yield from lane_setup()
    yield from wait_until_dash_is_ready(mine, on_server)
    corrections_before = len(corrections())
    records_before = len(stopwatch_records("RootMotion"))
    lines_before = len(measurement_lines("Activation"))
    yield from let_frames_settle()
    press(first, "W")
    # Starting to run costs a correction of its own; it must be over before the connection is lost.
    yield from wait_seconds(1.0)
    unreal.SystemLibrary.execute_console_command(first, "net pktlossburst=%d" % (RUN_OUTAGE * 1000.0))
    yield from wait_seconds(run_before_dash)
    yield from hold(first, "Q", 0.1)
    yield from wait_seconds(RUN_ON_SECONDS)
    release(first, "W")
    yield from wait_seconds(2.0)
    start, end = dash_window(stopwatch_records("RootMotion")[records_before:][-1])
    moving = [correction["jump"] for correction in corrections()[corrections_before:]
              if correction["jump"] > MOVED_CM and start <= correction["moved"] <= end]
    return dict(moving=moving, end_error=distance_2d(mine.get_actor_location(), on_server.get_actor_location()),
                lines=measurement_lines("Activation")[lines_before:])


def scenario_run_outage(report):
    if MODE != "after":
        raise ValueError("only the dash of the after mode catches up: RunPieTest.bat runoutage after")
    yield from start_play(report)
    yield from make_network_bad(report, client_worlds()[0])
    for run_before_dash in RUN_BEFORE_DASH:
        name = "outage on the run, dash after %.1f s" % run_before_dash
        rows = []
        for _ in range(DASHES_PER_OUTAGE):
            rows.append((yield from run_outage_dash(run_before_dash)))
        for row in rows:
            report.info("%s: corrections that moved the character, cm: %s; %s"
                        % (name, [round(jump, 1) for jump in row["moving"]], " | ".join(row["lines"])))
        # Otherwise the dash was pressed or heard of too soon, and the run says nothing about this case.
        report.check("%s: the server had walked past the start" % name,
                     all("walked" in " ".join(row["lines"]) for row in rows))
        report.check("%s: at most one correction moves the character" % name, all(len(row["moving"]) <= 1 for row in rows))
        report.check("%s: it moves it by less than %.0f cm" % (name, RUN_OUTAGE_STEP_CM),
                     all(jump < RUN_OUTAGE_STEP_CM for row in rows for jump in row["moving"]))
        report.check("%s: owner and server agree afterwards" % name, all(row["end_error"] < SAME_PLACE_CM for row in rows))


# ----------------------------------------------------------------------------------------------------------------------
# Capture: films one dash from the side for the pictures in README.md. Run it in both modes, then Tools/make_gif.py.
# ----------------------------------------------------------------------------------------------------------------------

# The second client: the first one plays inside the editor's own window, only the second has a window to film.
FILMED_PLAYER = 1

CAPTURE_SIZE = (1280, 720)
CAPTURE_FRAME_RATE = 30

# Nothing gets through for this long from the moment of the key press.
CAPTURE_BURST_MILLISECONDS = 120

# The lag of every scenario with some jitter, as on a real line. No random loss: each dash loses the same packets.
CAPTURE_LAG = ("NetEmulation.PktLag 150", "NetEmulation.PktLagVariance 10",
               "NetEmulation.PktIncomingLagMin 140", "NetEmulation.PktIncomingLagMax 160")

CAPTURE_FIELD_OF_VIEW = 60.0

# Without blur and ghosts a fast character stays sharp in every frame, and without grain a GIF of it is smaller.
CAPTURE_PICTURE = ("r.MotionBlurQuality 0", "r.AntiAliasingMethod 1", "r.FilmGrain 0", "r.Tonemapper.GrainQuantization 0")


def camera_beside_lane(middle, distance, height, pitch):
    """A camera that sees a dash cross the picture from left to right. Middle is the point of the lane before it, cm from the start."""
    return unreal.Transform(location=unreal.Vector(LANE_START[0] + middle, LANE_START[1] + distance, height),
                            rotation=unreal.Rotator(pitch=pitch, yaw=-90.0, roll=0.0))


def set_the_scene(client_world, camera_transform, metres_shown):
    """A camera that stands still and marks on the floor every five metres. They exist on the filmed client only."""
    spawn = unreal.NetDemoFilmingLibrary.spawn_for_filming
    camera = spawn(client_world, unreal.CameraActor, camera_transform)
    camera.camera_component.set_field_of_view(CAPTURE_FIELD_OF_VIEW)
    for metres in range(0, metres_shown + 1, 5):
        place_on_floor = unreal.Vector(LANE_START[0] + metres * 100.0, LANE_START[1] + 120.0, 5.0)
        mark = spawn(client_world, unreal.TextRenderActor, unreal.Transform(location=place_on_floor, rotation=unreal.Rotator(yaw=90.0)))
        mark.text_render.set_text("%d m" % metres)
        mark.text_render.set_world_size(4.0 * metres_shown)
        mark.text_render.set_text_render_color(unreal.Color(r=10, g=10, b=10, a=255))
        mark.text_render.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    unreal.GameplayStatics.get_player_controller(client_world, 0).set_view_target_with_blend(camera)


def find_filmed_window():
    """The window in which this editor plays the filmed client."""
    user32 = ctypes.windll.user32
    found = []

    @ctypes.WINFUNCTYPE(ctypes.wintypes.BOOL, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)
    def visit(window, _):
        process = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(process))
        title = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(window, title, 256)
        if process.value == os.getpid() and "Client %d" % (FILMED_PLAYER + 1) in title.value:
            found.append(window)
        return True

    user32.EnumWindows(visit, 0)
    if len(found) != 1:
        raise RuntimeError("expected one window of the filmed client, found %s" % found)
    return found[0]


def prepare_window(client_world, window):
    """Gives the game's picture its size and keeps the window in front: the recorder copies the screen with whatever covers it."""
    user32 = ctypes.windll.user32
    topmost, show = -1, 0x0040
    frame = ctypes.wintypes.RECT()
    user32.GetWindowRect(ctypes.wintypes.HWND(window), ctypes.byref(frame))
    picture = unreal.WidgetLayoutLibrary.get_viewport_size(client_world)
    user32.SetWindowPos(ctypes.wintypes.HWND(window), ctypes.wintypes.HWND(topmost), 40, 40,
                        CAPTURE_SIZE[0] + frame.right - frame.left - int(picture.x),
                        CAPTURE_SIZE[1] + frame.bottom - frame.top - int(picture.y), show)
    user32.SetForegroundWindow(ctypes.wintypes.HWND(window))


def picture_on_screen(window):
    """The left and top edge of the game's picture on the screen: the window has an equal border on three sides and a title above."""
    frame = ctypes.wintypes.RECT()
    ctypes.windll.user32.GetWindowRect(ctypes.wintypes.HWND(window), ctypes.byref(frame))
    border = (frame.right - frame.left - CAPTURE_SIZE[0]) // 2
    return frame.left + border, frame.bottom - border - CAPTURE_SIZE[1]


def start_recording(window, name):
    """Starts ffmpeg and waits until it films. Returns the process and the PC's clock at the first frame."""
    # The part of the screen and not the window by its title: a window drawn by DirectX is copied as a frozen picture.
    left, top = picture_on_screen(window)
    ffmpeg = shutil.which("ffmpeg") or r"C:\ffmpeg\bin\ffmpeg.exe"
    log_path = os.path.join(SCREENSHOT_FOLDER, name + "_ffmpeg.txt")
    with open(log_path, "w") as log:
        recorder = subprocess.Popen(
            [ffmpeg, "-y", "-hide_banner", "-f", "gdigrab", "-framerate", str(CAPTURE_FRAME_RATE), "-draw_mouse", "0",
             "-offset_x", str(left), "-offset_y", str(top), "-video_size", "%dx%d" % CAPTURE_SIZE, "-i", "desktop",
             "-c:v", "libx264rgb", "-preset", "ultrafast", "-qp", "0", os.path.join(SCREENSHOT_FOLDER, name + ".mkv")],
            stdin=subprocess.PIPE, stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW)
    started = []

    def has_started():
        if recorder.poll() is not None:
            raise RuntimeError("ffmpeg stopped, see " + log_path)
        with open(log_path, errors="replace") as log:
            # gdigrab stamps its frames with the PC's clock, and ffmpeg prints the first stamp.
            match = re.search(r"start: ([0-9.]+)", log.read())
        started[:] = [float(match.group(1))] if match else []
        return started

    yield from wait_until(has_started, 10.0, "ffmpeg to start recording")
    return recorder, started[0]


def press_q_and_note_the_time(filmed):
    press(filmed, "Q")
    pressed_at = time.time()
    yield from wait_seconds(0.1)
    release(filmed, "Q")
    return pressed_at


def standing_dash(filmed):
    """The connection is lost for a moment in the frame of the key press. Returns the PC's clock at the press."""
    yield from face_lane(filmed)
    yield from wait_seconds(1.0)
    unreal.SystemLibrary.execute_console_command(filmed, "net pktlossburst=%d" % CAPTURE_BURST_MILLISECONDS)
    return (yield from press_q_and_note_the_time(filmed))


def running_dash(filmed):
    """The same run as run_outage_dash makes. Returns the PC's clock at the press of Q."""
    yield from wait_seconds(0.5)
    press(filmed, "W")
    yield from wait_seconds(1.0)
    unreal.SystemLibrary.execute_console_command(filmed, "net pktlossburst=%d" % (RUN_OUTAGE * 1000.0))
    yield from wait_seconds(RUN_BEFORE_DASH[0])
    pressed_at = yield from press_q_and_note_the_time(filmed)
    yield from wait_seconds(RUN_ON_SECONDS)
    release(filmed, "W")
    return pressed_at


def film(report, name, camera_transform, metres_shown, capsule_seconds, action):
    """Films one dash and leaves the recording and the moment of the key press for Tools/make_gif.py.
    The engine draws a capsule for each correction (p.NetShowCorrections): red where the client was, green where the server put it."""
    yield from start_play(report)
    filmed = client_worlds()[FILMED_PLAYER]
    for command in CAPTURE_LAG + CAPTURE_PICTURE + (
            "p.NetShowCorrections 1", "p.NetCorrectionLifetime %.1f" % capsule_seconds, "netdemo.HudForVideo 1"):
        unreal.SystemLibrary.execute_console_command(filmed, command)
    set_the_scene(filmed, camera_transform, metres_shown)
    window = find_filmed_window()
    prepare_window(filmed, window)
    mine, on_server, _ = yield from lane_setup(FILMED_PLAYER)
    yield from wait_until_dash_is_ready(mine, on_server)
    # The capsules of the teleport to the start must be gone before the film begins.
    yield from wait_seconds(capsule_seconds + 2.0)
    picture = unreal.WidgetLayoutLibrary.get_viewport_size(filmed)
    report.check("%s: the picture has the right size" % name, (int(picture.x), int(picture.y)) == CAPTURE_SIZE, "%s" % picture)

    corrections_before = len(corrections())
    os.makedirs(SCREENSHOT_FOLDER, exist_ok=True)
    recorder, started = yield from start_recording(window, name + "_" + MODE)
    report.info("%s: recording started at %.3f" % (name, started))
    pressed = yield from action(filmed)
    report.info("%s: Q pressed at %.3f, %.3f s into the recording" % (name, pressed, pressed - started))
    yield from wait_seconds(3.0)
    recorder.stdin.write(b"q")
    recorder.stdin.close()
    yield from wait_until(lambda: recorder.poll() is not None, 20.0, "ffmpeg to finish the file")

    with open(os.path.join(SCREENSHOT_FOLDER, "%s_%s.json" % (name, MODE)), "w") as file:
        json.dump(dict(press=pressed - started), file)
    report.check("%s: the recording is complete" % name, recorder.returncode == 0)
    jumps = [correction["jump"] for correction in corrections()[corrections_before:] if correction["jump"] > MOVED_CM]
    report.info("%s: corrections that moved the character, cm: %s" % (name, [round(jump, 1) for jump in jumps]))


def scenario_capture(report):
    yield from film(report, "capture", camera_beside_lane(750.0, 1600.0, 490.0, -18.6), 15, 2.0, standing_dash)


def scenario_capture_run(report):
    # Short-lived capsules: the pulled back character comes to rest among them.
    yield from film(report, "capturerun", camera_beside_lane(1250.0, 2510.0, 850.0, -21.4), 25, 0.7, running_dash)
