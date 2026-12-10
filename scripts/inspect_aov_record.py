#!/usr/bin/env python3
"""Check a copied AOV recording session using a desktop's ffprobe."""

import argparse
import json
import subprocess
import sys
from fractions import Fraction
from pathlib import Path


def load_index(path):
    rows = []
    lines = path.read_bytes().splitlines(keepends=True)
    for number, line in enumerate(lines, 1):
        try:
            row = json.loads(line)
        except (ValueError, UnicodeDecodeError):
            if number == len(lines) and not line.endswith(b"\n"):
                print("WARNING: ignoring incomplete final index line", file=sys.stderr)
                break
            raise ValueError("invalid index JSON at line {}".format(number))
        if not isinstance(row, dict):
            raise ValueError("index line {} is not an object".format(number))
        rows.append(row)
    return rows


def inspect(session, ffprobe="ffprobe"):
    rows = load_index(session / "index.jsonl")
    if not rows or rows[0].get("type") != "session" or rows[0].get("version") != 1:
        raise ValueError("unsupported/missing session header")
    header = rows[0]
    segments = {}
    for row in rows[1:]:
        number = row.get("segment")
        if row.get("type") == "open":
            if number in segments:
                raise ValueError("segment opened twice: {}".format(number))
            segments[number] = {"open": row, "frames": [], "close": None}
        elif row.get("type") in ("frame", "close"):
            if number not in segments or segments[number]["close"] is not None:
                raise ValueError("record outside an open segment: {}".format(number))
            if row["type"] == "frame":
                segments[number]["frames"].append(row)
            else:
                segments[number]["close"] = row
        else:
            raise ValueError("unknown index record: {}".format(row.get("type")))

    report = []
    for number, segment in segments.items():
        opening = segment["open"]
        filename = opening["file"]
        if Path(filename).name != filename or not filename.endswith(".mp4"):
            raise ValueError("invalid segment filename")
        video = session / filename
        closed = segment["close"] is not None
        if not video.exists() and not closed:
            video = session / (filename + ".part")
        if not video.is_file():
            raise ValueError("missing segment: {}".format(filename))
        result = subprocess.run(
            [ffprobe, "-v", "error", "-select_streams", "v:0", "-show_entries",
             "stream=codec_name,width,height,duration,avg_frame_rate:packet=pts_time,dts_time,flags,duration_time",
             "-of", "json", str(video)],
            capture_output=True, text=True, check=True,
        )
        media = json.loads(result.stdout)
        streams = media.get("streams", [])
        if len(streams) != 1 or streams[0].get("codec_name") != "h264":
            raise ValueError("{}: missing H.264 stream".format(filename))
        if (streams[0].get("width"), streams[0].get("height")) != (header["width"], header["height"]):
            raise ValueError("{}: dimensions differ from session".format(filename))
        packets = media.get("packets", [])
        frames = segment["frames"]
        if not packets or "K" not in packets[0].get("flags", ""):
            raise ValueError("{}: first packet is not a keyframe".format(filename))
        if closed and len(frames) != len(packets):
            raise ValueError("{}: packet/index counts differ".format(filename))
        if closed and segment["close"]["frames"] != len(frames):
            raise ValueError("{}: close summary count differs".format(filename))
        if len(frames) > len(packets):
            raise ValueError("{}: index references missing video packets".format(filename))
        if not closed and len(frames) != len(packets):
            print("WARNING: {} has unindexed trailing video".format(filename), file=sys.stderr)
        previous_pts = previous_boot = -1
        for index, packet in enumerate(packets):
            pts = float(packet["pts_time"]) * 1000
            if pts <= previous_pts:
                raise ValueError("{}: non-increasing MP4 PTS".format(filename))
            previous_pts = pts
            if index >= len(frames):
                continue
            frame = frames[index]
            if frame["number"] != index + 1 or abs(pts - frame["pts_ms"]) > 1.1:
                raise ValueError("{}: frame number/PTS differs from index".format(filename))
            if bool(frame["key"]) != ("K" in packet.get("flags", "")):
                raise ValueError("{}: keyframe flag differs from index".format(filename))
            if frame["boot_ms"] < previous_boot:
                raise ValueError("{}: decreasing BOOTTIME".format(filename))
            if opening["mode"] == "aov":
                if opening["playback"] == "time_lapse":
                    expected = index * 1000 // header["high_fps"]
                else:
                    expected = frame["boot_ms"] - frames[0]["boot_ms"]
                if abs(pts - expected) > 1.1:
                    raise ValueError("{}: LOW playback timing differs from index".format(filename))
            previous_boot = frame["boot_ms"]
        # Fragmented MP4 may omit packet duration in ffprobe's output, while
        # the stream still reports the duration including its final sample.
        duration = streams[0].get("duration")
        if duration is None and "duration_time" in packets[-1]:
            duration = float(packets[-1]["pts_time"]) + float(packets[-1]["duration_time"])
        if header.get("sample_timing") == "next_pts_nominal_tail" and duration is not None:
            nominal = header["wakeup_ms"] if opening["mode"] == "aov" and opening["playback"] == "real_time" else 1000 // header["high_fps"]
            expected_end = float(packets[-1]["pts_time"]) * 1000 + max(1, nominal)
            if abs(float(duration) * 1000 - expected_end) > 1.1:
                raise ValueError("{}: final sample duration differs from configured cadence".format(filename))
        try:
            average_fps = round(float(Fraction(streams[0].get("avg_frame_rate", "0/1"))), 3)
        except (ValueError, ZeroDivisionError):
            average_fps = None
        entry = {"segment": number, "file": video.name, "mode": opening["mode"],
                 "frames": len(packets), "playback": opening["playback"],
                 "playback_seconds": round(float(duration), 3) if duration is not None else None,
                 "average_fps": average_fps,
                 "indexed_span_seconds": round((frames[-1]["boot_ms"] - frames[0]["boot_ms"]) / 1000, 3) if frames else 0,
                 "closed": closed, "event": opening.get("event", 0)}
        report.append(entry)
        print(json.dumps(entry, ensure_ascii=False))
    if not report:
        raise ValueError("no recorded segments")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("session", type=Path)
    parser.add_argument("--ffprobe", default="ffprobe")
    args = parser.parse_args()
    try:
        inspect(args.session, args.ffprobe)
    except (ValueError, OSError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        print("ERROR: {}".format(error), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
