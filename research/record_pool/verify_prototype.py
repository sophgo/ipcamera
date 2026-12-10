#!/usr/bin/env python3
"""Verify the desktop pool proof against a real, completed recording session."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from pool_prototype import COMMIT, extract, locate, pack, scan


def run(args):
    result = subprocess.run(args, text=True, capture_output=True)
    if result.returncode or result.stderr:
        raise RuntimeError(f'{args[0]}: {result.stderr}\n{result.stdout}')
    return result.stdout


def checksum(path):
    digest = hashlib.sha256()
    with path.open('rb') as source:
        while data := source.read(1024 * 1024):
            digest.update(data)
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('session', type=Path)
    args = parser.parse_args()
    session = args.session.resolve()
    root = Path(tempfile.mkdtemp(prefix='aov-pool-proof-'))
    native = pack(session, root / 'single_file', 32 * 1024 * 1024)
    assert len(native) == 1
    pool = root / 'single_file' / native[0]['file']
    blocks, stop = scan(pool)
    assert stop == 'unused_tail'
    originals = sorted(session.glob('*.mp4'))
    assert len(blocks) == len(originals)
    extract([pool], root / 'exported')
    restored = root / 'exported' / session.name
    source_rows = [json.loads(x) for x in (session / 'index.jsonl').read_text().splitlines()]
    export_rows = [json.loads(x) for x in (restored / 'index.jsonl').read_text().splitlines()]
    assert source_rows == export_rows
    frames = 0
    media = []
    for path in originals:
        export = restored / path.name
        assert checksum(path) == checksum(export)
        probed = json.loads(run(['ffprobe', '-v', 'error', '-count_packets',
                                 '-select_streams', 'v:0', '-show_entries',
                                 'stream=nb_read_packets,duration,avg_frame_rate',
                                 '-of', 'json', str(export)]))['streams'][0]
        count = int(probed['nb_read_packets'])
        frames += count
        run(['ffmpeg', '-v', 'error', '-threads', '2', '-i', str(export), '-map', '0:v:0',
             '-f', 'null', '-'])
        media.append(dict(file=path.name, frames=count, sha256=checksum(export),
                          duration=probed['duration'], avg_frame_rate=probed['avg_frame_rate']))
    assert frames == sum(x['type'] == 'frame' for x in source_rows)

    query_count = 0
    for block in blocks:
        indexed = [r for r in block['metadata']['index_rows'] if r['type'] == 'frame']
        for frame in indexed:
            location = locate(blocks, session.name, frame['boot_ms'])
            assert location['block'] == block['block']
            assert location['target_frame'] == frame['number']
            assert location['preceding_idr_pts_ms'] <= frame['pts_ms']
            query_count += 1
    assert locate(blocks, session.name, 0) is None
    assert locate(blocks, session.name, source_rows[-2]['boot_ms'] + 10000) is None
    for previous, following in zip(blocks, blocks[1:]):
        rows = previous['metadata']['index_rows']
        first_next = following['metadata']['index_rows'][1]
        nominal = previous['metadata']['session_header']['wakeup_ms']
        if rows[0]['mode'] == 'aov' and first_next['boot_ms'] < rows[-2]['boot_ms'] + nominal:
            assert locate(blocks, session.name, first_next['boot_ms'])['block'] == following['block']
            assert locate(blocks, session.name, first_next['boot_ms'] - 1)['block'] == previous['block']

    # Smaller fixed files rotate on capacity, while logical blocks stay whole.
    rotated = pack(session, root / 'capacity_rotation', 8 * 1024 * 1024)
    rotated_blocks = []
    for entry in rotated:
        path = root / 'capacity_rotation' / entry['file']
        assert path.stat().st_size == 8 * 1024 * 1024
        recovered, _ = scan(path)
        rotated_blocks.extend(recovered)
    assert [x['block'] for x in rotated_blocks] == [x['block'] for x in blocks]

    sequential = pack(session, root / 'sequential_allocation', 32 * 1024 * 1024, True)
    seq_path = root / 'sequential_allocation' / sequential[0]['file']
    assert sequential[0]['preallocation'] == 'sequential_zero_write'
    assert len(scan(seq_path)[0]) == len(blocks)
    assert seq_path.stat().st_blocks * 512 >= seq_path.stat().st_size

    # Simulate an interrupted final publication and corrupt final payload.
    outcomes = {}
    for label, offset in [('missing_commit', blocks[-1]['commit_offset']),
                          ('corrupt_payload', blocks[-1]['video_offset'])]:
        path = root / f'{label}.aov'
        shutil.copyfile(pool, path)
        with path.open('r+b') as target:
            target.seek(offset)
            if label == 'missing_commit':
                target.write(bytes(COMMIT.size))
            else:
                byte = target.read(1)
                target.seek(offset)
                target.write(bytes([byte[0] ^ 1]))
        recovered, reason = scan(path)
        assert len(recovered) == len(blocks) - 1
        assert reason == 'uncommitted_or_corrupt_block'
        outcomes[label] = dict(recovered_blocks=len(recovered), stop=reason)

    try:
        pack(session, root / 'too_small', 4096)
    except ValueError:
        assert not (root / 'too_small').exists()
    else:
        raise AssertionError('capacity rejection missing')

    stat = pool.stat()
    summary = dict(source_session=session.name, segments=len(blocks), frames=frames,
                   single_file=native[0], allocated_bytes=stat.st_blocks * 512,
                   video_bytes=sum(x.stat().st_size for x in originals),
                   index_rows_identical=True, media_sha256_identical=True,
                   all_exported_mp4_decode=True, smaller_pool_files=len(rotated),
                   time_query_frames_verified=query_count,
                   query_bounds_and_button_tail_clipping_verified=True,
                   sequential_allocation_verified=True, capacity_rejection=True,
                   prefix_recovery=outcomes, media=media,
                   artifacts=str(root), scope='desktop offline proof; no board or circular overwrite test')
    (root / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(summary, indent=2))


if __name__ == '__main__':
    main()
