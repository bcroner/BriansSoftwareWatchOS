#!/usr/bin/env python3
"""Send companion messages to the watch, standing in for the phone.

  companion_send.py notify "MESSAGES: SOPHIE" "Lunch at 12:30?"
  companion_send.py time                     # this computer's clock and UTC offset
  companion_send.py hr 72
  companion_send.py activity 480 26 11       # kcal, exercise minutes, stand hours
  companion_send.py demo                     # made-up data, until Ctrl-C
"""
import argparse
import math
import socket
import time


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=5555)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("notify")
    p.add_argument("title")
    p.add_argument("body")
    sub.add_parser("time")
    sub.add_parser("hr").add_argument("bpm", type=int)
    p = sub.add_parser("activity")
    for name in ("kcal", "minutes", "hours"):
        p.add_argument(name, type=int)
    sub.add_parser("demo")
    a = ap.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    def send(text):
        sock.sendto(text.encode(), (a.host, a.port))
        print("sent:", text)

    def send_time():
        send(f"@TIME|{int(time.time())}|{time.localtime().tm_gmtoff // 60}")

    if a.cmd == "notify":
        send(f"{a.title.replace('|', '/')}|{a.body}")
    elif a.cmd == "time":
        send_time()
    elif a.cmd == "hr":
        send(f"@HR|{a.bpm}")
    elif a.cmd == "activity":
        send(f"@ACT|{a.kcal}|{a.minutes}|{a.hours}")
    else:
        send_time()
        send("@ACT|480|26|11")
        send("MESSAGES: SOPHIE|Lunch at 12:30 PM?")
        try:
            for i in range(10**9):
                send(f"@HR|{72 + round(6 * math.sin(i / 4))}")
                time.sleep(2)
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
