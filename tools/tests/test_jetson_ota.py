import unittest
from unittest.mock import patch

from tools import jetson_ota, jetson_ota_remote as remote


class OtaTest(unittest.TestCase):
    def test_probe_never_authenticates_or_listens(self):
        for response in (b"AUTH " + b"a"*32, b"OK", TimeoutError()):
            with self.subTest(response=response), patch.object(remote.socket, "socket") as factory:
                udp = factory.return_value.__enter__.return_value
                udp.recv.side_effect = [response]
                if response == b"OK":
                    with self.assertRaises(RuntimeError):
                        remote.probe("192.168.4.2")
                elif isinstance(response, TimeoutError):
                    with self.assertRaises(TimeoutError):
                        remote.probe("192.168.4.2")
                else:
                    remote.probe("192.168.4.2")
                self.assertEqual([c.args[0] for c in udp.send.call_args_list],
                                 [b"0 0 0 " + b"0"*32 + b"\n", b"999\n"])
                udp.listen.assert_not_called()

    def test_flash_requires_terminal(self):
        with patch("sys.argv", ["jetson_ota.py", "flash"]), patch("sys.stdin.isatty", return_value=False), \
                patch("subprocess.run") as run, patch("sys.stderr"):
            with self.assertRaises(SystemExit):
                jetson_ota.main()
            run.assert_not_called()

    def test_hash_mismatch_blocks_upload(self):
        with self.assertRaisesRegex(RuntimeError, "SHA-256"):
            remote.upload({"image": "YWJj", "sha256": "invalid"}, "127.0.0.1")

class RevisionTest(unittest.TestCase):
    def test_dirty_or_behind(self):
        for replies in ([" M src/main.cpp"], ["", "old", "new"]):
            with patch("subprocess.check_output", side_effect=replies):
                with self.assertRaises(RuntimeError):
                    jetson_ota.revision(".")

    def test_clean_descendant(self):
        with patch("subprocess.check_output", side_effect=["", "base", "base", "head"]):
            self.assertEqual(jetson_ota.revision("."), "head")

    def test_build_offline(self):
        with patch("sys.argv", ["jetson_ota.py", "build"]), patch.object(
                jetson_ota, "revision", return_value="abcdef01"), patch(
                "pathlib.Path.read_bytes", return_value=b"\xe9"), patch(
                "subprocess.run") as run, patch("getpass.getpass") as password:
            self.assertEqual(jetson_ota.main(), 0)
            run.assert_called_once()
            self.assertIn("esp32dev-ota-ap", run.call_args.args[0])
            password.assert_not_called()
