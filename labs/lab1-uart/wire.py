"""Parse genuine guest case frames and readable UART observations."""
import re

INJECTION = b"RUART"
ORDERED = b"UART ordered text: abc XYZ 0123456789\n"
LONG_LINE = b"UART flush line: abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789\n"
LONG = LONG_LINE * 128
CASE_IDS = ("uart.tx.single", "uart.tx.ordered", "uart.tx.long", "uart.rx.empty",
            "uart.rx.once", "uart.rx.ordered")
RUN_NONCE = "0123456789abcdef0123456789abcdef"


def unframe_records(stream: bytes) -> bytes:
    """Remove internal lifecycle envelopes while retaining UART data."""
    marker = b"\x1eOSLAB1:"
    output = bytearray()
    cursor = 0
    while True:
        start = stream.find(marker, cursor)
        if start < 0:
            output.extend(stream[cursor:])
            return bytes(output)
        output.extend(stream[cursor:start])
        end = stream.find(b"\x1f", start + len(marker))
        if end < 0:
            raise ValueError("structured UART lifecycle frame is unterminated")
        cursor = end + 1


def step(name: str, action: str, message: str) -> bytes:
    return f"[OSLAB TEST CASE {name}][STEP {action}] {message}\n".encode()


def session_steps() -> list[dict[str, str]]:
    return [{"expect": step("uart.rx.once" if i == 0 else "uart.rx.ordered", "ready", f"IN{i}").decode(),
             "send_hex": bytes([byte]).hex()} for i, byte in enumerate(INJECTION)]


def decode(data: bytes, injected: bytes) -> list[dict]:
    """Validate frames, then extract actual payloads for independent assertions.

    Firmware boot text may precede the first case. Every subsequent byte must
    belong to the six ordered frames. A guest PASS cannot override bad data.
    """
    start_prefix = b"========== OSLAB TEST CASE "
    first = data.find(start_prefix)
    if first < 0:
        raise ValueError("UART workload: missing guest START")
    wire = data[first:]
    bodies = {}
    for name in CASE_IDS:
        begin = start_prefix + name.encode() + b" START ==========\n"
        if not wire.startswith(begin):
            raise ValueError(f"{name}: missing, reordered or duplicate guest START")
        wire = wire[len(begin):]
        ending = re.search(rb"========== OSLAB TEST CASE ([a-z0-9.]+) END RESULT: (PASS|FAIL) ==========\n", wire)
        if ending is None or ending[1] != name.encode():
            raise ValueError(f"{name}: missing or mismatched guest END")
        body = wire[:ending.start()]
        if start_prefix in body:
            raise ValueError(f"{name}: nested or duplicate guest frame")
        if ending[2] != b"PASS":
            raise ValueError(f"{name}: guest reported FAIL")
        bodies[name] = body
        wire = wire[ending.end():]
    if wire:
        raise ValueError("UART workload: extra bytes after final guest END")
    if injected != INJECTION:
        raise ValueError("host injection differs from the public text fixture")

    def payload(name, intro, suffix=b""):
        body = bodies[name]
        prefix = step(name, "send", intro)
        if not body.startswith(prefix) or suffix and not body.endswith(suffix):
            raise ValueError(f"{name}: missing send/flush observation")
        return body[len(prefix):len(body)-len(suffix) if suffix else None]

    single = payload(CASE_IDS[0], "one character follows", b"\n")
    ordered = payload(CASE_IDS[1], "ordered text follows")
    long = payload(CASE_IDS[2], "128 complete text lines follow",
                   step(CASE_IDS[2], "flush", "transmission complete"))

    def poll(value: bytes) -> dict:
        if value == b"NONE":
            return {"available": False, "before": 165, "after": 165}
        if len(value) == 8 and value.startswith(b"CHAR '") and value.endswith(b"'") and 32 <= value[6] <= 126:
            return {"available": True, "before": 165, "after": value[6]}
        raise ValueError("RX observation must be NONE or a received printable character")

    def polls(name, action, body):
        prefix = f"[OSLAB TEST CASE {name}][STEP {action}] ".encode()
        lines = body.splitlines(keepends=True)
        if any(not line.startswith(prefix) or not line.endswith(b"\n") for line in lines):
            raise ValueError(f"{name}: malformed polling observation")
        return [poll(line[len(prefix):-1]) for line in lines]

    empty = polls(CASE_IDS[3], "empty-poll", bodies[CASE_IDS[3]])
    groups = []
    for i in range(5):
        name = CASE_IDS[4] if i == 0 else CASE_IDS[5]
        body = bodies[name]
        ready = step(name, "ready", f"IN{i}")
        if not body.startswith(ready):
            raise ValueError(f"{name}: missing readiness handshake IN{i}")
        lines = body[len(ready):].splitlines(keepends=True)
        if len(lines) < 2:
            raise ValueError(f"{name}: missing receive/empty observations")
        got = polls(name, "received", lines[0])[0]
        after = polls(name, "consumed-once", lines[1])[0]
        groups.append([got, after])
        bodies[name] = b"".join(lines[2:])
    if bodies[CASE_IDS[4]] or bodies[CASE_IDS[5]]:
        raise ValueError("RX stage: extra polling observations")
    return [
        {"id": CASE_IDS[0], "evidence": {"captured_hex": single.hex()}},
        {"id": CASE_IDS[1], "evidence": {"captured_hex": ordered.hex()}},
        {"id": CASE_IDS[2], "evidence": {"captured_length": len(long), "pattern_matches": long == LONG}},
        {"id": CASE_IDS[3], "evidence": {"injected_hex": "", "polls": empty}},
        {"id": CASE_IDS[4], "evidence": {"injected_hex": injected[:1].hex(), "polls": groups[0]}},
        {"id": CASE_IDS[5], "evidence": {"injected_hex": injected[1:].hex(), "polls": sum(groups[1:], [])}},
    ]
