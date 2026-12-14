-- ============================================================================
-- POSTGRES IMPORT/EXPORT PROVENANCE (migration 0019_import_provenance)
-- See sqlite3.sql for the design notes (maker/checker batches, append-only
-- export logs, the guarded SoD transitions). Postgres variant: FK clauses
-- kept (0016 precedent), gen_random_uuid() default for hand inserts (the
-- app binds its own id so it never depends on lastval()).
--
-- No role_permissions grant here: postgres seeds no roles/permissions rows
-- at all (0004/0008 postgres are seedless/comment-only), so the owner's
-- SD.STOCK.ADJUST partner grant rides the sqlite + mysql demo-seed path
-- only - same precedent as 0008.
-- ============================================================================

CREATE TABLE IF NOT EXISTS import_batches (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    kind TEXT NOT NULL,                 -- import kind: 'stocks'
    file_name TEXT,
    file_sha256 TEXT NOT NULL,          -- SHA-256 of file_text, hex
    file_bytes BIGINT NOT NULL,
    file_text TEXT NOT NULL,            -- exact payload, re-parsed at approve
    maker_org TEXT,                     -- maker's session org (validation context)
    total_rows INTEGER NOT NULL DEFAULT 0,
    clean_rows INTEGER NOT NULL DEFAULT 0,
    reject_rows INTEGER NOT NULL DEFAULT 0,
    reject_report TEXT,                 -- "line\treason" per reject
    status TEXT NOT NULL DEFAULT 'pending'
        CHECK (status IN ('pending', 'applied', 'rejected')),
    maker_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    made_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    checker_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    checked_at TIMESTAMP NULL,
    applied_at TIMESTAMP NULL,
    applied_rows INTEGER NULL,
    unchanged_rows INTEGER NULL
);

CREATE TABLE IF NOT EXISTS export_logs (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    kind TEXT NOT NULL,                 -- 'stocks' / 'stock_movements'
    file_name TEXT,
    file_sha256 TEXT NOT NULL,          -- SHA-256 of the served CSV body
    bytes BIGINT NOT NULL,
    row_count INTEGER NULL,
    user_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP
);
