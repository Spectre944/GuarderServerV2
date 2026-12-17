-- Apply once after 001_schema.sql. MySQL 8.
ALTER TABLE device_events MODIFY acc_time INT UNSIGNED NULL;
ALTER TABLE upload_packages ADD COLUMN payload_hash BINARY(32) NULL;
INSERT INTO schema_version (version) VALUES (2);
