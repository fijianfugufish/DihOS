"""Exercise the freestanding PEAP peer against a real TLS 1.2 MemoryBIO server.

Build the host profile with tools/build_kernel_tls.py --host first. Run this
script on that host with its --objects directory. No network or school secrets.
"""
import argparse
import hashlib
import hmac
import json
from pathlib import Path
import ssl
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--objects", required=True, type=Path)
args = parser.parse_args()
profile = json.loads((args.objects / "report.json").read_text())
assert profile["compiled"] and profile["host"]
assert all(hashlib.sha256(Path(path).read_bytes()).hexdigest() == digest
           for path, digest in profile["objects"].items())
assert hashlib.sha256((root/"kernel/include/net/dihos_tls_config.h").read_bytes()).hexdigest() == profile["inputs"]["kernel/include/net/dihos_tls_config.h"]


def openssl(*args):
    subprocess.run(["openssl", *args], cwd=work, check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)


class Peer:
    def __init__(self, mode, identity, ca, time_offset=0, leaf_pin=None):
        args = [driver, mode, identity, ca, str(time_offset)]
        if leaf_pin:
            args.append(leaf_pin)
        self.process = subprocess.Popen(args, cwd=work,
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.id = 0
        self.error, self.inner_calls, _ = self.result()

    def result(self):
        reply = self.process.stdout.readline().strip().split()
        assert len(reply) >= 2, (reply, self.process.poll())
        return int(reply[0]), int(reply[1]), bytes.fromhex(reply[2]) if len(reply) > 2 else b""

    def command(self, text):
        self.process.stdin.write(text + "\n")
        self.process.stdin.flush()
        return self.result()

    def frame(self, method):
        self.id = (self.id + 1) % 256
        message = f"f {self.id} {method.hex()}"
        self.error, self.inner_calls, reply = self.command(message)
        if self.error:
            raise ValueError(self.error)
        assert self.command(message) == (0, self.inner_calls, reply), "duplicate processed twice"
        return reply

    def flight(self, records=None):
        if records is None:
            resp = self.frame(b"\x21")  # Server offers version 1, client chooses v0.
        else:
            assert records
            for pos in range(0, len(records), 123):
                block = records[pos:pos + 123]
                more = pos + len(block) < len(records)
                prefix = b"\xc0" + len(records).to_bytes(4, "big") if more and not pos else bytes([0x40 if more else 0])
                resp = self.frame(prefix + block)
                if more:
                    assert resp == b"\0", "missing fragment ACK"
        result = bytearray()
        total = None
        while True:
            flags = resp[0]
            assert (flags & 63) == 0
            if flags & 128:
                assert not result and flags & 64
                total = int.from_bytes(resp[1:5], "big")
                result.extend(resp[5:])
            else:
                result.extend(resp[1:])
            if not flags & 64:
                break
            resp = self.frame(b"\0")
        assert total in (None, len(result))
        return bytes(result)

    def close(self):
        self.process.stdin.write("q\n")
        self.process.stdin.close()
        assert self.process.wait() == 0, "PEAP peer leaked TLS memory"


def exchange(mode, identity, ca, chain, expect_success, error=None, offset=0, leaf_pin=None):
    peer = Peer(mode, identity, ca, offset, leaf_pin)
    keylog = work / "fixture.keys"
    keylog.unlink(missing_ok=True)
    try:
        if peer.error:
            assert not expect_success and peer.error == error
            assert peer.command("h")[2] == b""
            return
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_2
        context.set_ciphers("ECDHE-RSA-AES128-GCM-SHA256" + (":@SECLEVEL=0" if chain == "legacy.pem" else ""))
        context.options |= ssl.OP_NO_TICKET
        context.keylog_filename = str(keylog)
        context.load_cert_chain(work / chain, work / "server.key")
        rx, tx = ssl.MemoryBIO(), ssl.MemoryBIO()
        server = context.wrap_bio(rx, tx, server_side=True)
        assert peer.command("k")[0] < 0
        flight = peer.flight()
        client_random = flight[11:43]
        rx.write(flight)
        remote_random = None
        for _ in range(12):
            try:
                server.do_handshake()
                complete = True
            except ssl.SSLWantReadError:
                complete = False
            server_bytes = tx.read()
            if server_bytes:
                if remote_random is None:
                    assert server_bytes[0] == 22 and server_bytes[5] == 2
                    remote_random = server_bytes[11:43]
                try:
                    reply = peer.flight(server_bytes)
                except ValueError as failure:
                    assert not expect_success and not peer.inner_calls
                    if error is not None:
                        assert failure.args[0] == error, failure
                    assert peer.command("k")[0] < 0
                    flags, _, captured = peer.command("v")
                    first = (work/chain).read_text().split("-----END CERTIFICATE-----", 1)[0]
                    assert captured == ssl.PEM_cert_to_DER_cert(first + "-----END CERTIFICATE-----")
                    if offset: assert flags & 1
                    if chain in ("bad-eku.pem","any-eku.pem","no-eku.pem"): assert flags & 0x1000
                    if error == -200000:
                        top = (work/chain).read_text().rsplit("-----BEGIN CERTIFICATE-----", 1)[1]
                        expected = ssl.PEM_cert_to_DER_cert("-----BEGIN CERTIFICATE-----" + top)
                        assert peer.command("h")[2] == expected
                    return
                if reply:
                    rx.write(reply)
            if complete:
                break
        else:
            raise AssertionError("TLS exchange stalled")
        assert expect_success
        server.write(b"request!")
        rx.write(peer.flight(tx.read()))
        assert server.read() == b"reply!" and peer.inner_calls == 1
        rc, _, msk = peer.command("k")
        assert rc == 0 and len(msk) == 64
        entry = next(line.split() for line in keylog.read_text().splitlines() if line.startswith("CLIENT_RANDOM "))
        assert bytes.fromhex(entry[1]) == client_random
        secret = bytes.fromhex(entry[2])
        seed = b"client EAP encryption" + client_random + remote_random
        a, expected = seed, b""
        while len(expected) < len(msk):
            a = hmac.digest(secret, a, "sha256")
            expected += hmac.digest(secret, a + seed, "sha256")
        assert msk == expected[:64]
    finally:
        peer.close()


with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    driver = work / "peer"
    cc = profile["compiler"]
    subprocess.run([cc, *profile["flags"], "-c", root/"kernel/crypto/kwifi_peap_tls.c",
                    "-o", work/"peer.o"], check=True)
    subprocess.run([cc, "-I" + str(root/"kernel/include"), root/"tools/qwifi_peap_test_driver.c",
                    work/"peer.o", *profile["objects"], "-o", driver], check=True)
    openssl("req","-x509","-newkey","rsa:2048","-nodes","-keyout","root.key","-out","root.pem",
            "-days","2","-sha256","-subj","/CN=PEAP Fixture CA","-addext","basicConstraints=critical,CA:TRUE",
            "-addext","keyUsage=critical,keyCertSign")
    openssl("req","-new","-newkey","rsa:2048","-nodes","-keyout","server.key","-out","server.csr",
            "-subj","/CN=radius.fixture.test")
    for usage, leaf in [("serverAuth","server.pem"), ("clientAuth","bad-eku.pem"),
                        ("anyExtendedKeyUsage","any-eku.pem"), ("","no-eku.pem"), ("serverAuth","legacy.pem")]:
        extensions = "basicConstraints=CA:FALSE\nkeyUsage=digitalSignature\nsubjectAltName=DNS:radius.fixture.test\n"
        if usage:
            extensions += f"extendedKeyUsage={usage}\n"
        (work/"extensions").write_text(extensions)
        openssl("x509","-req","-in","server.csr","-CA","root.pem","-CAkey","root.key","-CAcreateserial",
                "-days","2","-sha1" if leaf == "legacy.pem" else "-sha256","-extfile","extensions","-out",leaf)
    openssl("x509","-in","root.pem","-outform","DER","-out","root.der")
    pin = hashlib.sha1((work/"root.der").read_bytes()).hexdigest()
    legacy = hashlib.sha256(ssl.PEM_cert_to_DER_cert((work/"legacy.pem").read_text())).hexdigest()
    exchange("pin", pin, "root.der", "legacy.pem", True, leaf_pin=legacy)
    exchange("pin", pin, "root.der", "legacy.pem", False)
    exchange("pin", pin, "root.der", "legacy.pem", False, leaf_pin="00"*32)
    exchange("pin", pin, "root.der", "legacy.pem", False, offset=7*86400, leaf_pin=legacy)
    (work/"full.pem").write_bytes((work/"server.pem").read_bytes() + (work/"root.pem").read_bytes())
    exchange("dns", "radius.fixture.test", "root.pem", "server.pem", True)
    exchange("dns", "wrong.fixture.test", "root.pem", "server.pem", False)
    exchange("pin", pin, "-", "full.pem", True)
    exchange("pin", pin, "root.der", "server.pem", True)
    exchange("pin", pin, "-", "server.pem", False, -200000)
    exchange("pin", "00"*20, "-", "full.pem", False, -200000)
    exchange("pin", "00"*20, "root.der", "full.pem", False, -200000)
    exchange("pin", pin, "root.pem", "bad-eku.pem", False)
    exchange("pin", pin, "root.pem", "no-eku.pem", False)
    exchange("pin", pin, "root.pem", "any-eku.pem", False)
    exchange("pin", pin, "-", "full.pem", False, offset=7*86400)
    malformed = Peer("pin", pin, "root.der")
    malformed.flight()
    assert malformed.command("f 42 c000000003000102")[0] < 0
    assert malformed.command("k")[0] < 0
    malformed.close()
print("PASS verified PEAPv0/TLS1.2 name + CA pin, fragmentation/replay, encrypted inner exchange, MSK, rejection and cleanup")
