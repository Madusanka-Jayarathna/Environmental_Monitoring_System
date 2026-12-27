import struct
import sys
from datetime import datetime, timezone


def analyzePcap(path):
    with open(path, "rb") as f:
        magic = f.read(4)
        if magic in (b"\xd4\xc3\xb2\xa1", b"\x4d\x3c\xb2\xa1"):
            endian = "<"
        elif magic in (b"\xa1\xb2\xc3\xd4", b"\xa1\xb2\x3c\x4d"):
            endian = ">"
        else:
            raise ValueError(f"Unsupported file format (magic: {magic.hex()})")

        isNano = magic in (b"\x4d\x3c\xb2\xa1", b"\xa1\xb2\x3c\x4d")
        fracDiv = 1e9 if isNano else 1e6

        f.read(12)  # version_major, version_minor, thiszone, sigfigs
        snaplen, = struct.unpack(endian + "I", f.read(4))
        f.read(4)   # network (linktype)

        packets = 0
        truncated = 0
        inclTotal = 0
        origTotal = 0
        firstTs = None
        lastTs = None

        while True:
            hdr = f.read(16)
            if len(hdr) < 16:
                break

            tsSec, tsFrac, inclLen, origLen = struct.unpack(endian + "IIII", hdr)
            ts = tsSec + tsFrac / fracDiv

            if firstTs is None:
                firstTs = ts
            lastTs = ts

            packets += 1
            inclTotal += inclLen
            origTotal += origLen
            if inclLen < origLen:
                truncated += 1

            f.seek(inclLen, 1)

    print(f"packets={packets} snaplen={snaplen} truncated={truncated}")
    print(f"incl_len total={inclTotal} bytes | orig_len total={origTotal} bytes")

    if firstTs is not None and lastTs is not None:
        startIso = datetime.fromtimestamp(firstTs, timezone.utc).isoformat()
        endIso = datetime.fromtimestamp(lastTs, timezone.utc).isoformat()
        duration = lastTs - firstTs
        print(f"Start:    {startIso}")
        print(f"End:      {endIso}")
        print(f"Duration: {duration:.3f} sec")
    else:
        print("Start:    N/A")
        print("End:      N/A")
        print("Duration: 0.000 sec")


def main():
    if len(sys.argv) != 2:
        print(f"Usage: python3 {sys.argv[0]} <file>.pcap", file=sys.stderr)
        sys.exit(1)

    analyzePcap(sys.argv[1])


if __name__ == "__main__":
    main()
