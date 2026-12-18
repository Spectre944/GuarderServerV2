# gusard — сервер Guarder

Сервер принимает данные с приборов Guarder (через Android-приложение и Admin-Panel), хранит их в MySQL и отдаёт Admin-Panel и Guarder Viewer. Полное описание: документ «Guarder Server — описание работы сервера и схемы».

Шаг 3. Работают выдача и закрытие сессий, подключение телефона, приём событий Flash и периодических показаний. Viewer и Live ещё в плане.

Android отправляет POST /api/measurements/upload в активную сессию. Формат запроса и ответа приведён в [описании API](info/Guarder_Server.md#measurementsupload--шаг-3). Сервер проверяет всю пачку, принимает до 500 точек за запрос и ставит новые точки в очередь в памяти. При аварийном завершении возможна потеря ещё не записанных точек.

Нужна схема 3. Для обновления остановите сервер и сохраните резервную копию БД. Проверьте SELECT MAX(version) FROM schema_version. Для версии 1 сначала примените db/002_events.sql. Для версии 2 выполните db/003_measurements.sql один раз. В config.json укажите device_utc_offset_minutes — смещение часов прибора относительно UTC в минутах (например, 120 для UTC+02). Смещение общее для всех приборов, без сезонного перевода. При null или отсутствии настройки загрузка событий возвращает -1.

## Установка (Windows)

1. **MySQL 8.0.13 или новее.** Создайте базу и пользователя (пароль придумайте свой):

   ```sql
   CREATE DATABASE guard CHARACTER SET utf8mb4;
   CREATE USER 'guard'@'localhost' IDENTIFIED BY '<пароль>';
   GRANT SELECT, INSERT, UPDATE, DELETE ON guard.* TO 'guard'@'localhost';
   ```

   MySQL должен слушать только localhost (`bind-address = 127.0.0.1`), порт 3306 наружу не открывается.

2. **Схема.** Под администратором MySQL:

   ```
   mysql -u root -p guard < db/001_schema.sql
   mysql -u root -p guard < db/002_events.sql
   mysql -u root -p guard < db/003_measurements.sql
   ```

   Миграции применяются по порядку. Номер применённой версии — в таблице `schema_version`.

3. **ODBC.** Установите MySQL Connector/ODBC 8.x и создайте системный DSN `guard`. Используйте **ANSI**-драйвер и укажите кодировку `utf8mb4` (в DSN или строкой `CHARSET=utf8mb4`). При старте сервер проверяет, что кириллица доходит до MySQL без искажений, и пишет ошибку в журнал, если это не так.

4. **Сборка.** Откройте `gusard.sln` в Visual Studio 2019/2022, конфигурация Release x64.

5. **Конфигурация.** Скопируйте `config.example.json` в `config.json` рядом с `gusard.exe` и заполните. `config.json` в репозиторий не коммитится.

   | Параметр | Что это |
   | --- | --- |
   | `dsn` | Строка подключения ODBC, например `DSN=guard;UID=guard;PWD=…;CHARSET=utf8mb4` |
   | `ports` | Порты civetweb. `8443s` — HTTPS. Наружу — только HTTPS |
   | `ssl_path` | Сертификат и ключ в одном PEM-файле |
   | `web_root` | Папка со сборкой Viewer (сервер раздаёт её сам) |
   | `app_log_file`, `error_log_file` | Журнал сервера и журнал civetweb |
   | `num_threads`, `db_pool_size` | Потоки HTTP и соединения с БД |
   | `token_ttl_android_h`, `token_ttl_admin_h`, `token_ttl_web_min`, `token_max_days` | Сроки токенов |
   | `login_max_failures`, `login_lock_min` | Блокировка входа после неудачных попыток |
   | `device_timezone` | Часовой пояс времени в событиях прибора |

6. **HTTPS: OpenSSL и сертификат.**

   - civetweb загружает OpenSSL при запуске из DLL. Положите рядом с `gusard.exe` файлы `libssl-3-x64.dll` и `libcrypto-3-x64.dll` из OpenSSL **3.x** для Windows x64 (например, сборка «Win64 OpenSSL v3 Light»; DLL лежат в её папке `bin`). OpenSSL 4 не подойдёт: у его DLL другие имена. Сервер загружает эти две DLL по полному пути из своей папки ещё до подключения к БД, поэтому копии OpenSSL в `System32` и в папке драйвера MySQL ODBC ему не мешают; версию OpenSSL он пишет в журнал при запуске.
   - Сертификат и закрытый ключ — в одном файле PEM, путь в `ssl_path`. Для проверки в своей сети подойдёт самоподписанный (командой из той же установки OpenSSL):

     ```
     openssl req -x509 -newkey rsa:2048 -nodes -days 825 -subj "/CN=guarder" -keyout key.pem -out cert.pem
     copy /b cert.pem + key.pem C:\guarder\server.pem
     del key.pem
     ```

     Для работы через интернет нужен настоящий сертификат на имя сервера.
   - Для первой проверки без HTTPS можно временно поставить `"ports": "8080"`. Наружу этот порт не открывать.
   - Папки из `web_root` и для журналов (`C:\guarder\www`, `C:\guarder\logs`) создайте заранее.

   Если сервер не запускается, причина — в строке `cannot start HTTP server: …` журнала: `cannot load libssl-3-x64.dll` — нет DLL; `Error initializing SSL context` — файл PEM не тот или в нём нет ключа; `Failed to setup server ports` — порт занят.

7. **Пароль первого администратора.** В схеме есть пользователь `admin` без пароля, войти под ним нельзя, пока пароль не задан:

   ```
   gusard.exe --set-password admin
   ```

   Этой же командой можно сбросить пароль любому пользователю.

8. **Запуск:** `gusard.exe` (или `gusard.exe --config <путь>`). Остановка — Ctrl+C. Запуск службой Windows — шаг 5 плана.

## Сборка для проверки под Linux

```
cmake -S . -B build && cmake --build build -j
```

Нужны `unixodbc-dev` и ODBC-драйвер MySQL/MariaDB. Эта сборка нужна только для проверки кода; рабочая платформа — Windows.

## Проверка вручную — `tools/guarder_cli.py`

Консоль для запросов к серверу. Нужен только Python 3.8+, ставить пакеты не надо.

```
python tools\guarder_cli.py --url https://127.0.0.1:8443 --ca C:\gusard\ssl\server.pem
guarder [не вошли]> login admin
guarder [admin@admin]> devices
guarder [admin@admin]> device-add serial=2100010 name="Склад 1" device_type=1
guarder [admin@admin]> sessions status=active
guarder [admin@admin]> call session/list {"limit": 5}
guarder [admin@admin]> load threads=20 seconds=10
```

- `help` — все команды; `help <команда>` — поля команды.
- Вход под другим клиентом: `login geo1 client=android` или `client=web`.
- `json on` показывает ответы целиком, `verbose on` — каждый запрос и время ответа (токен и пароли скрыты).
- `load` — нагрузочный тест: сколько запросов в секунду и время ответа.
- Без вопросов, для скриптов: `-c "login admin" -c "devices"`, пароль — в переменной `GUARDER_PASSWORD`.
- `--insecure` отключает проверку сертификата — только для отладки в своей сети.
- На том же компьютере указывайте `https://127.0.0.1:8443`, а не `localhost`: Windows сначала пробует `localhost` по IPv6, сервер слушает только IPv4, и каждый запрос ждёт около 2 секунд.
- Консоль ходит к серверу напрямую, системный прокси Windows и `HTTPS_PROXY` не используются. Если сервер доступен только через прокси — `--proxy http://прокси:порт`.

### Интеграционная проверка шага 1 под Windows

Из корня проекта с собранным Debug x64, Python 3.10+, MySQL на 127.0.0.1:3306 и MySQL ODBC 8.0 ANSI Driver выполните

```powershell
python tests/run_step1.py --mysql "..\MySQL-local\mysql-8.0.46-winx64\bin\mysql.exe"
```

Для другой сборки добавьте `--exe x64\Release\gusard.exe`. Если mysql в PATH, параметр --mysql можно опустить. Скрипт запросит пароль локального root, если MYSQL_PWD не задан. Он создаёт случайную базу и пользователя guardtest…, запускает отдельный процесс на свободном порту localhost без TLS, перезапускает его для проверки токенов и разрывает только тестовые подключения. При штатном завершении или ошибке тестов временные ресурсы удаляются. После аварийного прерывания проверьте оставшиеся guardtest… вручную. Не запускайте на производственном узле.

## Структура

| Файл | Что в нём |
| --- | --- |
| `gusard/gusard.cpp` | Запуск, проверка БД, фоновое обслуживание, `--set-password` |
| `gusard/config.*` | Чтение `config.json` |
| `gusard/http.*` | Чтение тела запроса, разбор JSON, коды ответов, ошибки |
| `gusard/db.*` | Пул соединений с БД, запросы с параметрами |
| `gusard/auth.*` | Токены, права ролей, `user/login`, `user/logout`, `user/ping`, аудит |
| `gusard/users.cpp` | `user/list`, `user/directory`, `user/create`, `user/edit` |
| `gusard/devices.cpp` | `device/list`, `device/add`, `device/edit` |
| `gusard/sessions.cpp` | `session/list` |
| `gusard/routes.cpp` | Таблица маршрутов |
| `gusard/crypto.*` | Случайные числа, BLAKE2b, Argon2id |
| `gusard/argon2/` | Эталонная реализация Argon2 (CC0 / Apache 2.0) |
| `db/` | Схема БД и миграции |

## Безопасность

- Пароли хранятся как Argon2id, токены — только как хеш BLAKE2b.
- После 5 неудачных попыток входа за 15 минут вход блокируется на 15 минут (`-18`).
- Секреты в репозиторий не коммитятся: `config.json`, `*.pem`, `*.key` в `.gitignore`.
- Пароль БД, бывший в `config.json`, и хеши паролей из `config/dump.sql` остались в истории git. Их нужно сменить.
