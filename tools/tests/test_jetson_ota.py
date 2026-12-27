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


class TrialTest(unittest.TestCase):
    def test_only_reviewed_pair(self):
        from pathlib import Path
        import hashlib
        with patch.object(jetson_ota, "TRIAL_SHA256", hashlib.sha256(b"trial").hexdigest()), \
                patch.object(jetson_ota, "BACKUP_SHA256", hashlib.sha256(b"field").hexdigest()):
            for pair in ((b"field", b"production"), (b"wrong", b"trial")):
                with patch("pathlib.Path.read_bytes", side_effect=pair), self.assertRaises(RuntimeError):
                    jetson_ota.trial_image(Path("."), Path("backup"))
            with patch("pathlib.Path.read_bytes", side_effect=[b"field", b"trial"]):
                self.assertEqual(jetson_ota.trial_image(Path("."), Path("backup")), b"trial")

    def test_no_upload_on_failed_checks(self):
        data = dict(mode="trial-60", auth="dummy", preflight="test")
        for phase in ("auth", "preflight", "ok"):
            with patch.object(remote, "authenticate") as auth, patch.object(
                    remote.subprocess, "run") as check, patch.object(remote, "upload") as upload:
                if phase == "ok":
                    remote.transfer(data, "127.0.0.1")
                    auth.assert_called_once()
                    check.assert_called_once()
                    self.assertTrue(check.call_args.kwargs["check"])
                    upload.assert_called_once()
                else:
                    (auth if phase == "auth" else check).side_effect = RuntimeError("blocked")
                    with self.assertRaises(RuntimeError):
                        remote.transfer(data, "127.0.0.1")
                    upload.assert_not_called()

    def test_brake_and_motion(self):
        from types import SimpleNamespace
        from tools.ota_trial_check import require_idle
        safe = dict(ready=True, fresh=True, speed_valid=True, speed_mps_measured=0.,
                    estop=True, brake_applied_pct=100, drive_enabled=False,
                    reverse_requested=False, control_source="NONE")
        nav = [(10, SimpleNamespace(goal_active=False, manual_enabled=False))] * 3
        drive = [(10, SimpleNamespace(**safe))] * 10
        require_idle(drive, nav, 10)
        for key, value in (("estop", False), ("brake_applied_pct", 0), ("drive_enabled", True),
                           ("speed_mps_measured", .2), ("control_source", "RC"), ("fresh", False)):
            bad = SimpleNamespace(**{**safe, key: value})
            with self.assertRaises(RuntimeError):
                require_idle([(10, bad)] + drive, nav, 10)
        with self.assertRaises(RuntimeError):
            require_idle(drive, nav, 11)
        with self.assertRaises(RuntimeError):
            require_idle(drive, [(10, SimpleNamespace(goal_active=True))] + nav, 10)

    def test_trial_uses_pinned_file_without_rebuilding(self):
        import json
        with patch("sys.argv", ["jetson_ota.py", "trial-60", "--backup", "backup"]), \
                patch.object(jetson_ota, "revision", return_value="abcdef01"), \
                patch.object(jetson_ota, "trial_image", return_value=b"\xe9test"), \
                patch("getpass.getpass", return_value="test"), \
                patch("pathlib.Path.read_text", side_effect=[
                    r'-DWIFI_AP_PASS=\"test\" -DOTA_PASSWORD=\"test\"', "preflight", "tool", "remote"]), \
                patch("subprocess.run") as run:
            run.return_value.returncode = 0
            self.assertEqual(jetson_ota.main(), 0)
            ancestry, transfer = run.call_args_list
            self.assertEqual(ancestry.args[0][0], "git")
            self.assertEqual(transfer.args[0][0], "ssh")
            msg = json.loads(transfer.kwargs["input"])
            self.assertEqual((msg["mode"], msg["preflight"]), ("trial-60", "preflight"))


class DisconnectTest(unittest.TestCase):
    def test_wait_only_for_route_after_profile_deletion(self):
        wifi, eth = {"dev": remote.DEV}, {"dev": remote.ETH}
        with patch.object(remote, "route", side_effect=[wifi, wifi, eth]), \
                patch.object(remote, "check_network", return_value=eth) as check, \
                patch.object(remote.time, "sleep") as sleep:
            remote.verify_disconnect()
            self.assertEqual(sleep.call_count, 2)
            check.assert_called_once()

    def test_persistent_wrong_route_still_fails(self):
        wifi = {"dev": remote.DEV}
        with patch.object(remote, "route", return_value=wifi), \
                patch.object(remote, "check_network", return_value=wifi), \
                patch.object(remote.time, "sleep"), self.assertRaises(RuntimeError):
            remote.verify_disconnect()


