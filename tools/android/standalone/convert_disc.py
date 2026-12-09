"""Bridge the Android document picker and the shared RVZ/WIA decoder.

The installer owns the input descriptor, the temporary ISO, and verification.
The worker asks for byte ranges (R), sends ISO bytes (W), then reports done (D)
or a user-facing decoder error (E). Messages use big-endian integers.
"""
import lzma
import struct
import sys

from rvz2iso import Bad, convert_image


def main():
    library, file_size, expected_size = sys.argv[1:]
    source, destination = sys.stdin.buffer, sys.stdout.buffer

    def read_at(offset, size):
        destination.write(struct.pack(">cQI", b"R", offset, size))
        destination.flush()
        return source.read(size)

    def write(data):
        view = memoryview(data)
        for offset in range(0, len(view), 1 << 20):
            block = view[offset:offset + (1 << 20)]
            destination.write(struct.pack(">cI", b"W", len(block)))
            destination.write(block)
        destination.flush()

    try:
        convert_image(read_at, int(file_size), write, expected_size=int(expected_size),
                      zstd_library=library, max_buffer=64 << 20)
    except (Bad, lzma.LZMAError, ValueError, OSError, EOFError, struct.error, MemoryError) as error:
        message = str(error) if isinstance(error, Bad) else "could not decode the compressed blocks"
        data = message.encode("utf-8")
        destination.write(struct.pack(">cI", b"E", len(data)))
        destination.write(data)
        destination.flush()
        return 1
    destination.write(b"D")
    destination.flush()
    return 0


if __name__ == "__main__":
    sys.exit(main())
