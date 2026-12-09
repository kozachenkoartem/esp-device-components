# device_tls

Stores a certificate and private key in a version-1 blob and verifies that they
match. `Identity` takes storage, a key name, DNS name, organization and crypto
backend; `EspBackend` generates a self-signed P-256 certificate. An existing
corrupt blob is not automatically replaced with a new certificate.

Before enabling the radio, call `device_auth::crypto::initialize_entropy_before_radio()`.
All `Identity` instances for the same storage share a `StorageFaultLatch` until
reboot: a failed identity write blocks reuse because readback does not establish
durability. Storage and backend must outlive the identity, and the application
must serialize access to each identity. The certificate and key passed to the
HTTPS server must remain alive until the server stops and its handlers finish.

```sh
cmake -S components/device_tls -B /tmp/device-tls-build
cmake --build /tmp/device-tls-build
ctest --test-dir /tmp/device-tls-build --output-on-failure
```
