# device_storage

`KeyValueStore` defines a storage-neutral interface for blob get/put/erase.
`NvsStore` implements it using ESP-IDF NVS with a configurable namespace and
partition name; an empty partition name selects the default NVS partition.

`initialize()` returns an error without automatically erasing flash. A failed
write or erase does not prove that the change is absent from storage: the data
owner defines the recovery policy for an ambiguous result. The instance and its
storage must outlive the adapters using them; the application is responsible
for serializing operations within a transaction.

```sh
cmake -S components/device_storage -B /tmp/device-storage-build
cmake --build /tmp/device-storage-build
ctest --test-dir /tmp/device-storage-build --output-on-failure
```
