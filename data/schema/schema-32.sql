ALTER TABLE playlists ADD COLUMN folders TEXT NOT NULL DEFAULT '';

ALTER TABLE playlists ADD COLUMN bookmark_url TEXT NOT NULL DEFAULT '';

ALTER TABLE playlists ADD COLUMN bookmark_beginning_nanosec INTEGER NOT NULL DEFAULT 0;

ALTER TABLE playlists ADD COLUMN bookmark_position_ms INTEGER NOT NULL DEFAULT -1;

UPDATE schema_version SET version=32;
