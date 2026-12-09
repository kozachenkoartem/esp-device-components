# Device authentication

This component implements one administrator account, a password verifier,
sessions, CSRF tokens and login attempt limits. It does not depend on HTTP, TLS,
a particular storage implementation or Finger Gate. The application defines
its own access policy and external hub authorization.

The application supplies `CredentialStorage`, a username and an initial password.
The library has no default initial password. A temporary password is allowed
when a change is mandatory; otherwise at least 12 bytes are required. The v1
verifier contains a version, a mandatory-change flag, a 16-byte salt and a
32-byte PBKDF2-HMAC-SHA256 value with 60000 iterations. Application storage
chooses its own key and namespace.

All instances using the same credentials share one `StorageFaultLatch` until
reboot. An ambiguous write failure blocks access and invalidates sessions until
reboot and storage reinitialization. Readback alone does not establish durability.
Calls to the service and its storage are serialized; the storage and latch
outlive the service.

## Random values on ESP-IDF

Before starting tasks that may use RF or ADC, call
`device_auth::crypto::initialize_entropy_before_radio()`. The component briefly
enables the hardware entropy source and initializes CTR-DRBG; it does not depend
on Wi-Fi afterward. Random data remains unavailable until restart after an
initialization or generation failure. Do not enable RF, ADC or another consumer
of this entropy source concurrently with initialization.

On ESP, generation is limited to one million DRBG calls per boot. After the limit
is reached no new secrets are issued until reboot; one login creates two secrets.
Host tests use OpenSSL. `examples/auth_smoke` demonstrates the ESP component with
temporary storage: set the initial password explicitly in `menuconfig` to run it.
The example does not provide an HTTP interface.

## Host tests

```sh
cmake -S components/device_auth -B /tmp/device-auth-build
cmake --build /tmp/device-auth-build
ctest --test-dir /tmp/device-auth-build --output-on-failure
```

OpenSSL headers and a threading library are required. ESP generator tests run
production code with substitute mbedTLS and hardware entropy sources.
