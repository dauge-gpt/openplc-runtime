# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 Autonomy®

"""RuntimeManager restarts plc_main in safe mode after a watchdog fault exit."""

# pylint: disable=protected-access,redefined-outer-name

import hashlib
import shutil
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import MagicMock

import pytest

from webserver import runtimemanager as rm


class _ExitedProcess(subprocess.Popen):
    """Popen stand-in for a process that already exited with a given code."""

    def __init__(self, code: int | None) -> None:  # pylint: disable=super-init-not-called
        self._code = code
        self._child_created = False
        self.returncode = code

    def poll(self) -> int | None:
        return self._code


@pytest.fixture
def manager(monkeypatch: pytest.MonkeyPatch) -> rm.RuntimeManager:
    mgr = rm.RuntimeManager("/bin/false", "/tmp/x.sock", "/tmp/y.sock")
    monkeypatch.setattr(mgr, "_safe_stop_log_server", MagicMock())
    monkeypatch.setattr(mgr, "_safe_close_runtime_socket", MagicMock())
    monkeypatch.setattr(mgr, "_start_runtime_process", MagicMock())
    return mgr


def test_exit_code_constant_matches_runtime() -> None:
    header_path = Path(__file__).resolve().parents[3] / "core/src/plc_app/task_policy.h"
    with open(header_path, encoding="utf-8") as header_file:
        header = header_file.read()
    assert f"#define PLC_EXIT_WATCHDOG_FAULT {rm.RUNTIME_EXIT_WATCHDOG_FAULT}" in header
    boot_header = header_path.with_name("plc_boot.h").read_text(encoding="utf-8")
    assert f"#define PLC_EXIT_MANAGED_EXEC_UNVERIFIED {rm.RUNTIME_EXIT_MANAGED_EXEC_UNVERIFIED}" in boot_header


def test_watchdog_fault_restarts_in_safe_mode_on_first_exit(manager: rm.RuntimeManager) -> None:
    manager.process = _ExitedProcess(rm.RUNTIME_EXIT_WATCHDOG_FAULT)
    manager._handle_runtime_exit()
    manager._start_runtime_process.assert_called_once_with(safe_mode=True, after_fault=True)
    assert manager._safe_mode is True
    assert manager._crash_times == []


def test_other_exit_restarts_normally(manager: rm.RuntimeManager) -> None:
    manager.process = _ExitedProcess(1)
    manager._handle_runtime_exit()
    manager._start_runtime_process.assert_called_once_with(safe_mode=False)
    assert manager._safe_mode is False


def test_safe_mode_sticks_after_a_later_crash(manager: rm.RuntimeManager) -> None:
    manager.process = _ExitedProcess(rm.RUNTIME_EXIT_WATCHDOG_FAULT)
    manager._handle_runtime_exit()
    manager.process = _ExitedProcess(-9)
    manager._handle_runtime_exit()
    manager._start_runtime_process.assert_called_with(safe_mode=True)


def test_upload_clears_safe_mode(manager: rm.RuntimeManager) -> None:
    manager.process = _ExitedProcess(rm.RUNTIME_EXIT_WATCHDOG_FAULT)
    manager._handle_runtime_exit()
    manager.reset_crash_tracking()
    manager.process = _ExitedProcess(1)
    manager._handle_runtime_exit()
    manager._start_runtime_process.assert_called_with(safe_mode=False)


def test_rapid_crashes_still_enter_safe_mode_without_fault_flag(manager: rm.RuntimeManager) -> None:
    for _ in range(rm.MAX_RAPID_CRASHES):
        manager.process = _ExitedProcess(-11)
        manager._handle_runtime_exit()
    manager._start_runtime_process.assert_called_with(safe_mode=True)
    assert manager._safe_mode is True


def test_start_runtime_process_passes_fault_flag(monkeypatch: pytest.MonkeyPatch) -> None:
    mgr = rm.RuntimeManager("/opt/plc_main", "/tmp/x.sock", "/tmp/y.sock")
    monkeypatch.setattr(mgr, "_safe_start_log_server", MagicMock())
    monkeypatch.setattr(mgr, "_safe_connect_runtime_socket", MagicMock())
    monkeypatch.setattr(rm.time, "sleep", lambda _s: None)
    popen = MagicMock()
    monkeypatch.setattr(rm.subprocess, "Popen", popen)

    mgr._start_runtime_process(safe_mode=True, after_fault=True)
    assert popen.call_args.args[0] == ["/opt/plc_main", "--safe-mode", "--fault"]

    mgr._start_runtime_process(safe_mode=True)
    assert popen.call_args.args[0] == ["/opt/plc_main", "--safe-mode"]


