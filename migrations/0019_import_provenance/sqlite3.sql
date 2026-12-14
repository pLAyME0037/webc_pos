-- ============================================================================
-- SQLITE3 IMPORT/EXPORT PROVENANCE (migration 0019_import_provenance)
-- Depends on: 0002_users (users.id), 0004_seed_pos (roles + permissions for
-- the maker/checker grant), 0016_finance_core (audit-table style).
--
-- UI/UX drive Stage D (wiki/finance.md): a CSV import becomes a maker/
-- checker batch - the maker uploads and stages, a SECOND user approves,
-- and only then does stock_move() run - while every CSV export appends an
-- immutable provenance row (payload SHA-256, user, timestamp).
--
-- Immutability rules (the discipline journal_lines already follows):
--   * export_logs is append-only: one row per download, never updated.
--   * import_batches' payload columns (file_text, file_sha256, file_bytes,
--     counts, reject_report, maker_id, made_at) are written ONCE at
--     staging; only the lifecycle columns change, and only through the
--     guarded UPDATEs in stock_csv.c whose WHERE clause carries
--     status='pending' AND maker_id != checker - the SoD transition is
--     atomic, a raced second approve simply matches 0 rows.
--
-- Maker/checker needs TWO users holding SD.STOCK.ADJUST; 0004 grants it
-- only to the manager role, so the owner role gets it here too (demo
-- seed path: sqlite + mysql, same as 0004/0008; postgres seeds no role
-- rows at all - see 0008's comment-only file).
-- ============================================================================

CREATE TABLE IF NOT EXISTS import_batches (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    kind TEXT NOT NULL,                 -- import kind: 'stocks' (more later)
    file_name TEXT,
    file_sha256 TEXT NOT NULL,          -- SHA-256 of file_text, hex
    file_bytes INTEGER NOT NULL,
    file_text TEXT NOT NULL,            -- exact payload, re-parsed at approve
    maker_org TEXT,                     -- maker's session org (validation context)
    total_rows INTEGER NOT NULL DEFAULT 0,
    clean_rows INTEGER NOT NULL DEFAULT 0,
    reject_rows INTEGER NOT NULL DEFAULT 0,
    reject_report TEXT,                 -- "line\treason" per reject, what the maker saw
    status TEXT NOT NULL DEFAULT 'pending'
        CHECK (status IN ('pending', 'applied', 'rejected')),
    maker_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    made_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    checker_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    checked_at TEXT,
    applied_at TEXT,
    applied_rows INTEGER,
    unchanged_rows INTEGER
);

CREATE TABLE IF NOT EXISTS export_logs (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    kind TEXT NOT NULL,                 -- 'stocks' / 'stock_movements'
    file_name TEXT,
    file_sha256 TEXT NOT NULL,          -- SHA-256 of the served CSV body
    bytes INTEGER NOT NULL,
    row_count INTEGER,
    user_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

-- SoD partner for the manager (see header comment).
INSERT OR IGNORE INTO role_permissions (id, role_id, permission_id) VALUES
    ('sd-rp-o3', 'sd-role-owner', 'sd-perm-3');
