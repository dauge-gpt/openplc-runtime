# SPDX-License-Identifier: GPL-3.0-only

"""Native service settings read before starting the PLC and the HTTPS server."""

from dataclasses import dataclass
from ipaddress import ip_address
import os
from pathlib import Path
import re
import ssl
import sys


DEFAULT_API_PORT = 8443


@dataclass(frozen=True)
class Deployment:
    plc_main_path: str
    plc_socket: str
    log_socket: str
    api_address: str
    api_port: int
    tls_context: ssl.SSLContext | None
    managed_boot: bool
    plc_main_sha256: str | None


def _absolute_file(variable: str, value: str) -> Path:
    path = Path(value)
    if not path.is_absolute() or not path.is_file():
        raise ValueError(f"{variable} must name an existing absolute file path")
    return path


def _tls_context() -> ssl.SSLContext | None:
    cert = os.environ.get("OPENPLC_API_TLS_CERT")
    key = os.environ.get("OPENPLC_API_TLS_KEY")
    if cert is None and key is None:
        return None
    if cert is None or key is None:
        raise ValueError("OPENPLC_API_TLS_CERT and OPENPLC_API_TLS_KEY must be set together")

    cert_path = _absolute_file("OPENPLC_API_TLS_CERT", cert)
    key_path = _absolute_file("OPENPLC_API_TLS_KEY", key)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    try:
        context.load_cert_chain(cert_path, key_path, password="")
    except OSError as exc:
        raise ValueError("Could not load the configured OpenPLC API TLS identity") from exc
    return context


def read_deployment(runtime_dir: Path) -> Deployment:
    if not runtime_dir.is_absolute():
        raise ValueError("OPENPLC_RUNTIME_DIR must be an absolute directory")
    plc_socket = str(runtime_dir / "plc_runtime.socket")
    log_socket = str(runtime_dir / "log_runtime.socket")
    if sys.platform == "linux" and max(len(os.fsencode(plc_socket)), len(os.fsencode(log_socket))) > 107:
        raise ValueError("OPENPLC_RUNTIME_DIR is too long for Linux Unix socket paths")

    plc_main = "./build/plc_main"
    configured_main = os.environ.get("OPENPLC_PLC_MAIN_PATH")
    if configured_main is not None:
        path = _absolute_file("OPENPLC_PLC_MAIN_PATH", configured_main)
        if not os.access(path, os.X_OK):
            raise ValueError("OPENPLC_PLC_MAIN_PATH must be executable")
        plc_main = str(path)

    try:
        api_address = str(ip_address(os.environ.get("OPENPLC_API_BIND_ADDRESS", "0.0.0.0")))
    except ValueError as exc:
        raise ValueError("OPENPLC_API_BIND_ADDRESS must be an IPv4 or IPv6 address") from exc
    configured_port = os.environ.get("OPENPLC_API_PORT", str(DEFAULT_API_PORT))
    if not (configured_port.isascii() and configured_port.isdecimal()
            and len(configured_port) <= 5 and 1 <= int(configured_port) <= 65535):
        raise ValueError("OPENPLC_API_PORT must be a decimal port between 1 and 65535")

    managed_boot = os.environ.get("OPENPLC_VX_MANAGED_BOOT", "0")
    if managed_boot not in {"0", "1"}:
        raise ValueError("OPENPLC_VX_MANAGED_BOOT must be 0 or 1")
    plc_main_sha256 = None
    if managed_boot == "1":
        if sys.platform != "linux":
            raise ValueError("OPENPLC_VX_MANAGED_BOOT requires Linux procfs")
        if configured_main is None:
            raise ValueError("OPENPLC_VX_MANAGED_BOOT requires OPENPLC_PLC_MAIN_PATH")
        plc_main_sha256 = os.environ.get("OPENPLC_PLC_MAIN_SHA256", "")
        if not re.fullmatch(r"[0-9a-f]{64}", plc_main_sha256):
            raise ValueError("OPENPLC_PLC_MAIN_SHA256 must be the managed release's lowercase SHA-256")

    return Deployment(
        plc_main, plc_socket, log_socket, api_address, int(configured_port), _tls_context(),
        managed_boot == "1", plc_main_sha256,
    )