def test_managed_manager_spawns_locked_on_start_and_restarts(tmp_path, monkeypatch) -> None:
    mgr = rm.RuntimeManager("/opt/plc_main", str(tmp_path / "command"), str(tmp_path / "log"),
                            managed_boot=True)
    search = MagicMock()
    monkeypatch.setattr(mgr, "find_running_process", search)
    monkeypatch.setattr(mgr, "_safe_start_log_server", MagicMock())
    monkeypatch.setattr(mgr, "_connect_runtime_socket_when_ready", MagicMock())
    monkeypatch.setattr(mgr.monitor_thread, "is_alive", lambda: True)
    launch = MagicMock()
    monkeypatch.setattr(mgr, "_launch_managed_runtime", launch)

    mgr.start()
    search.assert_not_called()
    launch.assert_called_once_with(["/opt/plc_main", "--vx-managed-boot"])

    mgr._start_runtime_process(safe_mode=True, after_fault=True)
    assert launch.call_args.args[0] == ["/opt/plc_main", "--vx-managed-boot", "--safe-mode", "--fault"]


def test_managed_manager_refuses_start_without_sending_it(monkeypatch) -> None:
    mgr = rm.RuntimeManager("/opt/plc_main", "/tmp/x.sock", "/tmp/y.sock", managed_boot=True)
    send = MagicMock()
    monkeypatch.setattr(mgr.runtime_socket, "send_and_receive", send)

    assert mgr.start_plc() == rm.MANAGED_BOOT_START_REFUSAL
    send.assert_not_called()


@pytest.mark.skipif(sys.platform != "linux", reason="requires Linux procfs")
def test_managed_launch_executes_the_verified_inode_after_path_replacement(tmp_path, monkeypatch):
    executable = tmp_path / "plc_main"
    replacement = tmp_path / "different_core"
    shutil.copy2("/bin/true", executable)
    shutil.copy2("/bin/false", replacement)
    digest = hashlib.sha256(executable.read_bytes()).hexdigest()
    mgr = rm.RuntimeManager(str(executable), "/tmp/x.sock", "/tmp/y.sock",
                            managed_boot=True, plc_main_sha256=digest)
    monkeypatch.setattr(rm.os, "fstatvfs", lambda fd: SimpleNamespace(f_flag=rm.os.ST_RDONLY))
    native_popen = subprocess.Popen

    def replace_executable(cmd, *, executable, pass_fds):
        replacement.replace(tmp_path / "plc_main")
        return native_popen(cmd, executable=executable, pass_fds=pass_fds)

    monkeypatch.setattr(rm.subprocess, "Popen", replace_executable)
    process = mgr._launch_managed_runtime([str(executable), "--vx-managed-boot"])
    assert process.wait(timeout=5) == 0
    with pytest.raises(rm.ManagedExecutableError, match="release SHA-256"):
        mgr._launch_managed_runtime([str(executable), "--vx-managed-boot"])


@pytest.mark.skipif(sys.platform != "linux", reason="requires Linux procfs")
def test_managed_executable_refusal_latches_without_restart_or_socket_use(tmp_path, monkeypatch):
    executable = tmp_path / "plc_main"
    shutil.copy2("/bin/true", executable)
    mgr = rm.RuntimeManager(str(executable), str(tmp_path / "command"), str(tmp_path / "log"),
                            managed_boot=True, plc_main_sha256="0" * 64)
    monkeypatch.setattr(rm.os, "fstatvfs", lambda fd: SimpleNamespace(f_flag=rm.os.ST_RDONLY))
    monkeypatch.setattr(mgr, "_safe_start_log_server", MagicMock())
    monkeypatch.setattr(mgr, "_safe_stop_log_server", MagicMock())
    monkeypatch.setattr(mgr, "_connect_runtime_socket_when_ready", MagicMock())
    popen = MagicMock()
    monkeypatch.setattr(rm.subprocess, "Popen", popen)

    mgr.start()
    mgr.start()
    mgr._start_runtime_process(safe_mode=True, after_fault=True)
    assert mgr.process is None and not mgr.running
    assert not mgr.monitor_thread.is_alive()
    mgr._safe_start_log_server.assert_called_once()
    mgr._safe_stop_log_server.assert_called_once()
    mgr._connect_runtime_socket_when_ready.assert_not_called()
    popen.assert_not_called()


def test_native_identity_refusal_is_never_restarted(manager, monkeypatch):
    monkeypatch.setattr(manager, "managed_boot", True)
    manager.process = _ExitedProcess(rm.RUNTIME_EXIT_MANAGED_EXEC_UNVERIFIED)
    manager.running = True

    manager._handle_runtime_exit()
    assert manager.process is None and not manager.running
    manager._start_runtime_process.assert_not_called()
    assert manager._crash_times == []


@pytest.mark.skipif(sys.platform != "linux", reason="requires Linux procfs")
def test_managed_launch_rejects_a_core_owned_on_writable_mount(tmp_path):
    executable = tmp_path / "plc_main"
    shutil.copy2("/bin/true", executable)
    executable.chmod(0o555)
    digest = hashlib.sha256(executable.read_bytes()).hexdigest()
    mgr = rm.RuntimeManager(str(executable), "/tmp/x.sock", "/tmp/y.sock",
                            managed_boot=True, plc_main_sha256=digest)
    with pytest.raises(rm.ManagedExecutableError, match="immutable to the service user"):
        mgr._launch_managed_runtime([str(executable), "--vx-managed-boot"])
