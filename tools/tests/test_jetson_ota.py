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

    def test_flash_without_terminal_or_confirmation(self):
        import json

        with patch("sys.argv", ["jetson_ota.py", "flash"]), \
                patch("sys.stdin.isatty", return_value=False), \
                patch.object(jetson_ota, "revision", return_value="abcdef01"), \
                patch("shutil.which", return_value="pio"), \
                patch("builtins.input", side_effect=AssertionError("unexpected prompt")), \
                patch("getpass.getpass", return_value="test"), \
                patch("pathlib.Path.read_text", side_effect=[
                    r'-DWIFI_AP_PASS=\"test\" -DOTA_PASSWORD=\"test\"', "tool", "remote"]), \
                patch("pathlib.Path.read_bytes", return_value=b"\xe9test"), \
                patch("subprocess.run") as run:
            run.return_value.returncode = 0
            self.assertEqual(jetson_ota.main(), 0)
            build, upload = run.call_args_list
            self.assertEqual(build.args[0], ["pio", "run", "-e", "esp32dev-ota-ap"])
            self.assertEqual(upload.args[0][0], "ssh")
            self.assertEqual(json.loads(upload.kwargs["input"])["mode"], "flash")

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

class AuthTest(unittest.TestCase):
    def test_empty_auth_only(self):
        import hashlib
        for result in (b"OK", b"Authentication Failed", TimeoutError()):
            with patch.object(remote.socket, "socket") as factory, patch.object(
                    remote, "probe") as check, patch.object(remote.time, "sleep"):
                sock = factory.return_value.__enter__.return_value
                sock.recv.side_effect = [b"AUTH " + b"a"*32, result]
                if result == b"OK":
                    remote.authenticate("192.168.4.2", "dummy")
                    check.assert_called_once()
                else:
                    with self.assertRaises((RuntimeError, TimeoutError)):
                        remote.authenticate("192.168.4.2", "dummy")
                    check.assert_not_called()
                factory.assert_called_once_with(remote.socket.AF_INET, remote.socket.SOCK_DGRAM)
                sent = [c.args[0] for c in sock.send.call_args_list]
                self.assertEqual(sent[0], b"0 0 0 " + b"0"*32 + b"\n")
                cmd, nonce, digest = sent[1].split()
                self.assertEqual(cmd, b"200")
                key = hashlib.md5(b"dummy").hexdigest().encode()
                self.assertEqual(digest, hashlib.md5(key+b":"+b"a"*32+b":"+nonce).hexdigest().encode())
                self.assertEqual(sent[2:], [b"999\n"] if isinstance(result, TimeoutError) else [])
