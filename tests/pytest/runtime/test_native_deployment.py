# SPDX-License-Identifier: GPL-3.0-only

import os
from pathlib import Path
import ssl
import sys
import tempfile
import unittest
from unittest.mock import patch

from webserver.credentials import CertGen
from webserver.deployment import read_deployment


class NativeDeploymentTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="openplc-paths-")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)

    def test_upstream_defaults(self):
        with patch.dict(os.environ, {}, clear=True):
            settings = read_deployment(Path("/run/runtime"))
        self.assertEqual(settings.plc_main_path, "./build/plc_main")
        self.assertEqual(settings.plc_socket, "/run/runtime/plc_runtime.socket")
        self.assertEqual(settings.log_socket, "/run/runtime/log_runtime.socket")
        self.assertEqual(settings.api_address, "0.0.0.0")
        self.assertEqual(settings.api_port, 8443)
        self.assertIsNone(settings.tls_context)
        self.assertFalse(settings.managed_boot)
        self.assertIsNone(settings.plc_main_sha256)

    def test_explicit_http_and_process_settings(self):
        main_program = self.directory / "plc_main"
        main_program.touch(mode=0o755)
        with patch.dict(os.environ, {
            "OPENPLC_PLC_MAIN_PATH": str(main_program),
            "OPENPLC_API_BIND_ADDRESS": "127.0.0.1",
            "OPENPLC_API_PORT": "9443",
        }, clear=True):
            settings = read_deployment(self.directory)
        self.assertEqual(settings.plc_main_path, str(main_program))
        self.assertEqual(settings.plc_socket, str(self.directory / "plc_runtime.socket"))
        self.assertEqual(settings.log_socket, str(self.directory / "log_runtime.socket"))
        self.assertEqual(settings.api_address, "127.0.0.1")
        self.assertEqual(settings.api_port, 9443)

    @unittest.skipUnless(sys.platform == "linux", "managed native boot requires Linux")
    def test_managed_boot_requires_an_explicit_release_digest(self):
        executable = self.directory / "plc_main"
        executable.touch(mode=0o755)
        env = {"OPENPLC_VX_MANAGED_BOOT": "1", "OPENPLC_PLC_MAIN_PATH": str(executable)}
        with patch.dict(os.environ, {"OPENPLC_VX_MANAGED_BOOT": "1"}, clear=True):
            with self.assertRaisesRegex(ValueError, "OPENPLC_PLC_MAIN_PATH"):
                read_deployment(self.directory)
        for digest in ("", "A" * 64, "a" * 63):
            with self.subTest(digest=digest), patch.dict(
                os.environ, {**env, "OPENPLC_PLC_MAIN_SHA256": digest}, clear=True
            ):
                with self.assertRaisesRegex(ValueError, "OPENPLC_PLC_MAIN_SHA256"):
                    read_deployment(self.directory)
        with patch.dict(os.environ, {**env, "OPENPLC_PLC_MAIN_SHA256": "a" * 64}, clear=True):
            settings = read_deployment(self.directory)
        self.assertTrue(settings.managed_boot)
        self.assertEqual(settings.plc_main_sha256, "a" * 64)

    def test_rejects_invalid_network_and_executable_inputs(self):
        for key, value in [
            ("OPENPLC_API_PORT", "0"),
            ("OPENPLC_API_PORT", "65536"),
            ("OPENPLC_API_PORT", "https"),
            ("OPENPLC_API_BIND_ADDRESS", "https://localhost"),
            ("OPENPLC_PLC_MAIN_PATH", "./build/plc_main"),
            ("OPENPLC_VX_MANAGED_BOOT", "true"),
            ("OPENPLC_VX_MANAGED_BOOT", ""),
        ]:
            with self.subTest(key=key, value=value), patch.dict(os.environ, {key: value}, clear=True):
                with self.assertRaisesRegex(ValueError, key):
                    read_deployment(self.directory)
        with self.assertRaisesRegex(ValueError, "absolute directory"):
            read_deployment(Path("relative"))
        if sys.platform == "linux":
            with self.assertRaisesRegex(ValueError, "too long"):
                read_deployment(self.directory / ("x" * 108))

    def test_loads_provisioned_certificate_and_never_replaces_it(self):
        cert = self.directory / "site.crt"
        key = self.directory / "site.key"
        CertGen(hostname="localhost", ip_addresses=["127.0.0.1"]).generate_self_signed_cert(cert, key)
        identity = (cert.read_bytes(), key.read_bytes())
        env = {"OPENPLC_API_TLS_CERT": str(cert), "OPENPLC_API_TLS_KEY": str(key)}
        with patch.dict(os.environ, env, clear=True):
            settings = read_deployment(self.directory)
            self.assertIsInstance(settings.tls_context, ssl.SSLContext)
            self.assertEqual(settings.tls_context.protocol, ssl.PROTOCOL_TLS_SERVER)
        self.assertEqual((cert.read_bytes(), key.read_bytes()), identity)

    def test_rejects_partial_or_invalid_tls_configuration(self):
        cert, key = (self.directory / name for name in ("tls.crt", "tls.key"))
        cert.write_text("invalid PEM")
        key.write_text("invalid PEM")
        with patch.dict(os.environ, {"OPENPLC_API_TLS_CERT": str(cert)}, clear=True):
            with self.assertRaisesRegex(ValueError, "must be set together"):
                read_deployment(self.directory)
        env = {"OPENPLC_API_TLS_CERT": str(cert), "OPENPLC_API_TLS_KEY": str(key)}
        with patch.dict(os.environ, env, clear=True):
            with self.assertRaisesRegex(ValueError, "Could not load"):
                read_deployment(self.directory)
