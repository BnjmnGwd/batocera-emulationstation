#!/usr/bin/env python3
# ESPro : a tiny network ADB client, enough to run one shell command on an Android TV, with no other installs.
#
#   espro-adb.py <tv ip> "<shell command>"     e.g. espro-adb.py 192.168.1.50 "input keyevent KEYCODE_TV"
#
# The first time, the TV asks "Allow network debugging?" : tick "Always allow from this computer" and accept.
# The key it remembers is /userdata/system/configs/espro/adbkey.json (made on first use).
#
# Exit : 0 done, 1 the TV refused or didn't answer, 3 waiting for the "Allow" on the TV timed out.

import base64, hashlib, json, os, secrets, socket, struct, sys

KEY_FILE = os.environ.get("ESPRO_ADB_KEY", "/userdata/system/configs/espro/adbkey.json")
PORT = 5555

A_CNXN, A_AUTH, A_OPEN, A_OKAY, A_CLSE, A_WRTE = 0x4e584e43, 0x48545541, 0x4e45504f, 0x59414b4f, 0x45534c43, 0x45545257
AUTH_TOKEN, AUTH_SIGNATURE, AUTH_RSAPUBLICKEY = 1, 2, 3

# --- RSA, plain Python ----------------------------------------------------------------------------

def _probable_prime(n):
	if n < 2:
		return False
	for p in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37):
		if n % p == 0:
			return n == p
	d, s = n - 1, 0
	while d % 2 == 0:
		d //= 2
		s += 1
	for _ in range(40):
		x = pow(secrets.randbelow(n - 3) + 2, d, n)
		if x in (1, n - 1):
			continue
		for _ in range(s - 1):
			x = pow(x, 2, n)
			if x == n - 1:
				break
		else:
			return False
	return True

def _prime(bits):
	while True:
		p = secrets.randbits(bits) | (1 << (bits - 1)) | (1 << (bits - 2)) | 1
		if _probable_prime(p):
			return p

def make_key():
	e = 65537
	while True:
		p, q = _prime(1024), _prime(1024)
		n, phi = p * q, (p - 1) * (q - 1)
		if p != q and n.bit_length() == 2048 and phi % e != 0:
			return {"n": n, "e": e, "d": pow(e, -1, phi)}

def load_key():
	try:
		with open(KEY_FILE) as f:
			k = json.load(f)
			return {"n": int(k["n"]), "e": int(k["e"]), "d": int(k["d"])}
	except (OSError, ValueError, KeyError):
		pass
	k = make_key()
	os.makedirs(os.path.dirname(KEY_FILE), exist_ok=True)
	with open(KEY_FILE, "w") as f:
		json.dump({"n": str(k["n"]), "e": str(k["e"]), "d": str(k["d"])}, f)
	os.chmod(KEY_FILE, 0o600)
	return k

# adbd checks RSA_verify(NID_sha1, token) : PKCS#1 v1.5 over the SHA-1 DigestInfo prefix and the raw token
SHA1_PREFIX = bytes.fromhex("3021300906052b0e03021a05000414")

def sign(key, token):
	t = SHA1_PREFIX + token
	em = b"\x00\x01" + b"\xff" * (256 - len(t) - 3) + b"\x00" + t
	return pow(int.from_bytes(em, "big"), key["d"], key["n"]).to_bytes(256, "big")

# Android's RSAPublicKey struct : words, n0inv, n and R^2 mod n little endian, exponent
def public_key(key):
	n = key["n"]
	r32 = 1 << 32
	n0inv = (-pow(n % r32, -1, r32)) % r32
	rr = pow(1 << 2048, 2, n)
	blob = struct.pack("<II", 64, n0inv) + n.to_bytes(256, "little") + rr.to_bytes(256, "little") + struct.pack("<I", key["e"])
	return base64.b64encode(blob) + b" espro@batocera\x00"

# --- ADB messages ----------------------------------------------------------------------------------

def send(sock, cmd, arg0, arg1, data=b""):
	sock.sendall(struct.pack("<6I", cmd, arg0, arg1, len(data), sum(data) & 0xffffffff, cmd ^ 0xffffffff) + data)

def recv_exact(sock, n):
	buf = b""
	while len(buf) < n:
		chunk = sock.recv(n - len(buf))
		if not chunk:
			raise ConnectionError("the TV closed the connection")
		buf += chunk
	return buf

def recv(sock):
	cmd, arg0, arg1, length, _, _ = struct.unpack("<6I", recv_exact(sock, 24))
	return cmd, arg0, arg1, recv_exact(sock, length) if length else b""

def connect(host, key, allow_wait):
	sock = socket.create_connection((host, PORT), timeout=5)
	send(sock, A_CNXN, 0x01000000, 4096, b"host::\x00")

	sent_signature = False
	while True:
		cmd, arg0, _, data = recv(sock)
		if cmd == A_CNXN:
			return sock
		if cmd != A_AUTH or arg0 != AUTH_TOKEN:
			raise ConnectionError("unexpected answer from the TV")
		if not sent_signature:
			send(sock, A_AUTH, AUTH_SIGNATURE, 0, sign(key, data))
			sent_signature = True
		else:
			# The TV doesn't know this key yet : it shows the "Allow" prompt
			print("Accept \"Allow network debugging\" on the TV (tick Always allow)", flush=True)
			send(sock, A_AUTH, AUTH_RSAPUBLICKEY, 0, public_key(key))
			sock.settimeout(allow_wait)
			try:
				cmd, _, _, _ = recv(sock)
			except socket.timeout:
				sys.exit(3)
			if cmd != A_CNXN:
				raise ConnectionError("the TV refused the key")
			sock.settimeout(5)
			return sock

def shell(sock, command):
	send(sock, A_OPEN, 1, 0, ("shell:" + command).encode() + b"\x00")
	output = b""
	while True:
		cmd, arg0, _, data = recv(sock)
		if cmd == A_WRTE:
			output += data
			send(sock, A_OKAY, 1, arg0)
		elif cmd == A_CLSE:
			send(sock, A_CLSE, 1, arg0)
			return output.decode(errors="replace")
		elif cmd != A_OKAY:
			raise ConnectionError("unexpected answer from the TV")

def main():
	if len(sys.argv) < 3:
		print(__doc__ if __doc__ else "usage: espro-adb.py <tv ip> <shell command>")
		sys.exit(1)
	host, command = sys.argv[1], sys.argv[2]
	allow_wait = float(os.environ.get("ESPRO_ADB_ALLOW_WAIT", "30"))
	try:
		sock = connect(host, load_key(), allow_wait)
		out = shell(sock, command)
		sock.close()
	except (OSError, ConnectionError) as e:
		print("TV %s: %s" % (host, e))
		sys.exit(1)
	if out.strip():
		print(out.strip())

if __name__ == "__main__":
	main()
