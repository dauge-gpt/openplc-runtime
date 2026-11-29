# SPDX-License-Identifier: GPL-3.0-only

"""Exercise the managed boot policy through the real native command socket."""

import errno
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time

import pytest


@pytest.mark.parametrize("boot_case", ["no-vpp", "invalid-vpp", "watchdog"])
def test_native_managed_boot_stays_stopped(boot_case):
    repo = Path(__file__).resolve().parents[3]
    executable = Path(os.environ.get("OPENPLC_TEST_NATIVE_CORE", repo / "build/plc_main"))
    if not executable.is_file():
        pytest.skip("build plc_main for the native boot test")
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM):
            pass
    except OSError as exc:
        if exc.errno in {errno.EPERM, errno.EACCES, errno.EAFNOSUPPORT}:
            pytest.skip(f"AF_UNIX unavailable: {exc}")
        raise

    # Keep socket paths short even when pytest's temporary base path is long.
    with tempfile.TemporaryDirectory(prefix="vx-boot-") as scratch:
        location = Path(scratch)
        if boot_case == "invalid-vpp":
            (location / "vpp_plugins.conf").write_text("invalid VPP setup\n", encoding="utf-8")
        if boot_case == "watchdog":
            (location / "watchdog_fault").write_text("test watchdog fault\n", encoding="utf-8")
        command_path = location / "plc_runtime.socket"
        command = [str(executable.resolve()), "--vx-managed-boot"]
        environment = {**os.environ, "OPENPLC_RUNTIME_DIR": str(location)}
        with subprocess.Popen(command, cwd=location, env=environment,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as core:
            try:
                with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
                    client.settimeout(2)
                    deadline = time.monotonic() + 5
                    while True:
                        try:
                            client.connect(str(command_path))
                            break
                        except (FileNotFoundError, ConnectionRefusedError):
                            if core.poll() is not None or time.monotonic() >= deadline:
                                raise
                            time.sleep(0.05)
                    with client.makefile("rb") as replies:
                        client.sendall(b"STATUS\nSTART\nSTATUS\n")
                        assert replies.readline() == b"STATUS:STOPPED\n"
                        assert replies.readline() == b"START:ERROR_MANAGED_BOOT_LOCKED\n"
                        assert replies.readline() == b"STATUS:STOPPED\n"
            finally:
                core.terminate()
                try:
                    core.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    core.kill()
                    raise
