"""A virtual Xbox 360 pad (ViGEmBus + vgamepad) for driving the game while testing.

  python pad.py serve                  keeps the pad connected; listens on 127.0.0.1:47811
  python pad.py <command...>           sends one command to the server, e.g.
      press A [ms]                     tap a button (A B X Y LB RB START BACK UP DOWN LEFT RIGHT LS RS GUIDE)
      hold RT 0.8 3000                 hold a trigger (LT/RT, 0..1) for ms
      stick L 0.0 1.0 2000             hold a stick (L/R, x y in -1..1) for ms
      drive 0.7 0.0 3000               throttle + steering for ms (RT and left stick x)
      reset                            everything released
"""
import socket
import sys
import time

PORT = 47811

BUTTONS = {
    "A": "XUSB_GAMEPAD_A", "B": "XUSB_GAMEPAD_B", "X": "XUSB_GAMEPAD_X", "Y": "XUSB_GAMEPAD_Y",
    "LB": "XUSB_GAMEPAD_LEFT_SHOULDER", "RB": "XUSB_GAMEPAD_RIGHT_SHOULDER",
    "START": "XUSB_GAMEPAD_START", "BACK": "XUSB_GAMEPAD_BACK", "GUIDE": "XUSB_GAMEPAD_GUIDE",
    "UP": "XUSB_GAMEPAD_DPAD_UP", "DOWN": "XUSB_GAMEPAD_DPAD_DOWN",
    "LEFT": "XUSB_GAMEPAD_DPAD_LEFT", "RIGHT": "XUSB_GAMEPAD_DPAD_RIGHT",
    "LS": "XUSB_GAMEPAD_LEFT_THUMB", "RS": "XUSB_GAMEPAD_RIGHT_THUMB",
}


def run(pad, vg, words):
    cmd = words[0].lower()
    if cmd == "press":
        b = getattr(vg.XUSB_BUTTON, BUTTONS[words[1].upper()])
        ms = int(words[2]) if len(words) > 2 else 120
        pad.press_button(button=b); pad.update(); time.sleep(ms / 1000)
        pad.release_button(button=b); pad.update()
    elif cmd == "hold":
        v, ms = float(words[2]), int(words[3])
        (pad.left_trigger_float if words[1].upper() == "LT" else pad.right_trigger_float)(value_float=v)
        pad.update(); time.sleep(ms / 1000)
        (pad.left_trigger_float if words[1].upper() == "LT" else pad.right_trigger_float)(value_float=0.0)
        pad.update()
    elif cmd == "stick":
        x, y, ms = float(words[2]), float(words[3]), int(words[4])
        f = pad.left_joystick_float if words[1].upper() == "L" else pad.right_joystick_float
        f(x_value_float=x, y_value_float=y); pad.update(); time.sleep(ms / 1000)
        f(x_value_float=0.0, y_value_float=0.0); pad.update()
    elif cmd == "drive":
        t, s, ms = float(words[1]), float(words[2]), int(words[3])
        pad.right_trigger_float(value_float=t); pad.left_joystick_float(x_value_float=s, y_value_float=0.0)
        pad.update(); time.sleep(ms / 1000)
        pad.right_trigger_float(value_float=0.0); pad.left_joystick_float(x_value_float=0.0, y_value_float=0.0)
        pad.update()
    elif cmd == "set":   # throttle, brake, steer: held until the next set (or reset), for the autopilot
        t, b, st = float(words[1]), float(words[2]), float(words[3])
        pad.right_trigger_float(value_float=t); pad.left_trigger_float(value_float=b)
        pad.left_joystick_float(x_value_float=st, y_value_float=0.0); pad.update()
    elif cmd == "reset":
        pad.reset(); pad.update()
    else:
        return "unknown command"
    return "ok"


class Locked:
    """The pad, with every call under one lock: commands run side by side (LB held while a stick moves)."""
    def __init__(self, pad):
        import threading
        self._pad, self._lock = pad, threading.Lock()

    def __getattr__(self, name):
        f = getattr(self._pad, name)
        def call(*a, **k):
            with self._lock:
                return f(*a, **k)
        return call


def serve():
    import threading
    import vgamepad as vg
    pad = Locked(vg.VX360Gamepad())
    pad.update()
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(8)
    print("virtual pad connected; listening", flush=True)

    def one(c):
        with c:
            line = c.recv(1024).decode().strip()
            try:
                reply = run(pad, vg, line.split())
            except Exception as e:  # a bad command shouldn't take the pad away
                reply = f"error: {e}"
            c.sendall(reply.encode())

    while True:
        c, _ = srv.accept()
        threading.Thread(target=one, args=(c,), daemon=True).start()


def send(words):
    with socket.create_connection(("127.0.0.1", PORT), timeout=60) as c:
        c.sendall(" ".join(words).encode())
        print(c.recv(1024).decode())


if __name__ == "__main__":
    if sys.argv[1:] == ["serve"]:
        serve()
    else:
        send(sys.argv[1:])
