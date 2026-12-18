-- Apply once after 002_events.sql. Measurement Notify supplies uint32 seconds.
ALTER TABLE measurements MODIFY acc_time INT UNSIGNED NULL;
INSERT INTO schema_version (version) VALUES (3);
