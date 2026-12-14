-- Guarder: схема базы данных, версия 1.
-- Чистая схема для MySQL 8.0.13+ (InnoDB, utf8mb4). Применяется к пустой базе:
--   mysql -u root -p guard < db/001_schema.sql
-- Всё время в базе — UTC. Хранимых процедур нет: вся логика в коде сервера.
-- Описание таблиц и полей — в документе «Guarder Server — описание работы сервера и схемы».

SET NAMES utf8mb4;

-- ---------------------------------------------------------------------------
-- Версия схемы
-- ---------------------------------------------------------------------------
CREATE TABLE schema_version (
  version    INT      NOT NULL PRIMARY KEY,
  applied_at DATETIME NOT NULL DEFAULT (UTC_TIMESTAMP())
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Роли и права
-- ---------------------------------------------------------------------------
CREATE TABLE roles (
  id      TINYINT     NOT NULL PRIMARY KEY,
  name    VARCHAR(32) NOT NULL,
  clients SET('android','admin','web') NOT NULL   -- в какие клиенты роль может войти
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE role_permissions (
  role_id    TINYINT     NOT NULL,
  permission VARCHAR(48) NOT NULL,
  PRIMARY KEY (role_id, permission),
  CONSTRAINT fk_rp_role FOREIGN KEY (role_id) REFERENCES roles (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Пользователи
-- ---------------------------------------------------------------------------
CREATE TABLE users (
  id                 INT          NOT NULL AUTO_INCREMENT PRIMARY KEY,
  login              VARCHAR(50)  NOT NULL,
  name               VARCHAR(100) NOT NULL,
  role               TINYINT      NOT NULL,
  phone              VARCHAR(20)  NULL,
  email              VARCHAR(100) NULL,
  password_hash      VARCHAR(255) NULL,            -- argon2id в формате PHC; NULL — вход невозможен, пока пароль не задан
  is_active          TINYINT(1)   NOT NULL DEFAULT 1,
  can_edit_threshold TINYINT(1)   NOT NULL DEFAULT 0,
  failed_logins      INT          NOT NULL DEFAULT 0,
  last_failed_at     DATETIME     NULL,
  locked_until       DATETIME     NULL,
  created_at         DATETIME     NOT NULL DEFAULT (UTC_TIMESTAMP()),
  UNIQUE KEY uq_users_login (login),
  CONSTRAINT fk_users_role FOREIGN KEY (role) REFERENCES roles (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE auth_tokens (
  token_hash   BINARY(32) NOT NULL PRIMARY KEY,     -- BLAKE2b-256 от токена; сам токен в базе не хранится
  user_id      INT        NOT NULL,
  client       ENUM('android','admin','web') NOT NULL,
  created_at   DATETIME   NOT NULL,
  last_used_at DATETIME   NOT NULL,
  expires_at   DATETIME   NOT NULL,                 -- скользящий срок по типу клиента
  revoked_at   DATETIME   NULL,
  revoke_reason ENUM('logout','relogin','displaced','user_changed') NULL,  -- displaced: вошли с другого устройства, клиент получает -9
  device_uid   VARCHAR(64) NULL,                    -- идентификатор устройства клиента из user/login
  KEY idx_tokens_user (user_id, client),
  KEY idx_tokens_expires (expires_at),
  CONSTRAINT fk_tokens_user FOREIGN KEY (user_id) REFERENCES users (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Приборы
-- ---------------------------------------------------------------------------
CREATE TABLE devices (
  id               INT         NOT NULL AUTO_INCREMENT PRIMARY KEY,
  ser_num          VARCHAR(50) NOT NULL,
  name             VARCHAR(50) NULL,                -- модель для подписи во Viewer, например «ДКС-01»
  device_type      TINYINT     NOT NULL DEFAULT 1,
  battery          VARCHAR(50) NULL,                -- тип и напряжение, как вводит Admin-Panel
  battery_capacity INT         NULL,                -- ёмкость, мАч
  calibration_date DATE        NULL,
  last_maintenance DATE        NULL,
  status           TINYINT     NOT NULL DEFAULT 0,  -- 0 в работе, 1 обслуживание, 2 списан
  created_at       DATETIME    NOT NULL DEFAULT (UTC_TIMESTAMP()),
  UNIQUE KEY uq_devices_serial (ser_num)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Сессии
-- ---------------------------------------------------------------------------
CREATE TABLE sessions (
  id                 INT             NOT NULL AUTO_INCREMENT PRIMARY KEY,
  device_id          INT             NOT NULL,
  user_id            INT             NOT NULL,
  session_uid        BIGINT UNSIGNED NOT NULL,      -- session_token
  status             ENUM('active','closed','force_closed') NOT NULL DEFAULT 'active',
  start_time         DATETIME        NOT NULL,
  end_time           DATETIME        NULL,
  location_start_lat DOUBLE          NULL,
  location_start_lon DOUBLE          NULL,
  location_end_lat   DOUBLE          NULL,
  location_end_lon   DOUBLE          NULL,
  opened_by          INT             NULL,          -- админ, выдавший прибор; NULL — открыл сам геолог
  closed_by          ENUM('operator','admin','system','takeover','swap') NULL,
  closed_by_user     INT             NULL,
  flash_cleared_at   DATETIME        NULL,
  -- «одна активная сессия на прибор и на человека»: у закрытых сессий ключи NULL и не мешают
  live_device_key    INT AS (IF(status = 'active', device_id, NULL)) STORED,
  live_user_key      INT AS (IF(status = 'active', user_id,   NULL)) STORED,
  UNIQUE KEY uq_sessions_token (session_uid),
  UNIQUE KEY uq_sessions_live_device (live_device_key),
  UNIQUE KEY uq_sessions_live_user (live_user_key),
  KEY idx_sessions_device_time (device_id, start_time),
  KEY idx_sessions_user_time (user_id, start_time),
  KEY idx_sessions_time (start_time, end_time),
  CONSTRAINT fk_sessions_device FOREIGN KEY (device_id) REFERENCES devices (id),
  CONSTRAINT fk_sessions_user   FOREIGN KEY (user_id)   REFERENCES users (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Показания с телефона (Measurement Notify + GPS и время телефона)
-- ---------------------------------------------------------------------------
CREATE TABLE measurements (
  id              BIGINT           NOT NULL AUTO_INCREMENT PRIMARY KEY,
  session_id      INT              NOT NULL,
  device_id       INT              NOT NULL,
  `timestamp`     DATETIME         NOT NULL,        -- время замера на телефоне, UTC
  lat             DOUBLE           NULL,
  lon             DOUBLE           NULL,
  battery_percent TINYINT UNSIGNED NULL,            -- battery_level
  rad_type        TINYINT          NULL,            -- вид излучения; сейчас только гамма
  DER             FLOAT            NOT NULL,        -- ПЕД, мкЗв/ч
  dose            FLOAT            NULL,            -- доза, мкЗв
  acc_time        INT              NULL,            -- время накопления, с
  state           TINYINT UNSIGNED NULL,            -- биты неисправности датчиков
  alarm_triggered TINYINT UNSIGNED NULL,            -- биты тревоги прибора (Alarm_state)
  units           TINYINT          NULL,            -- код единиц; сейчас всегда мкЗв/ч
  received_at     DATETIME         NOT NULL,        -- когда дошло до сервера, UTC
  UNIQUE KEY uq_meas_session_ts (session_id, `timestamp`),   -- маршрут сессии и защита от повтора
  KEY idx_meas_device_time (device_id, `timestamp`),
  KEY idx_meas_time_der (`timestamp`, DER),
  KEY idx_meas_geo (lat, lon),
  CONSTRAINT fk_meas_session FOREIGN KEY (session_id) REFERENCES sessions (id) ON DELETE CASCADE,
  CONSTRAINT fk_meas_device  FOREIGN KEY (device_id)  REFERENCES devices (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- События из Flash (телефон по BLE, Admin-Panel по USB)
-- ---------------------------------------------------------------------------
CREATE TABLE device_events (
  id              BIGINT      NOT NULL AUTO_INCREMENT PRIMARY KEY,
  session_id      INT         NOT NULL,
  device_id       INT         NOT NULL,
  event_type      TINYINT     NOT NULL,             -- 0–9; тревоги: 3, 5, 9
  device_time_raw VARCHAR(20) NOT NULL,             -- время так, как записал прибор (местное)
  `timestamp`     DATETIME    NOT NULL,             -- то же время в UTC
  lat_raw         VARCHAR(12) NULL,                 -- координата так, как записал прибор
  lon_raw         VARCHAR(12) NULL,
  lat             DOUBLE      NULL,                 -- NULL, если прибор записал нули
  lon             DOUBLE      NULL,
  DER             FLOAT       NOT NULL,
  dose            FLOAT       NULL,
  acc_time        INT         NULL,
  event_num       INT         NULL,                 -- Event num из BLE; сбрасывается при очистке Flash
  event_hash      BINARY(32)  NOT NULL,             -- ключ повтора
  raw             VARBINARY(66) NULL,               -- сырые байты, необязательно
  package_id      CHAR(36)    NOT NULL,
  source          ENUM('bt','usb') NOT NULL,
  received_at     DATETIME    NOT NULL,
  UNIQUE KEY uq_events_device_hash (device_id, event_hash),
  KEY idx_events_session_time (session_id, `timestamp`),
  KEY idx_events_type_time (event_type, `timestamp`),
  KEY idx_events_geo (lat, lon),
  CONSTRAINT fk_events_session FOREIGN KEY (session_id) REFERENCES sessions (id) ON DELETE CASCADE,
  CONSTRAINT fk_events_device  FOREIGN KEY (device_id)  REFERENCES devices (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE upload_packages (
  package_id      CHAR(36) NOT NULL PRIMARY KEY,
  session_id      INT      NOT NULL,
  user_id         INT      NOT NULL,
  source          ENUM('bt','usb') NOT NULL,
  received_at     DATETIME NOT NULL,
  event_count     INT      NOT NULL,
  uploaded_count  INT      NOT NULL,
  duplicate_count INT      NOT NULL,
  rejected_count  INT      NOT NULL,
  client_notes    JSON     NULL,
  KEY idx_packages_session (session_id),
  CONSTRAINT fk_packages_session FOREIGN KEY (session_id) REFERENCES sessions (id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Настройки, нормы, тревоги, аудит
-- ---------------------------------------------------------------------------
CREATE TABLE settings (
  name       VARCHAR(48)  NOT NULL PRIMARY KEY,
  value      VARCHAR(255) NOT NULL,
  updated_at DATETIME     NOT NULL,
  updated_by INT          NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE thresholds (                           -- нормы по странам; пока не используется
  country_code   CHAR(2) NOT NULL,
  radiation_type ENUM('alpha','beta','gamma') NOT NULL,
  max_DER        FLOAT   NOT NULL,
  max_dose       FLOAT   NULL,
  effective_date DATE    NOT NULL,
  description    TEXT    NULL,
  PRIMARY KEY (country_code, radiation_type)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE alarms (                               -- журнал тревог; задел на будущее
  id                  INT      NOT NULL AUTO_INCREMENT PRIMARY KEY,
  measurement_id      BIGINT   NOT NULL,
  threshold_value     FLOAT    NOT NULL,
  notification_method ENUM('none','email','sms') NOT NULL DEFAULT 'none',
  acknowledged_by     INT      NULL,
  acknowledged_at     DATETIME NULL,
  notified            TINYINT(1) NOT NULL DEFAULT 0,
  created_at          DATETIME NOT NULL DEFAULT (UTC_TIMESTAMP()),
  KEY idx_alarms_created (created_at),
  CONSTRAINT fk_alarms_measurement FOREIGN KEY (measurement_id) REFERENCES measurements (id) ON DELETE CASCADE,
  CONSTRAINT fk_alarms_ack FOREIGN KEY (acknowledged_by) REFERENCES users (id) ON DELETE SET NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

CREATE TABLE audit_log (
  id         BIGINT      NOT NULL AUTO_INCREMENT PRIMARY KEY,
  ts         DATETIME    NOT NULL,
  actor_id   INT         NULL,                      -- NULL — действие сервера или неудачный вход
  action     VARCHAR(48) NOT NULL,                  -- user.login, session.open, measurements.export, ...
  session_id INT         NULL,
  device_id  INT         NULL,
  details    JSON        NULL,
  KEY idx_audit_ts (ts),
  KEY idx_audit_actor (actor_id, ts)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- ---------------------------------------------------------------------------
-- Начальные данные
-- ---------------------------------------------------------------------------
INSERT INTO roles (id, name, clients) VALUES
  (0, 'admin',    'admin,web'),
  (1, 'customs',  'android'),
  (2, 'manager',  'web'),
  (4, 'geologist','android');

INSERT INTO role_permissions (role_id, permission) VALUES
  (0, 'session.open'), (0, 'session.end'), (0, 'session.force_close'),
  (0, 'data.upload'), (0, 'data.view_all'), (0, 'live.view'),
  (0, 'users.manage'), (0, 'devices.manage'),
  (1, 'session.attach'), (1, 'data.upload'), (1, 'data.view_own'),
  (2, 'data.view_all'), (2, 'live.view'),
  (4, 'session.attach'), (4, 'session.start'), (4, 'session.end'),
  (4, 'session.swap_device'), (4, 'session.takeover'),
  (4, 'data.upload'), (4, 'data.view_own');

INSERT INTO settings (name, value, updated_at) VALUES
  ('der_threshold', '0.3', UTC_TIMESTAMP());

-- Первый администратор без пароля: задайте его командой
--   gusard.exe --set-password admin
INSERT INTO users (login, name, role) VALUES ('admin', 'Администратор', 0);

INSERT INTO schema_version (version) VALUES (1);
