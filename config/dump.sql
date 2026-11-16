-- MySQL dump 10.13  Distrib 8.2.0, for Win64 (x86_64)
--
-- Host: localhost    Database: guard
-- ------------------------------------------------------
-- Server version	8.2.0

/*!40101 SET @OLD_CHARACTER_SET_CLIENT=@@CHARACTER_SET_CLIENT */;
/*!40101 SET @OLD_CHARACTER_SET_RESULTS=@@CHARACTER_SET_RESULTS */;
/*!40101 SET @OLD_COLLATION_CONNECTION=@@COLLATION_CONNECTION */;
/*!50503 SET NAMES utf8mb4 */;
/*!40103 SET @OLD_TIME_ZONE=@@TIME_ZONE */;
/*!40103 SET TIME_ZONE='+00:00' */;
/*!40014 SET @OLD_UNIQUE_CHECKS=@@UNIQUE_CHECKS, UNIQUE_CHECKS=0 */;
/*!40014 SET @OLD_FOREIGN_KEY_CHECKS=@@FOREIGN_KEY_CHECKS, FOREIGN_KEY_CHECKS=0 */;
/*!40101 SET @OLD_SQL_MODE=@@SQL_MODE, SQL_MODE='NO_AUTO_VALUE_ON_ZERO' */;
/*!40111 SET @OLD_SQL_NOTES=@@SQL_NOTES, SQL_NOTES=0 */;

--
-- Table structure for table `alarms`
--

DROP TABLE IF EXISTS `alarms`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `alarms` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT 'ID тревоги',
  `measurement_id` bigint NOT NULL COMMENT 'Измерение с превышением',
  `threshold_value` float NOT NULL COMMENT 'Превышенный порог',
  `notification_method` enum('none','email','sms') DEFAULT 'none' COMMENT 'Способ уведомления',
  `acknowledged_by` int DEFAULT NULL COMMENT 'Кто подтвердил тревогу',
  `acknowledged_at` datetime DEFAULT NULL COMMENT 'Когда подтверждена',
  `notified` tinyint(1) DEFAULT '0' COMMENT 'Уведомление отправлено',
  `created_at` datetime DEFAULT CURRENT_TIMESTAMP COMMENT 'Время создания записи',
  PRIMARY KEY (`id`),
  KEY `idx_alarms_measurement` (`measurement_id`),
  KEY `idx_alarms_acknowledged` (`acknowledged_by`),
  KEY `idx_alarms_created` (`created_at`),
  CONSTRAINT `alarms_ibfk_1` FOREIGN KEY (`measurement_id`) REFERENCES `measurements` (`id`) ON DELETE CASCADE,
  CONSTRAINT `alarms_ibfk_2` FOREIGN KEY (`acknowledged_by`) REFERENCES `users` (`id`) ON DELETE SET NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `alarms`
--

