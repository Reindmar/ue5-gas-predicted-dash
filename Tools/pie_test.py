"""Plays the game without a person: starts Play In Editor with a dedicated server and two clients, presses keys in the
client windows and checks or measures what happened on the server and on both clients.

Start it through Tools/RunPieTest.bat, which also lists the scenarios. Every check writes one log line that starts with
"NetDemoTest:"; the last one is the overall result.

A scenario is a Python generator: each "yield" hands control back to the editor until its next frame, so a scenario
reads top to bottom although it lasts many frames.
"""
import os
import sys
import traceback

import unreal

# The editor runs this file without adding its folder to the places modules are imported from.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def choose_scenario(arguments):
    import pie_checks
    import pie_measurements

    scenarios = {
        "all": pie_checks.scenario_all,
        "badnet": pie_checks.scenario_bad_network,
        "series": pie_measurements.scenario_series,
        "bursts": pie_measurements.scenario_bursts,
        "runbursts": pie_measurements.scenario_run_bursts,
        "outage": pie_measurements.scenario_outage,
        "runoutage": pie_measurements.scenario_run_outage,
        "replay": pie_measurements.scenario_replay,
        "refusal": pie_measurements.scenario_refusal,
        "capture": pie_measurements.scenario_capture,
        "capturerun": pie_measurements.scenario_capture_run,
        "jumps": pie_measurements.scenario_jumps,
        "jumpbursts": pie_measurements.scenario_jump_bursts,
    }
    name = arguments[0] if arguments else "all"
    if name not in scenarios or arguments[1:] not in ([], ["after"]):
        raise ValueError("unknown arguments %s; see RunPieTest.bat" % arguments)
    return scenarios[name]


def main():
    """Anything wrong before the first frame must also close the editor, or the .bat would wait for it forever."""
    try:
        import pie_driver
        pie_driver.run(choose_scenario(sys.argv[1:]))
    except Exception:
        unreal.log_error("NetDemoTest: RESULT FAIL  could not start: " + traceback.format_exc())
        unreal.SystemLibrary.quit_editor()


main()
