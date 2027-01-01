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


def send(port, raw, rates=False, peak=False, native=False, group=None):
    import serial
    count, data = pack(raw)
    if group is not None and group not in (1,2,3,4):
        raise ValueError('Invalid group')
    if sum((rates,peak,native,group is not None))>1:
        raise ValueError('Select one benchmark')
    peak = peak or native or group is not None
    if (rates or peak) and (count%24 or count>576):
        raise ValueError('Benchmark needs 1..24 whole seconds')
    command = b'NATIVE' if native else b'PEAK' if peak else b'RATES' if rates else b'REEL'
    if group is not None:
        command += str(group).encode()
    print(command.decode(),count,len(data),flush=True)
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
        if rates or peak:
            s.timeout=150
            def read(prefix):
                line=s.readline().decode().strip()
                print(line,flush=True)
                if not line.startswith(prefix):
                    raise RuntimeError(f'Expected {prefix}')
                return line
            if peak:
                for test,(ticks,limit) in enumerate(((4,4),(3,5),(2,7),(5,3)),1):
                    if group is not None and group!=test:
                        continue
                    header=f'PASS {test} width={192 if native else 640} ticks={ticks} limit={limit}'
                    expect(header.encode())
                    print(header,flush=True)
                    line=read(f'PEAK id={test} ')
                    info=dict(item.split('=') for item in line.split()[1:])
                    shown=int(info['frames'])
                    if int(info['input'])!=count or not 0<=shown<=count:
                        raise RuntimeError('Invalid measurement')
                    print(f"{1e6*shown/int(info['us']):.3f} completed FPS",flush=True)
                expect(command+b' DONE')
                print(command.decode(),'DONE',flush=True)
                return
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
    modes=ap.add_mutually_exclusive_group()
    modes.add_argument('--rates',action='store_true',help='Benchmark 8/9/10 FPS on up to 24 seconds')
    modes.add_argument('--peak',action='store_true',help='Unpaced benchmark on up to 12 seconds')
    modes.add_argument('--native',action='store_true',help='Same benchmark in a centered 192x144 window')
    modes.add_argument('--group',type=int,choices=(1,2,3,4),help='Run one 640x480 peak profile')
    args=ap.parse_args()
    pixels=subprocess.check_output(['ffmpeg','-v','error','-nostdin','-i',str(args.file),
        '-an','-vf','fps=24,scale=192:144:force_original_aspect_ratio=decrease,'
        'pad=192:144:(ow-iw)/2:(oh-ih)/2:white,format=gray',
        '-frames:v','288' if args.peak or args.native or args.group else '576' if args.rates else '5400',
        '-pix_fmt','gray','-f','rawvideo','-'])
    raw=np.packbits(np.frombuffer(pixels,dtype=np.uint8)<128).tobytes()
    if args.rates or args.peak or args.native or args.group:
        raw=raw[:len(raw)//(24*FRAME)*(24*FRAME)]
    if args.port:
        send(args.port,raw,args.rates,args.peak,args.native,args.group)
    else:
        count,data=pack(raw)
        print(count,'slots',len(data),'bytes')
