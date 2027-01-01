"""Play a 192x144 monochrome clip against a 24 fps clock."""
import argparse
import re
import subprocess
import time
from pathlib import Path

FRAME = 3456


def pack(raw):
    count, tail = divmod(len(raw), FRAME)
    if tail or not 1 <= count <= 5400:
        raise ValueError("Expected 1..5400 frames")
    # Only 00 and FF consume a repeat count. Runs stop at frame boundaries.
    runs = re.compile(rb'\x00{1,256}|\xff{1,256}')
    def encode(m):
        return bytes((m[0][0], len(m[0])-1))
    data = b''.join(runs.sub(encode, raw[i:i+FRAME]) for i in range(0,len(raw),FRAME))
    if len(data)>6800000:
        raise ValueError("Packed movie too large for PSRAM")
    return count, data


def send(port, raw, rates=False):
    import serial
    count, data = pack(raw)
    if rates and (count%24 or count>576):
        raise ValueError('Rates needs 1..24 whole seconds')
    command = b'RATES' if rates else b'REEL'
    print('REEL',count,len(data),flush=True)
    digest = 2166136261
    for byte in data:
        digest = ((digest ^ byte)*16777619)&0xffffffff
    with serial.Serial(port,115200,timeout=10,write_timeout=5) as s:
        def expect(line):
            got = s.readline().strip()
            if got != line:
                raise RuntimeError((line,got))
        s.dtr=False
        s.rts=True
        time.sleep(.15)
        s.reset_input_buffer()
        s.rts=False
        time.sleep(1.8)
        s.reset_input_buffer()
        s.write(command+b'\n')
        expect(command+b' 2000000')
        s.baudrate=2000000
        time.sleep(.25)
        s.write(f'{count}\n{len(data)}\n'.encode())
        expect(b'SEND')
        for i in range(0,len(data),4096):
            s.write(data[i:i+4096])
            if s.read(1)!=b'K':
                raise RuntimeError(f'Transfer error at {i}')
        expect(f'CHECK {digest:08x}'.encode())
        s.write(b'PLAY\n')
        s.timeout=60
        expect(b'CLEAR')
        print('Verified, clearing',flush=True)
        if rates:
            s.timeout=100
            def read(prefix):
                line=s.readline().decode().strip()
                print(line,flush=True)
                if not line.startswith(prefix):
                    raise RuntimeError(f'Expected {prefix}')
                return line
            read('PROBE ')
            for fps in (8,9,10):
                read(f'RATE {fps} ')
                line=read(f'MEASURE fps={fps} ')
                values=dict(v.split('=') for v in line.split()[1:])
                if int(values['frames'])!=count//24*fps:
                    raise RuntimeError('Incomplete measurement')
            expect(b'RATES DONE')
            print('RATES DONE',flush=True)
            return
        expect(f'START {count}'.encode())
        print('START',count,flush=True)
        while True:
            line=s.readline().decode().strip()
            print(line,flush=True)
            if not line.startswith('SCAN '):
                break
        if not line.startswith('RESULT '):
            raise RuntimeError('No playback result')
        expect(b'REEL DONE')
        fields=dict(item.split('=') for item in line.split()[1:])
        print('Complete, measured FPS',int(fields['frames'])*1e6/int(fields['us']))


if __name__=='__main__':
    import numpy as np
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('file',type=Path)
    ap.add_argument('--port')
    ap.add_argument('--rates',action='store_true',help='Benchmark 8/9/10 FPS on up to 24 seconds')
    args=ap.parse_args()
    pixels=subprocess.check_output(['ffmpeg','-v','error','-nostdin','-i',str(args.file),
        '-an','-vf','fps=24,scale=192:144:force_original_aspect_ratio=decrease,'
        'pad=192:144:(ow-iw)/2:(oh-ih)/2:white,format=gray',
        '-frames:v','576' if args.rates else '5400','-pix_fmt','gray','-f','rawvideo','-'])
    raw=np.packbits(np.frombuffer(pixels,dtype=np.uint8)<128).tobytes()
    if args.rates:
        raw=raw[:len(raw)//(24*FRAME)*(24*FRAME)]
    if args.port:
        send(args.port,raw,args.rates)
    else:
        count,data=pack(raw)
        print(count,'slots',len(data),'bytes')
