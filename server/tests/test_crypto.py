import struct

import pytest

from tidepool_fleet.crypto import (
    EnvelopeError,
    chunk_payload_size,
    generate_key_hex,
    make_chunks,
    open_envelope,
    parse_chunk_header,
    parse_key,
    seal,
)
from tidepool_fleet.protocol import MAGIC, NONCE_LEN, TAG_LEN

KEY = parse_key("00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff")


def test_envelope_round_trip():
    plaintext = b'{"v":1,"seq":1764351234567}'
    env = seal(KEY, plaintext)
    assert env[:3] == MAGIC == b"TP1"
    assert len(env) == 3 + NONCE_LEN + len(plaintext) + TAG_LEN
    assert open_envelope(KEY, env) == plaintext


def test_fixed_nonce_is_deterministic_and_random_nonce_is_not():
    nonce = bytes(range(12))
    assert seal(KEY, b"x", nonce) == seal(KEY, b"x", nonce)
    assert seal(KEY, b"x")[3:15] != seal(KEY, b"x")[3:15]
    assert seal(KEY, b"x", nonce)[3:15] == nonce


def test_aad_is_tp1():
    """The tag must cover AAD "TP1": decrypting with other AAD fails."""
    from cryptography.exceptions import InvalidTag
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM

    env = seal(KEY, b"hello", bytes(12))
    assert AESGCM(KEY).decrypt(env[3:15], env[15:], b"TP1") == b"hello"
    with pytest.raises(InvalidTag):
        AESGCM(KEY).decrypt(env[3:15], env[15:], None)


@pytest.mark.parametrize("mutate", ["magic", "nonce", "cipher", "tag"])
def test_tampering_is_rejected(mutate):
    env = bytearray(seal(KEY, b"some snapshot json"))
    pos = {"magic": 0, "nonce": 5, "cipher": 16, "tag": len(env) - 1}[mutate]
    env[pos] ^= 0x01
    with pytest.raises(EnvelopeError):
        open_envelope(KEY, bytes(env))


def test_wrong_key_is_rejected():
    env = seal(KEY, b"data")
    with pytest.raises(EnvelopeError):
        open_envelope(parse_key(generate_key_hex()), env)


def test_parse_key_validation():
    assert len(parse_key(generate_key_hex())) == 32
    with pytest.raises(ValueError):
        parse_key("abcd")
    with pytest.raises(ValueError):
        parse_key("zz" * 32)


class Reassembler:
    """Reference reassembler, written from docs/protocol.md like the display's.

    Chunks of the current message id are collected; a chunk with a new message
    id discards any partial message. Returns the envelope when complete.
    """

    def __init__(self) -> None:
        self.mid: int | None = None
        self.count = 0
        self.parts: dict[int, bytes] = {}

    def feed(self, chunk: bytes) -> bytes | None:
        assert len(chunk) >= 8
        mid, idx, count = struct.unpack_from("<IHH", chunk, 0)
        if mid != self.mid:
            self.mid, self.count, self.parts = mid, count, {}
        if count != self.count or idx >= count:
            return None
        self.parts[idx] = chunk[8:]
        if len(self.parts) == self.count:
            return b"".join(self.parts[i] for i in range(self.count))
        return None


@pytest.mark.parametrize("mtu", [23, 27, 100, 185, 247, 512, 517])
@pytest.mark.parametrize("size", [31, 200, 1000, 4096, 16384])
def test_chunking_round_trip(mtu, size):
    envelope = bytes((i * 7) & 0xFF for i in range(size))
    chunks = make_chunks(envelope, 0x01020304, mtu)
    per = chunk_payload_size(mtu)
    assert per == max(20, mtu - 3 - 8)
    assert len(chunks) == -(-size // per)
    for i, c in enumerate(chunks):
        mid, idx, count, data = parse_chunk_header(c)
        assert (mid, idx, count) == (0x01020304, i, len(chunks))
        assert len(c) <= 8 + per
        assert c[:4] == bytes([4, 3, 2, 1])  # little-endian message id
    r = Reassembler()
    results = [r.feed(c) for c in chunks]
    assert results[-1] == envelope
    assert all(x is None for x in results[:-1])


def test_chunk_fits_att_write_for_large_mtu():
    chunks = make_chunks(bytes(5000), 7, 247)
    assert max(len(c) for c in chunks) == 247 - 3


def test_new_message_id_discards_partial():
    old = make_chunks(bytes([1]) * 1000, 1, 100)
    new = make_chunks(bytes([2]) * 1000, 2, 100)
    r = Reassembler()
    for c in old[:-1]:
        assert r.feed(c) is None
    out = None
    for c in new:
        out = r.feed(c)
    assert out == bytes([2]) * 1000
    assert r.feed(old[-1]) is None  # a late chunk of the old message starts over, never completes


def test_envelope_decrypts_after_chunked_transfer():
    payload = b'{"v":1,"seq":1}' * 50
    env = seal(KEY, payload)
    r = Reassembler()
    out = None
    for c in make_chunks(env, 99, 185):
        out = r.feed(c)
    assert open_envelope(KEY, out) == payload
