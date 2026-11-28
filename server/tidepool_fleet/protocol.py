"""Constants from docs/protocol.md (v1)."""

SERVICE_UUID = "7d1a0001-5c3b-4f2a-9e57-1d0c7a7e7001"
SNAPSHOT_CHAR_UUID = "7d1a0002-5c3b-4f2a-9e57-1d0c7a7e7001"
STATUS_CHAR_UUID = "7d1a0003-5c3b-4f2a-9e57-1d0c7a7e7001"

MAGIC = b"TP1"
AAD = b"TP1"
NONCE_LEN = 12
TAG_LEN = 16
KEY_LEN = 32
MAX_ENVELOPE = 16384
MAX_JSON = 12 * 1024

CHUNK_HEADER_LEN = 8
ATT_OVERHEAD = 3
MIN_CHUNK_PAYLOAD = 20

MAX_SGV = 40
MAX_ITEMS = 8
MAX_CAL = 8
MAX_TODO = 8

DIRECTIONS = (
    "DoubleUp",
    "SingleUp",
    "FortyFiveUp",
    "Flat",
    "FortyFiveDown",
    "SingleDown",
    "DoubleDown",
    "NONE",
)
