#!/usr/bin/env python3
"""Start the official OBS Studio with the packaged plug-in and check its log.

    run_in_obs.py <OBS folder (Windows) | OBS.app (macOS)> <package folder> <expected OBS version> <filter count>

A scene collection with one looping media source carries every MODEL 600
filter, so the audio thread runs them. The run fails when OBS rejects the
plug-in, a filter is not created, OBS exits early, does not quit, or the
plug-in does not unload.
"""
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

RUN_SECONDS = 20
START_TIMEOUT = 120
QUIT_TIMEOUT = 60
FILTERS = ["model600_vocal_master", "model600_collab_rider", "model600_game_impact",
           "model600_bgm_pocket", "model600_stream_director"]


def scene_collection(media: Path, count: int) -> dict:
    filters = [{"name": i, "id": i, "versioned_id": i, "settings": {}, "enabled": True} for i in FILTERS[:count]]
    return {
        "name": "m600", "current_scene": "Scene", "current_program_scene": "Scene",
        "scene_order": [{"name": "Scene"}],
        "sources": [
            {"name": "Voice", "id": "ffmpeg_source", "versioned_id": "ffmpeg_source", "enabled": True, "volume": 1.0,
             "mixers": 255, "settings": {"local_file": media.as_posix(), "looping": True}, "filters": filters},
            {"name": "Scene", "id": "scene", "versioned_id": "scene", "enabled": True,
             "settings": {"id_counter": 1, "items": [{"name": "Voice", "id": 1, "visible": True}]}},
        ],
    }


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")   # the Windows console default (cp1252) cannot print the OBS log
    obs, pkg, version, count = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3], int(sys.argv[4])
    media = Path(__file__).resolve().parents[2] / "tests/data/voice/ja_bgm_down.wav"
    windows = os.name == "nt"
    if windows:
        config = obs / "config/obs-studio"
        shutil.copytree(pkg / "obs-plugins", obs / "obs-plugins", dirs_exist_ok=True)
        exe, cwd = obs / "bin/64bit/obs64.exe", obs / "bin/64bit"
        args = ["--portable"]
    else:
        config = Path.home() / "Library/Application Support/obs-studio"
        if config.exists():
            sys.exit(f"{config} already exists: run this on a clean machine only")
        shutil.copytree(pkg / "model600.plugin", config / "plugins/model600.plugin", symlinks=True)
        exe, cwd = obs / "Contents/MacOS/OBS", None
        args = []

    # Skip the first-run wizard and the macOS permission dialog.
    (config / "basic/scenes").mkdir(parents=True, exist_ok=True)
    (config / "basic/scenes/m600.json").write_text(json.dumps(scene_collection(media, count)), encoding="utf-8")
    ini = "[General]\nFirstRun=true\nMacOSPermissionsDialogLastShown=999\nEnableAutoUpdates=false\n"
    for name in ("global.ini", "user.ini"):
        (config / name).write_text(ini, encoding="utf-8")

    proc = subprocess.Popen([str(exe), *args, "--multi", "--verbose", "--disable-updater", "--disable-missing-files-check",
                             "--collection", "m600"], cwd=cwd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def log() -> str:
        files = sorted((config / "logs").glob("*.txt"))
        return files[-1].read_text(encoding="utf-8", errors="replace") if files else ""

    created = lambda: len(re.findall(r"\[MODEL 600\] created unit", log()))
    errors = []
    end = time.monotonic() + START_TIMEOUT
    while time.monotonic() < end and proc.poll() is None and created() < count:
        time.sleep(1)
    if created() < count:
        errors.append(f"only {created()} of {count} filters were created")
    time.sleep(RUN_SECONDS)   # the audio thread runs the filters

    if proc.poll() is not None:
        errors.append(f"OBS exited early with code {proc.returncode}")
    else:
        if windows:
            subprocess.run(["taskkill", "/PID", str(proc.pid)], check=False)   # WM_CLOSE, not a kill
        else:
            proc.send_signal(signal.SIGINT)
        try:
            proc.wait(QUIT_TIMEOUT)
            if proc.returncode != 0:
                errors.append(f"OBS quit with code {proc.returncode}")
        except subprocess.TimeoutExpired:
            proc.kill()
            errors.append("OBS did not quit")

    text = log()
    print(text)
    if not re.search(rf"OBS {re.escape(version)}\b", text):
        errors.append(f"the log does not name OBS {version}")
    if "[MODEL 600] unloaded" not in text:
        errors.append("the plug-in did not unload")
    for line in text.splitlines():
        if "model600" in line.lower() and re.search(r"not loaded|fail|incompatible|newer libobs", line, re.I) and "failures: 0" not in line:
            errors.append(line)
    for e in errors:
        print(f"::error::{e}")
    print(f"\nOBS {version}: " + ("FAILED" if errors else f"plug-in loaded, {count} filters created, ran {RUN_SECONDS} s, clean exit"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
