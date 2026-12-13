#!/usr/bin/env python3
"""wpa_supplicant ctrl-interface helper (run with sudo on the board).
Client binds a local DGRAM address so supplicant can reply -- wpa_cli does the same.
"""
import socket, sys, time, os

SOCK = "/run/wpa_supplicant/wlan0"
CLIENT = "/tmp/wpa_ctrl_%d_%d" % (os.getpid(), int(time.time()))

def make_socket():
    s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    try:
        os.unlink(CLIENT)
    except OSError:
        pass
    s.bind(CLIENT)
    s.connect(SOCK)
    s.settimeout(3)
    return s

def talk(cmd, s=None):
    own = s is None
    if own:
        s = make_socket()
    s.sendall(cmd.encode())
    buf = b""
    try:
        while True:
            part = s.recv(65536)
            buf += part
            if len(part) < 65536:
                break
    except socket.timeout:
        pass
    if own:
        s.close()
    return buf.decode(errors="replace")

def main():
    action = sys.argv[1] if len(sys.argv) > 1 else "status"
    if action == "status":
        print(talk("STATUS"))
    elif action == "list":
        print(talk("LIST_NETWORKS"))
    elif action == "scan":
        talk("SCAN")
        time.sleep(6)
        print("--- SCAN_RESULTS ---")
        print(talk("SCAN_RESULTS"))
    elif action == "select":
        ssid = sys.argv[2]
        s = make_socket()
        nets = talk("LIST_NETWORKS", s)
        nid = None
        for line in nets.splitlines():
            parts = line.split("\t")
            if len(parts) >= 2 and parts[1].strip('"') == ssid:
                nid = parts[0]
                break
        print("networks:\n" + nets)
        if nid is None:
            print("SSID_NOT_FOUND")
            s.close()
            return 1
        print("SELECT_NETWORK", nid, "->", talk("SELECT_NETWORK " + nid, s).strip(), flush=True)
        connected = False
        for i in range(20):
            time.sleep(2)
            st = talk("STATUS", s)
            cur = ""
            ip = ""
            for ln in st.splitlines():
                if ln.startswith("ssid="):
                    cur = ln.split("=", 1)[1]
                elif ln.startswith("ip_address="):
                    ip = ln.split("=", 1)[1]
            print("wait %2ds ssid=%s ip=%s" % ((i + 1) * 2, cur, ip), flush=True)
            if cur == ssid:
                print("CONNECTED")
                print(st, flush=True)
                connected = True
                break
        s.close()
        return 0 if connected else 2
    return 0

if __name__ == "__main__":
    sys.exit(main())
