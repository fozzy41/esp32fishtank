"""docs/test-vector.json must match what the code produces, and decrypt independently."""

import importlib.util
import json
from pathlib import Path

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

ROOT = Path(__file__).resolve().parents[2]
VECTOR = ROOT / "docs" / "test-vector.json"


def _script():
    spec = importlib.util.spec_from_file_location("make_test_vector", ROOT / "server" / "scripts" / "make_test_vector.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def test_vector_file_is_current():
    assert json.loads(VECTOR.read_text(encoding="utf-8")) == _script().build()


def test_vector_decrypts_and_reassembles():
    d = json.loads(VECTOR.read_text(encoding="utf-8"))
    env = bytes.fromhex(d["envelope_hex"])
    assert env[:3] == b"TP1" and env[3:15] == bytes.fromhex(d["nonce_hex"])
    plain = AESGCM(bytes.fromhex(d["key_hex"])).decrypt(env[3:15], env[15:], b"TP1")
    assert plain.decode("utf-8") == d["plaintext"]
    snap = json.loads(plain)
    assert {"g", "w", "lab", "cal", "todo"} <= set(snap)
    assert d["plaintext_bytes"] < 2048
    chunks = [bytes.fromhex(c) for c in d["ble"]["chunks_hex"]]
    assert all(c[:4] == bytes([4, 3, 2, 1]) for c in chunks)
    assert all(len(c) <= 247 - 3 for c in chunks)
    assert b"".join(c[8:] for c in chunks) == env
