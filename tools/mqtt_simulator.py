#!/usr/bin/env python3
"""
Zero-dependency MQTT 3.1.1 simulator for Smart Home Energy Monitoring System.

Publishes realistic simulated c1..c4 telemetry payloads to
home/energy/<node_id>/c<1..4> so you can test Mosquitto, Telegraf,
InfluxDB, Grafana, and Home Assistant without physical ESP32 hardware.
"""

import argparse
import json
import math
import random
import socket
import struct
import time


def _encode_remaining_length(length: int) -> bytes:
    out = bytearray()
    while True:
        encoded = length % 128
        length //= 128
        if length > 0:
            encoded |= 0x80
        out.append(encoded)
        if length == 0:
            break
    return bytes(out)


def _mqtt_str(text: str) -> bytes:
    raw = text.encode("utf-8")
    return struct.pack("!H", len(raw)) + raw


def build_connect_packet(client_id: str, keepalive: int = 60) -> bytes:
    var_header = _mqtt_str("MQTT") + bytes([0x04, 0x02]) + struct.pack("!H", keepalive)
    payload = _mqtt_str(client_id)
    remaining = var_header + payload
    return bytes([0x10]) + _encode_remaining_length(len(remaining)) + remaining


def build_publish_packet(topic: str, payload: str, retain: bool = True) -> bytes:
    flags = 0x31 if retain else 0x30
    body = _mqtt_str(topic) + payload.encode("utf-8")
    return bytes([flags]) + _encode_remaining_length(len(body)) + body


def main() -> None:
    parser = argparse.ArgumentParser(description="Simulate ESP32 energy node MQTT telemetry.")
    parser.add_argument("--host", default="127.0.0.1", help="MQTT broker host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=1883, help="MQTT broker port (default: 1883)")
    parser.add_argument("--node", default="node1", help="Node ID (default: node1)")
    parser.add_argument("--interval", type=float, default=1.0, help="Publish interval in seconds")
    args = parser.parse_args()

    # Simulated baseline currents (Amps) for 4 circuits
    base_amps = [1.8, 0.45, 4.2, 0.9]
    wh_totals = [0.0, 0.0, 0.0, 0.0]
    v_nominal = 230.0

    sock = socket.create_connection((args.host, args.port), timeout=5)
    sock.sendall(build_connect_packet(f"sim-{args.node}"))
    connack = sock.recv(4)
    if len(connack) < 4 or connack[0] != 0x20 or connack[3] != 0x00:
        raise RuntimeError(f"MQTT CONNACK failed: {connack!r}")

    print(f"Connected to mqtt://{args.host}:{args.port} as sim-{args.node}. Publishing every {args.interval}s (Ctrl+C to stop)...")
    step = 0
    try:
        while True:
            for idx, base in enumerate(base_amps):
                wave = 0.15 * base * math.sin((step + idx * 3) * 0.25)
                noise = random.uniform(-0.03, 0.03)
                irms = max(0.0, round(base + wave + noise, 3))
                apparent_w = round(irms * v_nominal, 1)
                wh_totals[idx] += apparent_w * (args.interval / 3600.0)

                payload = json.dumps({
                    "Irms": irms,
                    "apparent_w": apparent_w,
                    "wh_total": round(wh_totals[idx], 3),
                    "ts": int(time.time()),
                })
                topic = f"home/energy/{args.node}/c{idx + 1}"
                sock.sendall(build_publish_packet(topic, payload))
            step += 1
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("\nStopped simulator.")
    finally:
        sock.close()


if __name__ == "__main__":
    main()
