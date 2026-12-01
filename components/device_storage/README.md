# device_storage

`KeyValueStore` задаёт нейтральный интерфейс blob get/put/erase.
`NvsStore` реализует его через ESP-IDF NVS с конфигурируемыми namespace и
именем раздела; пустое имя раздела означает стандартный NVS.

`initialize()` возвращает ошибку, не стирая flash автоматически. Ошибка
записи или удаления не доказывает, что изменение отсутствует на носителе:
для неоднозначного результата политика восстановления определяется владельцем
данных. Экземпляр и хранилище должны жить дольше использующих их адаптеров;
сериализация операций одной транзакции — обязанность приложения.

```sh
cmake -S components/device_storage -B /tmp/device-storage-build
cmake --build /tmp/device-storage-build
ctest --test-dir /tmp/device-storage-build --output-on-failure
```