LOCK TABLES `alarms` WRITE;
/*!40000 ALTER TABLE `alarms` DISABLE KEYS */;
/*!40000 ALTER TABLE `alarms` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `devices`
--

DROP TABLE IF EXISTS `devices`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `devices` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT 'Внутренний ID прибора',
  `ser_num` varchar(50) NOT NULL COMMENT 'Серийный номер прибора (уникальный)',
  `device_type` tinyint NOT NULL DEFAULT '1' COMMENT 'Тип прибора (резерв)',
  `battery_capacity` int DEFAULT NULL COMMENT 'Емкость аккумулятора (мАч)',
  `calibration_date` date DEFAULT NULL COMMENT 'Дата последней калибровки',
  `last_maintenance` date DEFAULT NULL COMMENT 'Дата последнего ТО',
  `status` tinyint DEFAULT '0',
  `created_at` datetime DEFAULT CURRENT_TIMESTAMP COMMENT 'Дата регистрации в системе',
  PRIMARY KEY (`id`),
  UNIQUE KEY `ser_num` (`ser_num`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `devices`
--

LOCK TABLES `devices` WRITE;
/*!40000 ALTER TABLE `devices` DISABLE KEYS */;
/*!40000 ALTER TABLE `devices` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `measurements`
--

DROP TABLE IF EXISTS `measurements`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `measurements` (
  `id` bigint NOT NULL AUTO_INCREMENT COMMENT 'ID измерения',
  `session_id` int NOT NULL COMMENT 'Сессия',
  `timestamp` datetime NOT NULL COMMENT 'Время измерения',
  `lat` float NOT NULL COMMENT 'Широта',
  `lon` float NOT NULL COMMENT 'Долгота',
  `battery_percent` tinyint unsigned DEFAULT NULL COMMENT 'Заряд батареи (%)',
  `rad_type` tinyint DEFAULT NULL,
  `DER` float NOT NULL COMMENT 'Мощность эквивалентной дозы (ПЭД)',
  `dose` float DEFAULT NULL COMMENT 'Накопленная доза',
  `acc_time` int DEFAULT NULL COMMENT 'Время накопления (сек)',
  `state` tinyint(1) DEFAULT NULL COMMENT 'Состояние прибора (тестовый байт)',
  `alarm_triggered` tinyint(1) DEFAULT '0' COMMENT 'Флаг превышения порога',
  `units` tinyint DEFAULT NULL,
  PRIMARY KEY (`id`),
  KEY `idx_measurements_session` (`session_id`),
  KEY `idx_measurements_time` (`timestamp`),
  KEY `idx_measurements_alarm` (`alarm_triggered`),
  CONSTRAINT `measurements_ibfk_1` FOREIGN KEY (`session_id`) REFERENCES `sessions` (`id`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `measurements`
--

LOCK TABLES `measurements` WRITE;
/*!40000 ALTER TABLE `measurements` DISABLE KEYS */;
/*!40000 ALTER TABLE `measurements` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sessions`
--

DROP TABLE IF EXISTS `sessions`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sessions` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT 'ID сессии',
  `device_id` int NOT NULL COMMENT 'ID прибора (ссылка на devices.id)',
  `user_id` int NOT NULL COMMENT 'ID исполнителя',
  `start_time` datetime NOT NULL COMMENT 'Время начала сессии',
  `end_time` datetime DEFAULT NULL COMMENT 'Время окончания сессии',
  `location_start_lat` float DEFAULT NULL COMMENT 'Широта начала работы',
  `location_start_lon` float DEFAULT NULL COMMENT 'Долгота начала работы',
  `location_end_lat` float DEFAULT NULL COMMENT 'Широта окончания работы',
  `location_end_lon` float DEFAULT NULL COMMENT 'Долгота окончания работы',
  `session_uid` bigint unsigned DEFAULT NULL,
  PRIMARY KEY (`id`),
  KEY `idx_sessions_device` (`device_id`),
  KEY `idx_sessions_user` (`user_id`),
  KEY `idx_sessions_time` (`start_time`,`end_time`),
  CONSTRAINT `sessions_ibfk_1` FOREIGN KEY (`device_id`) REFERENCES `devices` (`id`) ON DELETE RESTRICT,
  CONSTRAINT `sessions_ibfk_2` FOREIGN KEY (`user_id`) REFERENCES `users` (`id`) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sessions`
--

LOCK TABLES `sessions` WRITE;
/*!40000 ALTER TABLE `sessions` DISABLE KEYS */;
/*!40000 ALTER TABLE `sessions` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `thresholds`
--

DROP TABLE IF EXISTS `thresholds`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `thresholds` (
  `country_code` char(2) NOT NULL COMMENT 'Код страны (RU, KZ, BY, ...)',
  `radiation_type` enum('alpha','beta','gamma') NOT NULL COMMENT 'Тип излучения',
  `max_DER` float NOT NULL COMMENT 'Макс. мощность дозы',
  `max_dose` float DEFAULT NULL COMMENT 'Макс. накопленная доза',
  `effective_date` date NOT NULL COMMENT 'Дата вступления в силу',
  `description` text COMMENT 'Описание нормы',
  PRIMARY KEY (`country_code`,`radiation_type`),
  KEY `idx_thresholds_country` (`country_code`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `thresholds`
--

LOCK TABLES `thresholds` WRITE;
/*!40000 ALTER TABLE `thresholds` DISABLE KEYS */;
/*!40000 ALTER TABLE `thresholds` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `users`
--

DROP TABLE IF EXISTS `users`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `users` (
  `id` int NOT NULL AUTO_INCREMENT,
  `login` varchar(50) NOT NULL,
  `name` varchar(100) NOT NULL,
  `role` tinyint NOT NULL DEFAULT '2',
  `phone` varchar(20) DEFAULT NULL,
  `email` varchar(100) DEFAULT NULL,
  `password` binary(32) DEFAULT NULL,
  `is_active` int DEFAULT '1',
  `created_at` datetime DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `login` (`login`)
) ENGINE=InnoDB AUTO_INCREMENT=11 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `users`
--

LOCK TABLES `users` WRITE;
/*!40000 ALTER TABLE `users` DISABLE KEYS */;
INSERT INTO `users` VALUES (7,'admin','andrey',0,NULL,NULL,_binary '\�\Z\�x�(���:\�#I\�+r�80|�\��\�$',1,'2026-08-03 15:13:27'),(8,'test0','andy',1,'12324r3t','12344',_binary 'db\�h\�\�ݟ�\�4ǈF��D�\�\��o�\rR\��^',1,'2026-08-03 16:21:35'),(9,'test10','andy',1,'12324r3t','12344',_binary 'db\�h\�\�ݟ�\�4ǈF��D�\�\��o�\rR\��^',1,'2026-08-03 17:19:48'),(10,'work','worker',1,NULL,NULL,_binary 'e\�K\�52�xLH�u�\�󦂲qh�\�tK,\��\�#7\�',1,'2026-08-04 16:25:58');
/*!40000 ALTER TABLE `users` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Dumping events for database 'guard'
--

--
-- Dumping routines for database 'guard'
--
/*!50003 DROP FUNCTION IF EXISTS `device_serial_to_id` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` FUNCTION `device_serial_to_id`(p_serial VARCHAR(50)) RETURNS int
    DETERMINISTIC
BEGIN
    DECLARE d_id INT DEFAULT -2;
    
    -- Ищем id устройства по серийному номеру
    SELECT id INTO d_id 
    FROM devices 
    WHERE ser_num = p_serial 
    LIMIT 1;
    RETURN d_id;
END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `ch_passw` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = cp866 */ ;
/*!50003 SET character_set_results = cp866 */ ;
/*!50003 SET collation_connection  = cp866_general_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `ch_passw`(
    IN p_id INT,
    IN p_old_psw VARCHAR(64),
    IN p_new_psw VARCHAR(64)
)
BEGIN
    DECLARE v_cnt INT DEFAULT 0;

    
    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        SELECT -2 AS status, 'Internal database error' AS msg;
    END;

    
    SELECT COUNT(*)
    INTO v_cnt
    FROM users
    WHERE id = p_id
      AND password_hash = SHA2(p_old_psw, 256)
      AND is_active = 1;

    IF v_cnt = 0 THEN
        SELECT -1 AS status, 'Invalid user ID or old password' AS msg;
    ELSE
        UPDATE users
        SET password_hash = SHA2(p_new_psw, 256)
        WHERE id = p_id;

        SELECT 0 AS status, 'Password changed successfully' AS msg;
    END IF;
END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `create_session` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `create_session`(
    IN p_user_id INT,
    IN p_device_serial VARCHAR(50),
    IN p_lat_start FLOAT,
    IN p_lon_start FLOAT
)
proc: BEGIN

    DECLARE v_user_active INT DEFAULT 0;
    DECLARE v_open_sessions INT DEFAULT 0;
    DECLARE v_device_id INT DEFAULT -2;
	DECLARE v_session_uid BIGINT default 0;
    -- 1. Получаем ID устройства
    SET v_device_id = device_serial_to_id(p_device_serial);
	set v_session_uid = UUID_SHORT();
    IF v_device_id < 0 THEN
        SELECT -4 AS status;
        LEAVE proc;
    END IF;

    -- 2. Проверяем пользователя
    SELECT IFNULL(MAX(is_active), 0)
    INTO v_user_active
    FROM users
    WHERE id = p_user_id;

    IF v_user_active = 0 THEN
        SELECT -2 AS status;
        LEAVE proc;
    END IF;

    -- 3. Проверяем открытые сессии пользователя или устройства
    SELECT COUNT(*)
    INTO v_open_sessions
    FROM sessions
    WHERE (user_id = p_user_id OR device_id = v_device_id)
      AND end_time IS NULL;

    IF v_open_sessions > 0 THEN
        SELECT -4 AS status;
        LEAVE proc;
    END IF;

    -- 4. Создаем новую сессию
    INSERT INTO sessions (
        user_id,
        device_id,
        start_time,
        location_start_lat,
        location_start_lon,
        session_uid
    )
    VALUES (
        p_user_id,
        v_device_id,
        NOW(),
        p_lat_start,
        p_lon_start,
        v_session_uid
    );

    -- 5. Успешно
    SELECT 
		0 AS status, 
		v_session_uid as sid;

END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `create_user` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `create_user`(IN p_json JSON)
BEGIN
    DECLARE v_login VARCHAR(50);
    DECLARE v_name VARCHAR(100);
    DECLARE v_role TINYINT;
    DECLARE v_phone VARCHAR(20);
    DECLARE v_email VARCHAR(100);
    DECLARE v_password VARCHAR(255);
    DECLARE v_id INT;
--    DECLARE v_token VARCHAR(36);

    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        SELECT -2 AS status;
    END;

    SET v_login    = JSON_UNQUOTE(JSON_EXTRACT(p_json, '$.login'));
    SET v_name     = JSON_UNQUOTE(JSON_EXTRACT(p_json, '$.name'));
    SET v_role     = CAST(JSON_UNQUOTE(JSON_EXTRACT(p_json, '$.role')) AS UNSIGNED);
    SET v_phone    = JSON_UNQUOTE(JSON_EXTRACT(p_json, '$.phone'));
    SET v_email    = JSON_UNQUOTE(JSON_EXTRACT(p_json, '$.email'));
    SET v_password = JSON_UNQUOTE(JSON_EXTRACT(p_json, '$.password'));

    IF v_login IS NULL OR v_login = '' OR
       v_password IS NULL OR v_password = '' OR
       v_name IS NULL OR v_name = '' THEN
        SELECT -4 AS status;

    ELSEIF v_role NOT IN (0,1,2) THEN
        SELECT -6 AS status;

    ELSEIF EXISTS (SELECT 1 FROM users WHERE login = v_login) THEN
        SELECT -8 AS status;


    ELSE
        INSERT INTO users
            (login, name, role, phone, email, password)
        VALUES
            (v_login, v_name, v_role, v_phone, v_email, UNHEX(SHA2(v_password, 256)));

        SET v_id = LAST_INSERT_ID();
--        SET v_token = UUID();

        SELECT
            0 AS status,
            v_id AS id,
--            v_token AS token,
            v_role AS role;
    END IF;
END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `device_create` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `device_create`(
	in p_serial varchar(50),
    in p_type int,
    in p_status int
)
proc:BEGIN
declare v_exist_id int default -1;
	set v_exist_id = device_serial_to_id(p_serial);
    if v_exist_id > 0 then
		select -2 as status;
        leave proc;
    end if;
	insert into devices (
		ser_num,
        device_type,
        status,
        created_at
    ) values(
		p_serial,
        p_type,
        p_status,
        now()
    );
    select 0 as status;
END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `device_edit` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `device_edit`(
	in p_id int,
    in p_battary int,
    in p_date_calib varchar(10),
    in p_last_mtn varchar(10),
    in p_status int
)
proc :BEGIN
	DECLARE v_exists INT;
    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        SELECT -2 AS status;
    END;
    SELECT COUNT(*)
    INTO v_exists
    FROM devices
    WHERE id = p_id;
    if(v_exists=0)then
		select -4 as status;
        leave proc;
    end if;
 UPDATE devices
    SET
        battery_capacity = CASE WHEN 
			p_battary IS NULL THEN battery_capacity 
            ELSE p_battary 
		END,
        -- MySQL автоматично конвертує 'YYYY-MM-DD' рядок у DATE
        calibration_date = CASE WHEN 
			p_date_calib IS NULL THEN calibration_date 
            ELSE trim(p_date_calib)
		END,
        last_maintenance = CASE WHEN 
			p_last_mtn IS NULL THEN last_maintenance 
            ELSE trim(p_last_mtn)
		END,
        status = CASE WHEN 
			p_status IS NULL THEN status 
            ELSE p_status 
		END
    WHERE id = p_id;
    select 0 as status;
END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `login_user` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `login_user`(IN p_json JSON)
BEGIN
    DECLARE v_user      VARCHAR(50);
    DECLARE v_password  VARCHAR(255);
    DECLARE v_hash      BINARY(32);

    DECLARE v_id        INT DEFAULT NULL;
    DECLARE v_role      INT;

    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        SELECT -2 AS status;
    END;

    -- Extract JSON
    SET v_user     = TRIM(p_json->>'$.user');
    SET v_password = p_json->>'$.password';

    -- Validate input
    IF v_user IS NULL OR v_user = ''
       OR v_password IS NULL OR v_password = '' THEN

        SELECT -4 AS status;

    ELSE

        SET v_hash = UNHEX(SHA2(v_password,256));

        SET v_id = NULL;

        SELECT
            id,
            role
        INTO
            v_id,
            v_role
        FROM users
        WHERE login = v_user
          AND password = v_hash
          AND is_active = 1
        LIMIT 1;

        IF v_id IS NULL THEN

            SELECT -6 AS status;

        ELSE

            SELECT
                0      AS status,
                v_id   AS id,
                v_role AS role;

        END IF;

    END IF;

END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `start_session` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `start_session`(
    IN p_ser_num VARCHAR(50),
    IN p_user_id INT
)
BEGIN
    DECLARE v_device_id INT default -2;
    DECLARE v_open_sessions INT DEFAULT 0;
	DECLARE v_session_uid BIGINT default 0;
    -- Step 1: Get device_id
    set v_device_id=device_serial_to_id(p_ser_num);
	set v_session_uid = UUID_SHORT();

    -- Device not found
    IF v_device_id < 0  THEN
        SELECT -4 AS status; -- device not found

    ELSE
        -- Step 2: Check open sessions for device OR user
        SELECT COUNT(*) INTO v_open_sessions
        FROM sessions
        WHERE end_time IS NULL
          AND (device_id = v_device_id OR user_id = p_user_id);

        IF v_open_sessions > 0 THEN
            -- Either device or user already has an open session
            SELECT -5 AS status;

        ELSE
            -- Step 3: Insert new session
            INSERT INTO sessions (
                device_id,
                user_id	,
                start_time,
                session_uid
            )
            VALUES (
                v_device_id,
                p_user_id,
                NOW(),
                v_session_uid
            );

            SELECT 
				0 AS status,
                v_session_uid as sid;
            
        END IF;

    END IF;

END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!50003 DROP PROCEDURE IF EXISTS `user_edit` */;
/*!50003 SET @saved_cs_client      = @@character_set_client */ ;
/*!50003 SET @saved_cs_results     = @@character_set_results */ ;
/*!50003 SET @saved_col_connection = @@collation_connection */ ;
/*!50003 SET character_set_client  = utf8mb4 */ ;
/*!50003 SET character_set_results = utf8mb4 */ ;
/*!50003 SET collation_connection  = utf8mb4_0900_ai_ci */ ;
/*!50003 SET @saved_sql_mode       = @@sql_mode */ ;
/*!50003 SET sql_mode              = 'ONLY_FULL_GROUP_BY,STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION' */ ;
DELIMITER ;;
CREATE DEFINER=`root`@`localhost` PROCEDURE `user_edit`(
    IN p_id INT,
    IN p_name VARCHAR(100),
    IN p_phone VARCHAR(20),
    IN p_email VARCHAR(100),
    IN p_password VARCHAR(255),
    IN p_role TINYINT,
    IN p_is_active INT,
    IN p_is_admin BOOLEAN
)
BEGIN
    DECLARE v_exists INT;

    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        SELECT -2 AS status;
    END;

    -- Check user exists
    SELECT COUNT(*)
    INTO v_exists
    FROM users
    WHERE id = p_id;

    IF v_exists = 0 THEN
        SELECT -6 AS status;
    ELSE

        UPDATE users
        SET
            name = CASE
                WHEN p_name IS NULL THEN name
                ELSE TRIM(p_name)
            END,

            phone = CASE
                WHEN p_phone IS NULL THEN phone
                ELSE TRIM(p_phone)
            END,

            email = CASE
                WHEN p_email IS NULL THEN email
                ELSE TRIM(p_email)
            END,

            password = CASE
                WHEN p_password IS NULL
                     OR TRIM(p_password) = ''
                THEN password
                ELSE UNHEX(SHA2(p_password,256))
            END,

            role = CASE
                WHEN p_is_admin = TRUE
                     AND p_role IS NOT NULL
                THEN p_role
                ELSE role
            END,

            is_active = CASE
                WHEN p_is_admin = TRUE
                     AND p_is_active IS NOT NULL
                THEN p_is_active
                ELSE is_active
            END

        WHERE id = p_id;

        SELECT 0 AS status;

    END IF;
END ;;
DELIMITER ;
/*!50003 SET sql_mode              = @saved_sql_mode */ ;
/*!50003 SET character_set_client  = @saved_cs_client */ ;
/*!50003 SET character_set_results = @saved_cs_results */ ;
/*!50003 SET collation_connection  = @saved_col_connection */ ;
/*!40103 SET TIME_ZONE=@OLD_TIME_ZONE */;

/*!40101 SET SQL_MODE=@OLD_SQL_MODE */;
/*!40014 SET FOREIGN_KEY_CHECKS=@OLD_FOREIGN_KEY_CHECKS */;
/*!40014 SET UNIQUE_CHECKS=@OLD_UNIQUE_CHECKS */;
/*!40101 SET CHARACTER_SET_CLIENT=@OLD_CHARACTER_SET_CLIENT */;
/*!40101 SET CHARACTER_SET_RESULTS=@OLD_CHARACTER_SET_RESULTS */;
/*!40101 SET COLLATION_CONNECTION=@OLD_COLLATION_CONNECTION */;
/*!40111 SET SQL_NOTES=@OLD_SQL_NOTES */;

-- Dump completed on 2026-11-16 14:32:15
