"""Envelope sealing/opening (AES-256-GCM) and BLE chunking.

Envelope layout (docs/protocol.md):

    "TP1" | nonce (12) | ciphertext (n) | tag (16)      AAD = b"TP1"

Chunk layout:

    [u32 message id LE][u16 index LE][u16 count LE][data ...]
"""

from __future__ import annotations

import os
import secrets
import struct

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

from .protocol import (
    AAD,
    ATT_OVERHEAD,
    CHUNK_HEADER_LEN,
    KEY_LEN,
    MAGIC,
    MAX_ENVELOPE,
    MIN_CHUNK_PAYLOAD,
    NONCE_LEN,
    TAG_LEN,
)

_HEADER = struct.Struct("<IHH")


class EnvelopeError(ValueError):
    """Raised when an envelope is malformed or fails authentication."""


def generate_key_hex() -> str:
    """Return a fresh random fleet key as 64 lowercase hex characters."""
    return secrets.token_hex(KEY_LEN)


def parse_key(key_hex: str) -> bytes:
    """Parse a 64-hex-character fleet key into 32 bytes."""
    key_hex = key_hex.strip()
    if len(key_hex) != KEY_LEN * 2:
        raise ValueError(f"fleet_key must be {KEY_LEN * 2} hex characters, got {len(key_hex)}")
    try:
        return bytes.fromhex(key_hex)
    except ValueError as exc:
        raise ValueError("fleet_key must contain only hex characters") from exc


def seal(key: bytes, plaintext: bytes, nonce: bytes | None = None) -> bytes:
    """Encrypt ``plaintext`` into a TP1 envelope. A random nonce is used unless given."""
    if nonce is None:
        nonce = os.urandom(NONCE_LEN)
    if len(nonce) != NONCE_LEN:
        raise ValueError("nonce must be 12 bytes")
    ct_and_tag = AESGCM(key).encrypt(nonce, plaintext, AAD)
    envelope = MAGIC + nonce + ct_and_tag
    if len(envelope) > MAX_ENVELOPE:
        raise EnvelopeError(f"envelope is {len(envelope)} bytes, max {MAX_ENVELOPE}")
    return envelope


def open_envelope(key: bytes, envelope: bytes) -> bytes:
    """Verify and decrypt a TP1 envelope; return the plaintext."""
    if len(envelope) < len(MAGIC) + NONCE_LEN + TAG_LEN:
        raise EnvelopeError("envelope too short")
    if envelope[: len(MAGIC)] != MAGIC:
        raise EnvelopeError("bad magic")
    nonce = envelope[len(MAGIC) : len(MAGIC) + NONCE_LEN]
    try:
        return AESGCM(key).decrypt(nonce, envelope[len(MAGIC) + NONCE_LEN :], AAD)
    except Exception as exc:  # cryptography raises InvalidTag
        raise EnvelopeError("authentication failed (wrong key or corrupted data)") from exc


def chunk_payload_size(mtu: int) -> int:
    """Data bytes per chunk for a given ATT MTU: MTU - 3 - 8, but at least 20."""
    return max(MIN_CHUNK_PAYLOAD, mtu - ATT_OVERHEAD - CHUNK_HEADER_LEN)


def make_chunks(envelope: bytes, message_id: int, mtu: int) -> list[bytes]:
    """Split an envelope into BLE writes with the 8-byte chunk header."""
    size = chunk_payload_size(mtu)
    count = max(1, -(-len(envelope) // size))
    if count > 0xFFFF:
        raise ValueError("too many chunks")
    mid = message_id & 0xFFFFFFFF
    return [
        _HEADER.pack(mid, i, count) + envelope[i * size : (i + 1) * size] for i in range(count)
    ]


def parse_chunk_header(chunk: bytes) -> tuple[int, int, int, bytes]:
    """Return (message id, index, count, data) for one chunk."""
    if len(chunk) < CHUNK_HEADER_LEN:
        raise ValueError("chunk too short")
    mid, idx, count = _HEADER.unpack_from(chunk)
    return mid, idx, count, chunk[CHUNK_HEADER_LEN:]
