# SPDX-License-Identifier: GPL-3.0-only

"""Exercise the managed boot policy through the real native command socket."""

import errno
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

import pytest

from webserver.runtimemanager import RUNTIME_EXIT_MANAGED_EXEC_UNVERIFIED


@pytest.fixture
def native_executable():
    if sys.platform != "linux":
        pytest.skip("managed native boot requires Linux procfs")
    repo = Path(__file__).resolve().parents[3]
    executable = Path(os.environ.get("OPENPLC_TEST_NATIVE_CORE", repo / "build/plc_main"))
    if not executable.is_file():
        pytest.skip("build plc_main for the native boot test")
    return executable.resolve()


def test_native_managed_boot_rejects_a_mismatched_descriptor(native_executable, tmp_path):
    other = tmp_path / "not-the-running-core"
    other.touch()
    with other.open("rb") as opened:
        fd = opened.fileno()
        process = subprocess.run(
            [str(native_executable), "--vx-managed-boot", f"--vx-verified-exec-fd={fd}"],
            cwd=tmp_path, pass_fds=(fd,), capture_output=True, timeout=5, check=False,
        )
    assert process.returncode == RUNTIME_EXIT_MANAGED_EXEC_UNVERIFIED
    assert b"executable descriptor does not match /proc/self/exe" in process.stderr


@pytest.mark.parametrize("boot_case", ["no-vpp", "invalid-vpp", "watchdog"])
def test_native_managed_boot_stays_stopped(boot_case, native_executable):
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
        environment = {**os.environ, "OPENPLC_RUNTIME_DIR": str(location)}
        with native_executable.open("rb") as opened:
            fd = opened.fileno()
            command = [str(native_executable), "--vx-managed-boot", f"--vx-verified-exec-fd={fd}"]
            process = subprocess.Popen(command, executable=f"/proc/self/fd/{fd}", pass_fds=(fd,),
                                       cwd=location, env=environment,
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        with process as core:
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
