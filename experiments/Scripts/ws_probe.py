#!/usr/bin/env python3
"""Live WebSocket probe for verifying Phase B5 real-time telemetry & alerts."""

import argparse
import asyncio
import json
import sys
import websockets


async def probe(uri: str) -> None:
    print(f"Connecting to {uri} ...")
    async with websockets.connect(uri) as ws:
        print("Connected! Waiting for live readings/events (Ctrl+C to exit)...\n")
        async for raw_msg in ws:
            try:
                print(json.dumps(json.loads(raw_msg), indent=2))
            except json.JSONDecodeError:
                print(raw_msg)


def main() -> None:
    parser = argparse.ArgumentParser(description="WebSocket live feed probe")
    parser.add_argument("--url", default="ws://localhost:8000/ws")
    args = parser.parse_args()
    try:
        asyncio.run(probe(args.url))
    except KeyboardInterrupt:
        print("\nDisconnected.")
        sys.exit(0)


if __name__ == "__main__":
    main()
