#!/usr/bin/env python3
"""Desktop-only proof: store independent MP4 blocks in preallocated files.

Imports completed sessions; it is not a streaming recorder or circular pool.
No existing file is overwritten. The prototype format is not a product ABI.
"""
import argparse
import errno
import hashlib
import json
import os
from pathlib import Path
import struct

ALIGN = 4096
FILE_HEADER = struct.Struct('<8sIQQ')
BLOCK_HEADER = struct.Struct('<8sQQQ')
COMMIT = struct.Struct('<8sQ32s')
FILE_MAGIC = b'AOVPOOL1'
BLOCK_MAGIC = b'AOVBLK1\0'
COMMIT_MAGIC = b'AOVDONE1'


def align(value):
    return (value + ALIGN - 1) // ALIGN * ALIGN


def encode(value):
    return json.dumps(value, separators=(',', ':'), ensure_ascii=False).encode()


def write_all(fd, data):
    view = memoryview(data)
    while view:
        try:
            n = os.write(fd, view)
        except InterruptedError:
            continue
        if n <= 0:
            raise OSError(errno.EIO, 'write failed')
        view = view[n:]


def preallocate(fd, capacity, sequential=False):
    """Reserve actual space. Unsupported fallocate falls back to full writes."""
    try:
        if sequential:
            raise OSError(errno.EOPNOTSUPP, 'exercise sequential preallocation')
        os.posix_fallocate(fd, 0, capacity)
        method = 'posix_fallocate'
    except (AttributeError, OSError) as error:
        if isinstance(error, OSError) and error.errno not in (
                errno.ENOSYS, errno.EOPNOTSUPP, errno.EINVAL):
            raise
        zeros = bytes(1024 * 1024)
        left = capacity
        while left:
            n = min(left, len(zeros))
            write_all(fd, zeros[:n])
            left -= n
        method = 'sequential_zero_write'
    os.fdatasync(fd)
    return method


def load_blocks(session):
    rows = [json.loads(line) for line in (session / 'index.jsonl').read_text().splitlines()]
    if not rows or rows[0].get('type') != 'session' or rows[0].get('version') != 1:
        raise ValueError('expected a version-1 completed recording session')
    groups = {}
    for row in rows[1:]:
        number = row['segment']
        if row['type'] == 'open':
            if number in groups:
                raise ValueError('duplicate segment')
            groups[number] = [row]
        elif row['type'] in ('frame', 'close'):
            if number not in groups or groups[number][-1]['type'] == 'close':
                raise ValueError('index row outside an open segment')
            groups[number].append(row)
        else:
            raise ValueError('unexpected index row')
    blocks = []
    for number, group in groups.items():
        name = group[0]['file']
        if Path(name).name != name or not name.endswith('.mp4'):
            raise ValueError('invalid media filename')
        if group[-1]['type'] != 'close' or group[-1]['frames'] != len(group) - 2:
            raise ValueError('prototype imports only completed, indexed segments')
        meta = encode(dict(session=session.name, session_header=rows[0], index_rows=group))
        path = session / name
        size = path.stat().st_size
        blocks.append(dict(number=number, source=path, meta=meta, size=size,
                           footprint=align(BLOCK_HEADER.size + len(meta) + size + COMMIT.size)))
    if not blocks:
        raise ValueError('no completed segments')
    return blocks


