#!/usr/bin/env python3
"""Send shell commands to the firmware over SEGGER RTT (J-Link telnet port 19021).

Usage:
    python tools/rtt_cmd.py "chirp status" "chirp combo 5 3000" --wait 25
    python tools/rtt_cmd.py "chirp log" --wait 3

Starts JLink.exe in the background (SWD link + RTT server), types each command,
prints everything the device sends back, then stops J-Link.
"""
import argparse
import glob
import os
import re
import socket
import subprocess
import sys
import time

ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")


def find_jlink():
    c = sorted(glob.glob(r"C:\Program Files\SEGGER\JLink*\JLink.exe"), reverse=True)
    if not c:
        sys.exit("JLink.exe not found")
    return c[0]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("commands", nargs="*", help="shell commands to run in order")
    ap.add_argument("--wait", type=float, default=5.0, help="seconds to keep listening after the last command")
    ap.add_argument("--gap", type=float, default=0.5, help="seconds between commands")
    ap.add_argument("--speed", type=int, default=4000)
    ap.add_argument("--device", default="NRF54L15_M33")
    a = ap.parse_args()

    jl = subprocess.Popen(
        [find_jlink(), "-device", a.device, "-if", "SWD", "-speed", str(a.speed),
         "-autoconnect", "1", "-NoGui", "1"],
        stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        s = None
        for _ in range(40):
            try:
                s = socket.create_connection(("127.0.0.1", 19021), timeout=1)
                break
            except OSError:
                time.sleep(0.25)
        if s is None:
            sys.exit("could not reach the J-Link RTT server (is the probe connected?)")
        s.settimeout(0.2)

        def pump(seconds):
            end = time.time() + seconds
            while time.time() < end:
                try:
                    d = s.recv(4096)
                    if not d:
                        return
                    txt = ANSI.sub("", d.decode("utf-8", "replace")).replace("\r", "")
                    txt = txt.replace("rtt:~$ ", "")
                    sys.stdout.write(txt)
                    sys.stdout.flush()
                except socket.timeout:
                    pass

        pump(1.0)
        for c in a.commands:
            for ch in c + "\r\n":      # type slowly: RTT input buffers are small
                s.sendall(ch.encode())
                time.sleep(0.01)
            pump(a.gap)
        pump(a.wait)
    finally:
        jl.terminate()
        try:
            jl.wait(5)
        except subprocess.TimeoutExpired:
            jl.kill()


if __name__ == "__main__":
    main()
