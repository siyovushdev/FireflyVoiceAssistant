import argparse
import math
import struct
import sys
import time


def original(i):
    return i * 1001 % 65536 - 32768


def interpolated(i):
    # Absolute output index, independently of IPC frame boundaries.
    left, fraction = divmod(i * 880, 1000)
    a, b = (10000 * math.tanh(original(k) / 10000) for k in (left, left + 1))
    return round((a * (1000 - fraction) + b * fraction) / 1000)


parser = argparse.ArgumentParser()
parser.add_argument('--model')
parser.add_argument('--cutoff')
parser.add_argument('--window')
parser.add_argument('--retry', action='store_true')
args = parser.parse_args()
if args.model == 'startup-failure':
    sys.exit(1)
sys.stdout.buffer.write(b'R')
sys.stdout.buffer.flush()
frame = 0
while True:
    cmd = sys.stdin.buffer.read(1)
    if not cmd:
        break
    if args.model == 'hang':
        time.sleep(30)
    if cmd == b'R':
        frame = 0
        reply = b'R'
    else:
        data = sys.stdin.buffer.read(1024)
        if len(data) != 1024:
            sys.exit(1)
        if args.model == 'disconnect':
            sys.exit(1)
        reply = b'X' if args.model == 'malformed' else b'W'
        if args.model in ('interpolation', 'interpolation-confirmed'):
            pcm = struct.unpack('<512h', data)
            if frame == 0 and pcm[0] == 0:
                # A one-sample pulse peaks only in the original stream.
                sys.stdout.buffer.write(b'W' if pcm[1] == 16384 else b'N')
                sys.stdout.buffer.flush()
                continue
            if frame == 0:
                sample = original if pcm[1] == original(1) else interpolated
                if args.retry != (sample is original and args.model == 'interpolation-confirmed'):
                    sys.exit('Retry must run only on original PCM with confirmation enabled')
            if any(value != sample(frame * 512 + i) for i, value in enumerate(pcm)):
                sys.exit(f'Incorrect {sample.__name__} PCM in frame {frame}')
            frame += 1
            # Only the slower stream emits a ninth frame in eight input blocks.
            reply = b'W' if sample is interpolated and frame == 9 else b'N'
    sys.stdout.buffer.write(reply)
    sys.stdout.buffer.flush()