class InstallTest(unittest.TestCase):
    def test_failed_auth_cannot_confirm_or_reflash(self):
        data = dict(mode='install-uart', target='fake', wifi='dummy', sudo='dummy', auth='dummy', image='test')
        for fail in (True, False):
            events = []

            def session(d):
                events.append(d['mode'])
                if d['mode'] == 'auth':
                    self.assertNotIn('image', d)
                    if fail:
                        raise TimeoutError()

            with patch.object(remote.json, 'load', return_value=data), patch.object(
                    remote, 'session', session), patch.object(remote.time, 'sleep'), patch.object(
                    remote, 'controller', side_effect=lambda d, a: events.append(a)):
                if fail:
                    with self.assertRaises(TimeoutError):
                        remote.remote()
                else:
                    remote.remote()
                self.assertEqual(events, ['install-uart', 'open', 'auth'] +
                                 ([] if fail else ['close', 'verified']))

    def test_only_release_digest(self):
        from pathlib import Path
        import hashlib
        with patch.object(jetson_ota, 'BACKUP_SHA256', hashlib.sha256(b'known').hexdigest()), \
                patch.object(jetson_ota, 'RELEASE_SHA256', hashlib.sha256(b'new').hexdigest()):
            for image in (b'wrong', b'new'):
                with patch('pathlib.Path.read_bytes', side_effect=[b'known', image]):
                    if image == b'new':
                        self.assertEqual(jetson_ota.trial_image(Path('.'), Path('old'), True), image)
                    else:
                        with self.assertRaises(RuntimeError):
                            jetson_ota.trial_image(Path('.'), Path('old'), True)


class UpdateTest(unittest.TestCase):
    def test_only_installed_and_candidate(self):
        from pathlib import Path
        from tempfile import TemporaryDirectory
        from tools.ota_trial_check import authorize_pair

        with TemporaryDirectory() as directory:
            path = Path(directory) / "ota-revisions"
            path.write_bytes(b"aaaaaaaa\n")
            for old, new in [(b"bbbbbbbb", b"cccccccc"), (b"aaaaaaaa", b"aaaaaaaa"),
                             (b"aaaaaaaa", b"12345678\n")]:
                with self.assertRaises(RuntimeError):
                    authorize_pair(path, old, new)
                self.assertEqual(path.read_bytes(), b"aaaaaaaa\n")
            authorize_pair(path, b"aaaaaaaa", b"bbbbbbbb")
            self.assertEqual(path.read_bytes(), b"aaaaaaaa bbbbbbbb\n")
            authorize_pair(path, b"bbbbbbbb", b"cccccccc")
            self.assertEqual(path.read_bytes(), b"bbbbbbbb cccccccc\n")
            authorize_pair(path, b"bbbbbbbb", b"dddddddd")
            self.assertEqual(path.read_bytes(), b"bbbbbbbb dddddddd\n")

    def test_new_update_builds_uart_and_checks_layout(self):
        import json
        with patch("sys.argv", ["jetson_ota.py", "update", "--current", "aaaaaaaa"]), \
                patch.object(jetson_ota, "revision", return_value="bbbbbbbb"), \
                patch("shutil.which", return_value="pio"), patch("getpass.getpass", return_value=""), \
                patch("pathlib.Path.read_text", side_effect=[
                    r'-DWIFI_AP_PASS=\"test\" -DOTA_PASSWORD=\"test\"', "preflight", "tool", "remote"]), \
                patch("pathlib.Path.read_bytes", return_value=b"\xe9test"), patch("subprocess.run") as run:
            run.return_value.returncode = 0
            self.assertEqual(jetson_ota.main(), 0)
            ancestor, build, layout, upload = run.call_args_list
            self.assertEqual(build.args[0][-1], "esp32dev-ota-uart")
            self.assertTrue(layout.args[0][1].endswith("check_ota_layout.py"))
            self.assertEqual(ancestor.args[0][-1], "bbbbbbbb")
            data = json.loads(upload.kwargs["input"])
            self.assertEqual((data["current"], data["target"]), ("aaaaaaaa", "bbbbbbbb"))

    def test_build_uart_does_not_use_ssh(self):
        with patch("sys.argv", ["jetson_ota.py", "build-uart"]), \
                patch.object(jetson_ota, "revision", return_value="bbbbbbbb"), \
                patch("getpass.getpass", side_effect=AssertionError("unexpected sudo")), \
                patch("pathlib.Path.read_bytes", return_value=b"\xe9test"), patch("subprocess.run") as run:
            self.assertEqual(jetson_ota.main(), 0)
            self.assertNotIn("ssh", [call.args[0][0] for call in run.call_args_list])

    def test_guarded_order_and_no_retries(self):
        from pathlib import Path
        from tempfile import TemporaryDirectory

        data = dict(mode="update", current="aaaaaaaa", target="bbbbbbbb",
                    sudo="", wifi="", auth="", image="image")
        order = ["prepare", "update", "ready", "write", "open", "auth", "close", "verified"]
        for fail in order + [None]:
            seen = []

            def event(name):
                seen.append(name)
                if name == fail:
                    raise RuntimeError("blocked")

            def session(d):
                event(d["mode"])
                if d["mode"] == "update":
                    remote.transfer(d, "127.0.0.1")
                else:
                    self.assertNotIn("image", d)

            with TemporaryDirectory() as directory, patch.object(Path, "home", return_value=Path(directory)), \
                    patch.object(remote.json, "load", return_value=data), patch.object(remote, "session", session), \
                    patch.object(remote, "controller", side_effect=lambda d, a: event(a)), \
                    patch.object(remote, "authenticate"), patch.object(remote.time, "sleep"), \
                    patch.object(remote, "upload", side_effect=lambda d, ip: event("write")):
                (Path(directory) / ".local/share/salus_robot/control").mkdir(parents=True)
                if fail:
                    with self.assertRaises(RuntimeError):
                        remote.remote()
                    expected = order[:order.index(fail)+1]
                    if fail in ("update", "ready", "write"):
                        expected.append("cleanup")
                    self.assertEqual(seen, expected)
                else:
                    remote.remote()
                    self.assertEqual(seen, order)
