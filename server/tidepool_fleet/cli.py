"""`fleet` command line."""

from __future__ import annotations

import argparse
import asyncio
import json
import logging
import sys
from datetime import datetime

from . import __version__
from .config import ConfigError, load_config
from .crypto import generate_key_hex
from .state import set_ota_window

DEFAULT_CONFIG = "config.yaml"


def _setup_logging(verbose: bool) -> None:
    logging.basicConfig(
        level=logging.DEBUG if verbose else logging.INFO,
        format="%(asctime)s %(levelname)-7s %(name)s: %(message)s",
    )
    # Third-party chatter.
    for noisy in ("bleak", "caldav", "niquests", "urllib3", "aiohttp.access"):
        logging.getLogger(noisy).setLevel(logging.WARNING)


def cmd_keygen(_args: argparse.Namespace) -> int:
    key = generate_key_hex()
    print(key)
    print(
        "\nPut it in config.yaml as   fleet_key: \"" + key + "\"\n"
        "and in every display's src/secrets.h as   #define FLEET_KEY \"" + key + "\"",
        file=sys.stderr,
    )
    return 0


def cmd_run(args: argparse.Namespace) -> int:
    from .app import FleetServer

    cfg = load_config(args.config)
    _setup_logging(args.verbose)
    logging.getLogger(__name__).info("tidepool-fleet %s starting", __version__)
    asyncio.run(FleetServer(cfg).run())
    return 0


def cmd_snapshot(args: argparse.Namespace) -> int:
    from .app import snapshot_once

    cfg = load_config(args.config)
    _setup_logging(args.verbose)
    snap, sources = asyncio.run(snapshot_once(cfg))
    for s in sources:
        if s.state.error:
            print(f"warning: {s.name}: {s.state.error}", file=sys.stderr)
    print(snap.json.decode("utf-8") if args.compact else json.dumps(snap.data, indent=2, ensure_ascii=False))
    print(f"({len(snap.json)} bytes JSON, {len(snap.envelope)} bytes envelope)", file=sys.stderr)
    return 0


def cmd_ota(args: argparse.Namespace) -> int:
    cfg = load_config(args.config)
    until = set_ota_window(cfg.state_file, args.minutes)
    if until:
        when = datetime.fromtimestamp(until, cfg.tz).strftime("%H:%M:%S %Z")
        print(f"OTA window open until {when} (ota={until}). Written to {cfg.state_file}")
    else:
        print(f"OTA window cleared. Written to {cfg.state_file}")
    print("A running server picks this up within a few seconds.")
    return 0


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="fleet", description="Tidepool fleet server")
    p.add_argument("--version", action="version", version=f"%(prog)s {__version__}")
    sub = p.add_subparsers(dest="command", required=True)

    def with_config(sp: argparse.ArgumentParser) -> None:
        sp.add_argument("-c", "--config", default=DEFAULT_CONFIG, help="path to config.yaml")
        sp.add_argument("-v", "--verbose", action="store_true", help="debug logging")

    sp = sub.add_parser("run", help="run the server")
    with_config(sp)
    sp.set_defaults(func=cmd_run)

    sp = sub.add_parser("keygen", help="print a new random fleet key (64 hex)")
    sp.set_defaults(func=cmd_keygen)

    sp = sub.add_parser("snapshot", help="fetch every source once and print the plaintext JSON")
    with_config(sp)
    sp.add_argument("--compact", action="store_true", help="one line, as sent to displays")
    sp.set_defaults(func=cmd_snapshot)

    sp = sub.add_parser("ota", help="ask displays to keep Wi-Fi on for OTA updates")
    with_config(sp)
    sp.add_argument("--minutes", type=float, default=15, help="window length; 0 clears it (default 15)")
    sp.set_defaults(func=cmd_ota)
    return p


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return int(args.func(args) or 0)
    except ConfigError as exc:
        print(f"config error: {exc}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 130
