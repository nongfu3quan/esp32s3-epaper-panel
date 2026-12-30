"""Convert a local film to 800x480 1-bit, then optionally send it to MotionLab."""
import argparse
from pathlib import Path
import subprocess
import time

import numpy as np


def convert(file, start, seconds, dark=False, silhouette=False, dark4=False):
    fps = 4 if dark4 else 3 if dark else 5
    if not (0 < seconds <= 24 and start >= 0):
        raise ValueError('Use 1..24 seconds, nonnegative start')
    fit = ('scale=800:480:force_original_aspect_ratio=decrease:flags=lanczos,'
           'pad=800:480:(ow-iw)/2:(oh-ih)/2:white,format=gray' if silhouette else
           'scale=800:480:force_original_aspect_ratio=increase:flags=lanczos,'
           'crop=800:480,format=gray,unsharp=7:7:1.2')
    video = subprocess.check_output([
        'ffmpeg', '-v', 'error', '-nostdin', '-ss', str(start), '-i', str(file),
        '-t', str(seconds), '-an', '-vf',
        f'fps={fps},{fit}',
        '-frames:v', str(seconds*fps), '-pix_fmt', 'gray', '-f', 'rawvideo', '-'])
    src = np.frombuffer(video, dtype=np.uint8).reshape(-1, 480, 800)
    if not 1 <= len(src) <= 120:
        raise ValueError('Expected 1..120 frames')
    if silhouette:
        return np.packbits(src < 128, bitorder='big').tobytes()
    # Lock contrast across the clip to avoid brightness pumping.
    low, high = np.percentile(src[:, ::4, ::4], [3, 93])
    bayer = np.array([[0,8,2,10], [12,4,14,6], [3,11,1,9], [15,7,13,5]])
    threshold = np.tile((bayer + .5) / 16, (120, 200))
    prev = 0
    data = bytearray()
    for frame in src:
        gray = np.clip((frame.astype(np.float32)-low) / max(48,high-low), 0, 1)
        tone = gray ** .72 if dark or dark4 else np.sqrt(gray)
        black = tone < threshold + prev
        data.extend(np.packbits(black, bitorder='big').tobytes())
        prev = np.where(black, .035, -.035)
    return bytes(data)


def transfer(port, data, dark=False, dark4=False):
    mode = b"DARK4" if dark4 else b"DARK" if dark else b"VIDEO"
    import serial
    count, tail = divmod(len(data), 48000)
    if tail or not 1 <= count <= (96 if dark4 else 72 if dark else 120):
        raise ValueError('Invalid movie size')
    digest = 2166136261
    for byte in data:
        digest = ((digest ^ byte) * 16777619) & 0xffffffff
    with serial.Serial(port, 115200, timeout=8, write_timeout=5) as s:
        def expect(msg):
            got = s.readline().strip()
            if got != msg:
                raise RuntimeError((msg, got))
        time.sleep(1.8)
        s.reset_input_buffer()
        s.write(mode + b'\n')
        expect(mode + b' 2000000')
        s.baudrate = 2000000
        time.sleep(.25)
        s.write(f'{count}\n'.encode())
        expect(b'SEND')
        for pos in range(0, len(data), 4096):
            s.write(data[pos:pos+4096])
            if s.read(1) != b'K':
                raise RuntimeError(f'No acknowledgement at {pos}')
        expect(f'CHECK {digest:08x}'.encode())
        print('Verified buffer:', len(data), 'bytes', flush=True)
        s.write(b'PLAY\n')
        s.timeout = 55
        expect(b'CLEAR')
        print('Clearing screen', flush=True)
        expect(f'START {count}'.encode())
        print('Playing', count, 'frames', flush=True)
        line = s.readline().decode().strip()
        print(line, flush=True)
        expect(b'VIDEO DONE')
        values = dict(field.split('=') for field in line.split()[1:])
        if int(values['frames']) != count:
            raise RuntimeError('Incomplete playback')
        print('Playback finished and cleared', flush=True)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('file', type=Path)
    ap.add_argument('--start', type=float, default=0)
    ap.add_argument('--seconds', type=int, default=24)
    ap.add_argument('--port', help='Board with MotionLab loaded, e.g. COM5')
    ap.add_argument('--save', type=Path, help='Write packed frames to a new file')
    modes = ap.add_mutually_exclusive_group()
    modes.add_argument('--dark', action='store_true', help='3 fps with deeper shadows and longer drive pulses')
    modes.add_argument('--dark4', action='store_true', help='4 fps, long pulses, two-step reversals')
    ap.add_argument('--silhouette', action='store_true', help='Fit whole image and threshold without dithering')
    args = ap.parse_args()
    frames = convert(args.file, args.start, args.seconds, args.dark, args.silhouette, args.dark4)
    print(len(frames)//48000, 'frames', len(frames), 'bytes', flush=True)
    if args.save:
        with args.save.open('xb') as out:
            out.write(frames)
    if args.port:
        transfer(args.port, frames, args.dark, args.dark4)
