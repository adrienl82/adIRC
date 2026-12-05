# Test certificates

Self-signed certificates and their private keys, made for the tests only (`tst_ircconnection`); they protect nothing. They are valid until 2126.

| File | What |
|---|---|
| `server-a.pem`, `server-b.pem` | Two server certificates for `irc.adirc.test`, RSA 2048, with their keys: a trusted one and another |
| `client.pem` | A client certificate (CN=tester), RSA 2048, key in PKCS#8 (OpenSSL 3) |
| `client-pkcs1.pem` | The same, key in PKCS#1 (`BEGIN RSA PRIVATE KEY`, older OpenSSL) |
| `client-ec.pem`, `client-ec-sec1.pem` | A client certificate with an EC P-256 key, in PKCS#8 and SEC1 |
| `client-locked.pem` | A client certificate whose key is protected by a passphrase |
| `client-nokey.pem` | The certificate of `client.pem` without its key |

Made with OpenSSL 3:

```bash
openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 36500 -subj "/CN=irc.adirc.test/O=adIRC tests" \
    -addext "subjectAltName=DNS:irc.adirc.test" -keyout server.key -out server.crt
cat server.crt server.key > server-a.pem
openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 36500 -subj "/CN=tester" -keyout client.key -out client.crt
openssl rsa -in client.key -traditional -out client-pkcs1.key
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -sha256 -days 36500 -subj "/CN=tester-ec" \
    -keyout client-ec.key -out client-ec.crt
openssl ec -in client-ec.key -out client-ec-sec1.key
openssl req -x509 -newkey rsa:2048 -sha256 -days 36500 -subj "/CN=tester-locked" -passout pass:test-only \
    -keyout client-locked.key -out client-locked.crt
```
