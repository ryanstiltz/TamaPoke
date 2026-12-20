#!/usr/bin/env python3
"""Envia los sprites empaquetados a la SD de la placa por USB.

  python3 tools/send_sd.py                  # envia tools/sdcard/mons/*.bin
  python3 tools/send_sd.py --port /dev/cu.usbmodem101
  python3 tools/send_sd.py --ls             # lista lo que hay en la SD
  python3 tools/send_sd.py --only thumbs    # send just the files matching
  python3 tools/send_sd.py --only furniture # the room's art: Core's room/furniture.bin and every theme's room/decor-*.bin
  python3 tools/send_sd.py --only decor-seaside   # one theme's furniture (fork)
  python3 tools/send_sd.py --pack FILE      # fork: your pack pictures as room/packart.bin
                                            # (tools/gen_room_pack.py; never in the repo)

--only exists because thumbs.bin changes every time the dex grows, and it is
one 415 KB file against ~105 MB of sprites. Without it the only way to fix a
stale gallery was to resend everything.
"""
import argparse
import glob
import os
import sys
import time
import serial

def find_port():
    ports = glob.glob('/dev/cu.usbmodem*')
    if not ports:
        sys.exit("no encuentro la placa (/dev/cu.usbmodem*)")
    return ports[0]

def wait_line(ser, expect, timeout=10):
    end = time.time() + timeout
    while time.time() < end:
        line = ser.readline().decode(errors='replace').strip()
        if not line:
            continue
        print(f"  placa: {line}")
        if line == expect:
            return True
        if line == 'ERR':
            return False
    return False

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port')
    ap.add_argument('--ls', action='store_true')
    ap.add_argument('--only', help='only send files whose name contains this')
    ap.add_argument('--pack', help="fork: send this file as the card's room/packart.bin, and nothing else")
    args = ap.parse_args()

    port = args.port or find_port()
    print(f"puerto {port}")
    ser = serial.Serial(port, 115200, timeout=1)
    time.sleep(1.5)
    ser.reset_input_buffer()

    if args.ls:
        ser.write(b'LS\n')
        wait_line(ser, 'DONE', 5)
        return

    here = os.path.dirname(__file__)
    if args.pack:
        if not os.path.isfile(args.pack):
            sys.exit(f"no file {args.pack}")
        send(ser, [(args.pack, 'room/packart.bin')])
        return
    files = sorted(glob.glob(os.path.join(here, 'sdcard', 'mons', '*.bin')))
    # fork: the room's furniture art lives on the card too (room/furniture.bin)
    files += sorted(glob.glob(os.path.join(here, 'sdcard', 'room', '*.bin')))
    if not files:
        sys.exit("no hay .bin; ejecuta antes tools/pack_pmd.py")
    if args.only:
        # fork: "furniture" means all of the room's art, Core's file and each theme's
        files = [f for f in files if args.only in os.path.basename(f)
                 or (args.only == 'furniture' and os.path.basename(f).startswith('decor-'))]
        if not files:
            sys.exit(f"nothing matches --only {args.only}")
        print(f"--only {args.only}: {len(files)} file(s)")

    send(ser, [(f, f"{os.path.basename(os.path.dirname(f))}/{os.path.basename(f)}") for f in files])


def send(ser, files):
    for path, name in files:
        size = os.path.getsize(path)
        print(f"-> {name} ({size/1024:.0f} KB)")
        ser.write(f"PUT {name} {size}\n".encode())
        if not wait_line(ser, 'OK', 5):
            print("   la placa no acepto el PUT, sigo con el siguiente")
            continue
        t0 = time.time()
        ok = True
        with open(path, 'rb') as f:
            while chunk := f.read(2048):
                ser.write(chunk)
                # espera el ack '#' del bloque
                ack = ''
                while ack not in ('#', 'ERR'):
                    ack = ser.readline().decode(errors='replace').strip()
                    if ack == '':
                        ok = False
                        break
                if not ok or ack == 'ERR':
                    ok = False
                    break
        if ok and wait_line(ser, 'DONE', 30):
            kbs = size / 1024 / max(0.01, time.time() - t0)
            print(f"   ok ({kbs:.0f} KB/s)")
        else:
            print("   fallo la transferencia")
    print("listo")

if __name__ == '__main__':
    main()
