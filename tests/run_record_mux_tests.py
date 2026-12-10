#!/usr/bin/env python3
"""Exercise the actual C recorder with H.264, host FFmpeg and ASan/UBSan."""
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import shutil
from fractions import Fraction

APP = Path(__file__).resolve().parents[1]
SDK = APP.parent


def run(args, **kwargs):
    result = subprocess.run(args, capture_output=True, text=True, **kwargs)
    if result.returncode:
        raise RuntimeError(f"{args[0]} failed: {result.stderr}\n{result.stdout}")
    return result


def boxes(data, begin=0, end=None):
    end = len(data) if end is None else end
    at = begin
    while at < end:
        size, kind = struct.unpack_from(">I4s", data, at)
        header = 8
        if size == 1:
            size = struct.unpack_from(">Q", data, at + 8)[0]
            header = 16
        assert size >= header and at + size <= end
        yield kind, at + header, at + size
        at += size


def sample_durations(path):
    """Read every trun duration, independently of ffprobe's FPS heuristics."""
    data = path.read_bytes()
    durations, count = [], 0
    for kind, begin, end in boxes(data):
        if kind != b"moof":
            continue
        count += 1
        for kind, begin, end in boxes(data, begin, end):
            if kind != b"traf":
                continue
            default = None
            for kind, begin, end in boxes(data, begin, end):
                if kind == b"tfhd":
                    flags = struct.unpack_from(">I", data, begin)[0] & 0xffffff
                    at = begin + 8 + (8 if flags & 1 else 0) + (4 if flags & 2 else 0)
                    if flags & 8:
                        default = struct.unpack_from(">I", data, at)[0]
                if kind == b"trun":
                    flags, samples = struct.unpack_from(">II", data, begin)
                    flags &= 0xffffff
                    at = begin + 8 + (4 if flags & 1 else 0) + (4 if flags & 4 else 0)
                    stride = sum(4 for flag in (0x100, 0x200, 0x400, 0x800) if flags & flag)
                    for _ in range(samples):
                        duration = struct.unpack_from(">I", data, at)[0] if flags & 0x100 else default
                        assert duration and duration > 0
                        durations.append(duration)
                        at += stride
                    assert at == end
    return durations, count