def pack(session, output, capacity, sequential=False):
    blocks = load_blocks(session)
    if capacity < ALIGN * 2 or any(b['footprint'] > capacity - ALIGN for b in blocks):
        raise ValueError('file capacity too small for an independent MP4 block')
    output.mkdir(parents=True, exist_ok=False)
    files = []
    stream = None
    position = capacity
    try:
        for block in blocks:
            if position + block['footprint'] > capacity:
                if stream:
                    stream.close()
                slot = len(files) + 1
                path = output / f'pool_{slot:06d}.aov'
                fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_EXCL, 0o644)
                stream = os.fdopen(fd, 'r+b', buffering=0)
                method = preallocate(fd, capacity, sequential)
                stream.seek(0)
                write_all(fd, FILE_HEADER.pack(FILE_MAGIC, 1, capacity, slot).ljust(ALIGN, b'\0'))
                os.fdatasync(fd)
                files.append(dict(file=path.name, capacity_bytes=capacity, preallocation=method))
                position = ALIGN
            stream.seek(position)
            prefix = BLOCK_HEADER.pack(BLOCK_MAGIC, block['number'], len(block['meta']), block['size'])
            digest = hashlib.sha256(prefix + block['meta'])
            write_all(stream.fileno(), prefix)
            write_all(stream.fileno(), block['meta'])
            with block['source'].open('rb') as source:
                while data := source.read(1024 * 1024):
                    write_all(stream.fileno(), data)
                    digest.update(data)
            # Model ordered publication. This is not a hardware power-cut proof.
            os.fdatasync(stream.fileno())
            write_all(stream.fileno(), COMMIT.pack(COMMIT_MAGIC, block['number'], digest.digest()))
            os.fdatasync(stream.fileno())
            position += block['footprint']
            files[-1]['used_bytes'] = position
    finally:
        if stream:
            stream.close()
    dir_fd = os.open(output, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(dir_fd)
    finally:
        os.close(dir_fd)
    return files


def scan(path):
    """Recover the verified prefix; reject a corrupt/uncommitted final block."""
    recovered = []
    with path.open('rb') as stream:
        raw = stream.read(FILE_HEADER.size)
        if len(raw) != FILE_HEADER.size:
            raise ValueError('short file header')
        magic, version, capacity, slot = FILE_HEADER.unpack(raw)
        if magic != FILE_MAGIC or version != 1 or capacity != path.stat().st_size:
            raise ValueError('invalid file header/capacity')
        at = ALIGN
        while at + BLOCK_HEADER.size <= capacity:
            stream.seek(at)
            prefix = stream.read(BLOCK_HEADER.size)
            if prefix == bytes(BLOCK_HEADER.size):
                return recovered, 'unused_tail'
            magic, number, meta_size, video_size = BLOCK_HEADER.unpack(prefix)
            end = at + BLOCK_HEADER.size + meta_size + video_size + COMMIT.size
            if magic != BLOCK_MAGIC or end > capacity:
                return recovered, 'invalid_block_header'
            metadata = stream.read(meta_size)
            digest = hashlib.sha256(prefix + metadata)
            video_offset = stream.tell()
            left = video_size
            while left:
                data = stream.read(min(left, 1024 * 1024))
                if not data:
                    return recovered, 'incomplete_video'
                left -= len(data)
                digest.update(data)
            raw_commit = stream.read(COMMIT.size)
            magic, committed_number, checksum = COMMIT.unpack(raw_commit)
            if magic != COMMIT_MAGIC or committed_number != number or checksum != digest.digest():
                return recovered, 'uncommitted_or_corrupt_block'
            metadata = json.loads(metadata)
            recovered.append(dict(file=path.name, slot=slot, block=number,
                                  block_offset=at, video_offset=video_offset,
                                  video_bytes=video_size, commit_offset=end - COMMIT.size,
                                  metadata=metadata))
            at = align(end)
    return recovered, 'capacity_end'


def extract(paths, output):
    output.mkdir(parents=True, exist_ok=False)
    sessions = {}
    for path in paths:
        blocks, _ = scan(path)
        with path.open('rb') as source:
            for block in blocks:
                meta = block['metadata']
                session = meta['session']
                name = meta['index_rows'][0]['file']
                if Path(session).name != session or Path(name).name != name:
                    raise ValueError('invalid embedded path')
                directory = output / session
                directory.mkdir(exist_ok=True)
                source.seek(block['video_offset'])
                with (directory / name).open('xb') as target:
                    left = block['video_bytes']
                    while left:
                        data = source.read(min(left, 1024 * 1024))
                        if not data:
                            raise ValueError('short media during extraction')
                        write_all(target.fileno(), data)
                        left -= len(data)
                rows = sessions.setdefault(session, [meta['session_header']])
                rows.extend(meta['index_rows'])
    for session, rows in sessions.items():
        with (output / session / 'index.jsonl').open('x') as index:
            for row in rows:
                index.write(json.dumps(row, separators=(',', ':')) + '\n')


def locate(blocks, session, boot_ms):
    """Locate a logical MP4 block and the preceding indexed IDR for playback."""
    candidates = [b for b in blocks if b['metadata']['session'] == session]
    candidates.sort(key=lambda b: b['metadata']['index_rows'][1]['boot_ms'])
    eligible = [b for b in candidates if b['metadata']['index_rows'][1]['boot_ms'] <= boot_ms]
    if not eligible:
        return None
    block = eligible[-1]
    frames = [r for r in block['metadata']['index_rows'] if r['type'] == 'frame']
    opening = block['metadata']['index_rows'][0]
    header = block['metadata']['session_header']
    nominal = (header['wakeup_ms'] if opening['mode'] == 'aov' and
               opening['playback'] == 'real_time' else max(1, 1000 // header['high_fps']))
    end = frames[-1]['boot_ms'] + nominal
    following = [b for b in candidates if b['metadata']['index_rows'][1]['boot_ms'] >
                 frames[0]['boot_ms']]
    if following:
        end = min(end, following[0]['metadata']['index_rows'][1]['boot_ms'])
    if boot_ms >= end:
        return None
    frame = [r for r in frames if r['boot_ms'] <= boot_ms][-1]
    key = [r for r in frames if r['key'] and r['number'] <= frame['number']][-1]
    return dict(file=block['file'], block=block['block'],
                video_offset=block['video_offset'], video_bytes=block['video_bytes'],
                mode=opening['mode'], reason=opening['reason'], event=opening['event'],
                target_frame=frame['number'], preceding_idr_pts_ms=key['pts_ms'],
                coverage_end_boot_ms=end)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('pack')
    p.add_argument('session', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--file-mib', type=int, default=32)
    p.add_argument('--sequential', action='store_true')
    p = sub.add_parser('scan')
    p.add_argument('files', nargs='+', type=Path)
    p = sub.add_parser('extract')
    p.add_argument('output', type=Path)
    p.add_argument('files', nargs='+', type=Path)
    p = sub.add_parser('query')
    p.add_argument('session')
    p.add_argument('boot_ms', type=int)
    p.add_argument('files', nargs='+', type=Path)
    args = parser.parse_args()
    if args.command == 'pack':
        print(json.dumps(pack(args.session, args.output, args.file_mib * 1024 * 1024,
                              args.sequential), indent=2))
    elif args.command == 'scan':
        for path in args.files:
            blocks, stop = scan(path)
            print(json.dumps(dict(file=str(path), blocks=len(blocks), stop=stop)))
    elif args.command == 'extract':
        extract(args.files, args.output)
    else:
        blocks = [b for path in args.files for b in scan(path)[0]]
        print(json.dumps(locate(blocks, args.session, args.boot_ms), indent=2))


if __name__ == '__main__':
    main()
