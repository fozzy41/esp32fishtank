import json
from pathlib import Path

import pytest

FIXTURES = Path(__file__).parent / "fixtures"

#: 2025-11-28 12:30:00 America/New_York, the "now" used by the fixtures.
NOW = 1764351000


@pytest.fixture
def fixture_json():
    def load(name: str):
        return json.loads((FIXTURES / name).read_text(encoding="utf-8"))

    return load


@pytest.fixture
def fixture_text():
    def load(name: str) -> str:
        return (FIXTURES / name).read_text(encoding="utf-8")

    return load