def main():
    root = Path(tempfile.mkdtemp(prefix="aov-record-regression-"))
    fixture, binary = root / "fixture.h264", root / "record_test"
    run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=30",
         "-frames:v", "300", "-c:v", "libx264", "-preset", "veryfast", "-b:v", "256k",
         "-g", "30", "-bf", "0", "-x264-params", "repeat-headers=1", "-f", "h264", str(fixture)])
    flags = shlex.split(run(["pkg-config", "--cflags", "--libs", "libavformat", "libavcodec", "libavutil"]).stdout)
    run(["gcc", "-D_GNU_SOURCE", "-Wall", "-O1", "-g", "-fsanitize=address,undefined",
         f"-I{APP / 'include'}", f"-I{SDK / 'cvi_mpi/include'}",
         str(APP / "src/aov_record.c"), str(APP / "tests/record_mux_test.c"),
         str(APP / "src/aov_mp4_timing.c"), str(APP / "src/aov_log.c"),
         "-Wl,--wrap=clock_gettime", *flags, "-o", str(binary)])
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
    unit_flags = ["gcc", "-D_GNU_SOURCE", "-Wall", "-O1", "-g", "-ffunction-sections",
                  "-fdata-sections", "-fsanitize=address,undefined",
                  f"-I{APP / 'include'}", f"-I{SDK / 'cvi_mpi/include'}"]
    for name in ("wakeup", "platform_wakeup", "pq_load", "pipeline_cleanup", "detect_result", "osd_detection", "mode_boundary", "stream_input", "stream_queue"):
        test_binary = root / name
        # aov_log.c 提供 aov_log_write/aov_log_enabled（被测源文件引用）；未引用时由 gc-sections 裁剪
        sources = [str(APP / f"tests/{name}_test.c"), str(APP / "src/aov_log.c")]
        options = ["-lm"]
        if name == "detect_result":
            options += [f"-I{SDK / 'tdl_sdk/include/c_apis'}", f"-I{SDK / 'tdl_sdk/include'}"]
        if name == "osd_detection":
            osdc = SDK / "cvi_mpi/modules/rgn/platform/linux"
            options += [f"-I{osdc}"]
            sources += [str(osdc / "osd_cmpr.c")]
        if name in ("pq_load", "pipeline_cleanup", "detect_result"):
            options += [f"-I{SDK / 'cvi_mpi/include/isp'}"]
        if name in ("wakeup", "platform_wakeup"):
            sources += [str(APP / "src/aov_wakeup.c")]
        if name in ("stream_input", "stream_queue", "mode_boundary"):
            sources += [str(APP / "src/aov_record.c"), str(APP / "src/aov_mp4_timing.c")]
            options += flags
        if name == "stream_queue":
            options += ["-Wl,--wrap=aov_record_write_data"]
        if name == "mode_boundary":
            options += ["-Wl,--wrap=aov_record_write_data", "-Wl,--wrap=aov_record_set_mode",
                        "-Wl,--wrap=aov_record_prime_stream"]
        run([*unit_flags, *sources, "-Wl,--gc-sections", "-lpthread", *options, "-o", str(test_binary)])
        arguments = [str(APP / "resources/isp/aov_v1.1.bin"), str(root)] if name == "pq_load" else [str(APP / "resources/isp/aov_v1.1.bin")] if name == "pipeline_cleanup" else [str(root)] if name == "osd_detection" else []
        run([str(test_binary), *arguments], env=env)
        print(f"{name}: ASan/UBSan PASS")
    fd_binary = root / "record_fd"
    run([*unit_flags, "-Wextra", "-Werror", str(APP / "tests/record_fd_test.c"),
         str(APP / "src/aov_record.c"), str(APP / "src/aov_mp4_timing.c"),
         str(APP / "src/aov_log.c"),
         "-Wno-deprecated-declarations", "-Wl,--wrap=write", *flags, "-o", str(fd_binary)])
    fd_result = run([str(fd_binary), str(fixture), str(root / "fd_stress")], env=env)
    (root / "record_fd.log").write_text(fd_result.stdout + fd_result.stderr)
    assert len(list((root / "fd_stress").glob("session_*/*.mp4"))) == 1000
    assert len(list((root / "fd_stress").glob("session_*/*.mp4.part"))) == 1
    assert len(list((root / "fd_stress").glob("session_*"))) == 22
    print(fd_result.stdout.splitlines()[-1])
    for case in ("wrap", "wide", "backlog", "reset", "gap", "tiny", "wall_step",
                 "low_real", "low_regular", "low_lapse", "mixed", "partial", "partial1"):
        result = run([str(binary), str(fixture), str(root / case), case], env=env)
        if case in ("wrap", "wide", "backlog", "gap"):
            assert "invalid/reset VENC PTS" not in result.stdout, result.stdout
        session, = (root / case).glob("session_*")
        rows = [json.loads(line) for line in (session / "index.jsonl").read_text().splitlines()]
        frames = [row for row in rows if row["type"] == "frame"]
        expected_count = 1 if case == "partial1" else 66 if case == "mixed" else 6 if case.startswith(("low", "partial")) else 300
        assert len(frames) == expected_count
        openings = [row for row in rows if row["type"] == "open"]
        if case == "mixed":
            assert [row["mode"] for row in openings] == ["normal", "aov", "normal", "aov"]
            assert [row["event"] for row in openings] == [0, 0, 1, 1]
        moofs = 0
        for opening in openings:
            video = session / opening["file"]
            if case.startswith("partial"):
                assert not video.exists()
                video = Path(str(video) + ".part")
            probe = run(["ffprobe", "-v", "error", "-show_packets", "-show_streams", "-of", "json", str(video)])
            assert not probe.stderr, probe.stderr
            media = json.loads(probe.stdout)
            packets = media["packets"]
            indexed = [row for row in frames if row["segment"] == opening["segment"]]
            assert len(packets) == len(indexed) and "K" in packets[0]["flags"]
            previous = -1
            for packet, frame in zip(packets, indexed):
                assert packet["pts"] == packet["dts"]
                assert abs(float(packet["pts_time"]) * 1000 - frame["pts_ms"]) < 0.01
                assert frame["pts_ms"] > previous
                previous = frame["pts_ms"]
                if case in ("wrap", "wide", "backlog", "reset", "wall_step"):
                    assert abs(frame["pts_ms"] - (frame["seq"] - indexed[0]["seq"]) * 1000 / 30) < 1.1
            durations, fragment_count = sample_durations(video)
            nominal = 1000 if opening["mode"] == "aov" and opening["playback"] == "real_time" else 33
            expected = [b["pts_ms"] - a["pts_ms"] for a, b in zip(indexed, indexed[1:])] + [nominal]
            assert durations == expected, (case, durations, expected)
            assert abs(float(media["streams"][0]["duration"]) * 1000 - sum(durations)) < 0.1
            if case != "tiny":
                assert float(Fraction(media["streams"][0]["avg_frame_rate"])) < 121
            if case in ("low_real", "partial"):
                assert [row["pts_ms"] for row in indexed] == [0, 50, 1050, 2450, 2550, 6550]
            if case == "low_lapse":
                assert [row["pts_ms"] for row in indexed] == [0, 33, 66, 100, 133, 166]
            if case == "low_regular":
                assert [row["pts_ms"] for row in indexed] == [0, 1000, 2000, 3000, 4000, 5000]
                assert media["streams"][0]["avg_frame_rate"] == "1/1"
                assert media["streams"][0]["duration"] == "6.000000"
            decoded = run(["ffmpeg", "-v", "error", "-i", str(video), "-vsync", "0",
                           "-enc_time_base", "1:1000", "-f", "null", "-"])
            assert not decoded.stderr, decoded.stderr
            moofs += fragment_count
        if case == "gap":
            assert frames[10]["pts_ms"] - frames[9]["pts_ms"] == 5033, "preserve actual 5s capture gap"
        if case == "tiny":
            assert [row["pts_ms"] for row in frames] == list(range(300))
        if case in ("wrap", "wide", "backlog", "reset"):
            assert moofs < 60, f"HIGH should batch 300 samples, got {moofs} fragments"
        if case.startswith(("low", "partial")):
            assert moofs == expected_count, "every synchronized LOW frame must be readable"
        inspected = run(["python3", "-B", str(APP / "scripts/inspect_aov_record.py"), str(session)])
        assert not inspected.stderr, inspected.stderr
        print(f"{case}: {len(frames)} frames, {moofs} fragments; sample durations, FPS, timestamps, IDR, index and decode PASS")
    batch_binary = root / "record_batch"
    changed_fixture = root / "changed.h264"
    run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=160x90:rate=30",
         "-frames:v", "1", "-c:v", "libx264", "-preset", "veryfast", "-bf", "0",
         "-x264-params", "repeat-headers=1", "-f", "h264", str(changed_fixture)])
    run([*unit_flags, "-Wextra", "-Werror", str(APP / "tests/record_batch_test.c"),
         str(APP / "src/aov_record.c"), str(APP / "src/aov_mp4_timing.c"),
         str(APP / "src/aov_log.c"),
         "-Wno-deprecated-declarations", "-Wl,--wrap=write", *flags, "-o", str(batch_binary)])
    for case in ("batch", "switch", "parameters", "partial", "large", "config", "error"):
        destination = root / f"batch_{case}"
        result = run([str(batch_binary), str(fixture), str(destination), case, str(changed_fixture)], env=env)
        (root / f"batch_{case}.log").write_text(result.stdout + result.stderr)
        if case == "error":
            assert "No space left on device" in result.stderr
            assert len(list(destination.glob("session_*"))) == 2
            print("LOW error: ENOSPC during batch, pending memory/fd cleanup and reinit PASS")
            continue
        assert not result.stderr, result.stderr
        session, = destination.glob("session_*")
        rows = [json.loads(line) for line in (session / "index.jsonl").read_text().splitlines()]
        frames = [row for row in rows if row["type"] == "frame"]
        openings = [row for row in rows if row["type"] == "open"]
        expected_count = {"batch": 120, "switch": 11, "parameters": 20,
                          "partial": 30, "large": 24, "config": 6}[case]
        assert len(frames) == expected_count
        expected_files = {"batch": 1, "switch": 3, "parameters": 2,
                          "partial": 1, "large": 2, "config": 2}[case]
        assert len(openings) == expected_files
        if case == "switch":
            assert [row["file"] for row in openings] == ["000001_1fps.mp4", "000002_30fps.mp4", "000003_1fps.mp4"]
            assert [row["frames"] for row in rows if row["type"] == "close"] == [7, 1, 3]
        if case == "config":
            assert [row["file"] for row in openings] == ["000001_0.2fps.mp4", "000002_25fps.mp4"]
        if case == "large":
            first = session / openings[0]["file"]
            assert 40 * 1024**2 <= first.stat().st_size < 42 * 1024**2
        for opening in openings:
            path = session / opening["file"]
            if case == "partial":
                assert not path.exists()
                path = Path(str(path) + ".part")
            media = json.loads(run(["ffprobe", "-v", "error", "-show_packets", "-of", "json", str(path)]).stdout)
            indexed = [row for row in frames if row["segment"] == opening["segment"]]
            assert len(media["packets"]) == len(indexed)
            assert "K" in media["packets"][0]["flags"]
            for packet, frame in zip(media["packets"], indexed):
                assert packet["pts"] == packet["dts"] == frame["pts_ms"]
                assert frame["seq"] == 100 + (frame["boot_ms"] - 10000) // (5000 if case == "config" else 1000)
            nominal = 5000 if case == "config" else 1000
            if opening["mode"] == "normal": nominal = 40 if case == "config" else 33
            expected = [b["pts_ms"] - a["pts_ms"] for a, b in zip(indexed, indexed[1:])] + [nominal]
            assert sample_durations(path)[0] == expected
            decoded = run(["ffmpeg", "-v", "error", "-i", str(path), "-vsync", "0", "-f", "null", "-"])
            assert not decoded.stderr, decoded.stderr
        if case != "parameters":  # This fixture deliberately changes sensor dimensions.
            run(["python3", "-B", str(APP / "scripts/inspect_aov_record.py"), str(session)])
        print(f"LOW {case}: {len(frames)} frames; RAM batching, filenames, timing, size and decode PASS")
    print(f"Artifacts: {root}")
    timing_binary = root / "mp4_timing"
    run([*unit_flags, str(APP / "src/aov_mp4_timing.c"), str(APP / "tests/mp4_timing_test.c"),
         "-o", str(timing_binary)])
    for case in ("wrap", "low_real"):
        video = next((root / case).glob("session_*/*.mp4"))
        copy = root / f"timing_{case}.mp4"
        shutil.copyfile(video, copy)
        data = copy.read_bytes()
        _, begin, end = next(box for box in boxes(data) if box[0] == b"moof")
        samples = 0
        for kind, begin, end in boxes(data, begin, end):
            if kind == b"traf":
                samples += sum(struct.unpack_from(">I", data, b + 4)[0]
                               for k, b, e in boxes(data, begin, end) if k == b"trun")
        run([str(timing_binary), str(copy), str(samples)], env=env)
        assert copy.read_bytes() == data, "duration edits must leave all other bytes intact"
    print("MP4 tail edit, bounds, malformed boxes and field isolation: ASan/UBSan PASS")


if __name__ == "__main__":
    main()
