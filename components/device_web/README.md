# device_web

Общий HTTPS-контур для авторизации, команд сети и OTA. `AuthHttp` и
`NetworkHttp` используют существующие `device_auth` и `device_network`;
`Management` регистрирует общие маршруты на уже запущенном ESP-IDF HTTPS сервере.
`default_page()` возвращает встроенную страницу; приложение может передать свою
страницу и дополнительно зарегистрировать собственные обработчики.
`default_stylesheet()` возвращает общий тёмный стиль: его нужно передать в
`ManagementConfig::stylesheet`, если страница загружает `/device/style.css`.
Цвета задаются CSS-переменными `--device-*`, а активная кнопка визуально
откликается на нажатие. Стили встроены в прошивку и не требуют сети. Для
регистрации маршрутов установите `max_uri_handlers` не меньше
`Management::kRouteCount` плюс число маршрутов приложения.
Необязательный `mdns_esp.hpp` объявляет HTTPS-службу с задаваемыми hostname,
именем и портом; использующее его приложение отдельно подключает ESP-IDF
компонент `mdns`. Ошибка объявления не обязана останавливать HTTPS.

Приложение создаёт process-lifetime объекты, передаёт `AuthHttp`, `NetworkHttp`,
`ManagementPort` и `ManagementConfig`, затем вызывает `register_routes(server)`.
Контекст, page, TLS certificate и private key живут до остановки сервера и
завершения всех handlers. Нельзя уничтожать объекты или останавливать сервер
из их callback. При ошибке регистрации компонент пытается снять уже добавленные
маршруты; если снятие вернуло ошибку, сохранить объект до остановки сервера.
При нормальном shutdown приложение прекращает приём запросов, дожидается
обработчиков и снимает маршруты до освобождения контекста.

Все callbacks синхронны и вызываются задачей HTTP-сервера. Они не должны держать
mutex во время ожидания network owner или повторно входить в HTTP handler.
`NetworkPort::reserve` резервирует команду; `finish_response` активирует её
только после успешной отправки ответа. `ManagementPort::confirm_baseline`
обязан проверить состояние запуска и получить сетевой hold. `OtaPort` получает
hold до записи и освобождает после abort; после выбора или неопределённого
результата hold сохраняется до reboot. Задача restart не должна ссылаться на
уничтожаемый после обработки запроса `OtaPort`.

`restart_task` принимает process-lifetime `RestartPolicy`, ждёт окончание OTA,
даёт ограниченное время отправить ответ и повторяет callback безопасной
подготовки до успешной перезагрузки. Приложение отвечает за безопасные выходы,
состояние устройств и watchdog. `device_ota::KvAudit` хранит один последний
OTA attempt с idempotent outcome; его следует использовать только с одним
сериализованным journal и не заменять запись, пока прежний journal не очищен.
Ошибка записи audit блокирует его до reboot. Это ограниченное хранилище не
заменяет полноценный журнал событий с историей.

```sh
cmake -S components/device_web -B /tmp/device-web-build -DESP_IDF_SOURCE_PATH="$IDF_PATH"
cmake --build /tmp/device-web-build
ctest --test-dir /tmp/device-web-build --output-on-failure
```

На host вместо ESP-IDF cJSON можно установить `libcjson-dev`.
Полный ESP32-C3 пример — `examples/managed_device`.
