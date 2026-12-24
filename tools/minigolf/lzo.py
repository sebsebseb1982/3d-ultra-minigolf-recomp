"""Bounded LZO1X decompressor for payloads packed by the original game.

This is a new implementation of the stream format read by ``FUN_00444270`` in
the v1.1 executable; it contains no code from the LZO library.  Every read,
back-reference and output size is checked, which the original does not do.
"""

from __future__ import annotations


class LzoError(ValueError):
    """An LZO1X stream is malformed or does not match its declared size."""


# What preceded the current instruction, which selects the meaning of 0x00-0x0f.
_AFTER_MATCH = 0
_AFTER_SHORT_LITERALS = 1
_AFTER_LITERAL_RUN = 2


def decompress_lzo1x(data: bytes | memoryview, expected_size: int) -> bytes:
    """Decode one whole stream; both input and output sizes must match exactly."""
    source = bytes(data)
    output = bytearray()
    position = 0

    def extended_length(base: int) -> int:
        nonlocal position
        length = base
        while source[position] == 0:
            length += 255
            position += 1
            if length > expected_size:
                raise LzoError("LZO length exceeds the declared output size")
        length += source[position]
        position += 1
        return length

    def copy_literals(length: int) -> None:
        nonlocal position
        if position + length > len(source):
            raise LzoError("Truncated LZO literals")
        if len(output) + length > expected_size:
            raise LzoError("LZO output exceeds its declared size")
        output.extend(source[position : position + length])
        position += length

    def copy_match(distance: int, length: int) -> None:
        start = len(output) - distance
        if start < 0:
            raise LzoError("LZO match points before the output")
        if len(output) + length > expected_size:
            raise LzoError("LZO output exceeds its declared size")
        if distance >= length:
            output.extend(output[start : start + length])
        else:  # An overlapping match repeats the last `distance` bytes.
            pattern = bytes(output[start:])
            output.extend((pattern * (length // distance + 1))[:length])

    try:
        state = _AFTER_MATCH
        if source[0] > 17:
            position = 1
            copy_literals(source[0] - 17)
            # The original treats even 1-3 initial literals as a literal run.
            state = _AFTER_LITERAL_RUN
        while True:
            token = source[position]
            position += 1
            if token < 0x10 and state == _AFTER_MATCH:
                copy_literals((extended_length(15) if token == 0 else token) + 3)
                state = _AFTER_LITERAL_RUN
                continue
            if token < 0x10:
                distance = 1 + (token >> 2) + (source[position] << 2)
                position += 1
                if state == _AFTER_LITERAL_RUN:
                    copy_match(distance + 0x800, 3)
                else:
                    copy_match(distance, 2)
                trailing = token & 3
            elif token >= 0x40:
                distance = 1 + ((token >> 2) & 7) + (source[position] << 3)
                position += 1
                copy_match(distance, (token >> 5) + 1)
                trailing = token & 3
            else:
                near = token >= 0x20
                mask = 0x1F if near else 0x07
                length = (token & mask) or extended_length(mask)
                word = source[position] | source[position + 1] << 8
                position += 2
                distance = word >> 2
                if near:
                    distance += 1
                else:
                    distance += (token & 8) << 11
                    if distance == 0:
                        break  # End-of-stream marker.
                    distance += 0x4000
                copy_match(distance, length + 2)
                trailing = word & 3
            copy_literals(trailing)
            state = _AFTER_SHORT_LITERALS if trailing else _AFTER_MATCH
    except IndexError as error:
        raise LzoError("Truncated LZO stream") from error
    if position != len(source):
        raise LzoError(f"{len(source) - position} byte(s) after the LZO end marker")
    if len(output) != expected_size:
        raise LzoError(
            f"LZO produced {len(output)} bytes, {expected_size} were declared"
        )
    return bytes(output)
