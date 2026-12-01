# device_tls

Хранит пару сертификата и закрытого ключа в version-1 blob и проверяет их
соответствие. `Identity` принимает storage, имя ключа, DNS-имя, организацию и
криптографический backend; `EspBackend` генерирует P-256 self-signed certificate.
Существующий повреждённый blob не заменяется новым сертификатом автоматически.

До включения радио приложение вызывает `device_auth::crypto::initialize_entropy_before_radio()`.
Все `Identity` для одного хранилища разделяют `StorageFaultLatch` до reboot:
ошибка записи identity блокирует её повторное использование, поскольку readback
не доказывает сохранность. Storage и backend живут дольше identity; доступ к
одной identity сериализуется приложением. Переданные HTTPS серверу сертификат
и ключ должны оставаться живыми до остановки сервера и завершения handlers.

```sh
cmake -S components/device_tls -B /tmp/device-tls-build
cmake --build /tmp/device-tls-build
ctest --test-dir /tmp/device-tls-build --output-on-failure
```
