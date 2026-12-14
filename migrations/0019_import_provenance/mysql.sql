-- ============================================================================
-- MYSQL IMPORT/EXPORT PROVENANCE (migration 0019_import_provenance)
-- See sqlite3.sql for the design notes (maker/checker batches, append-only
-- export logs, the guarded SoD transitions). MySQL variant: no FK clauses
-- (0016 precedent - created_by is a plain column there), MEDIUMTEXT for
-- the staged payload (TEXT caps at 64KB, an import can be ~1024 rows).
-- ============================================================================

CREATE TABLE IF NOT EXISTS import_batches (
    id VARCHAR(36) PRIMARY KEY,
    kind VARCHAR(191) NOT NULL,             -- import kind: 'stocks'
    file_name VARCHAR(191),
    file_sha256 CHAR(64) NOT NULL,          -- SHA-256 of file_text, hex
    file_bytes BIGINT NOT NULL,
    file_text MEDIUMTEXT NOT NULL,          -- exact payload, re-parsed at approve
    maker_org VARCHAR(191),                 -- maker's session org (validation context)
    total_rows INT NOT NULL DEFAULT 0,
    clean_rows INT NOT NULL DEFAULT 0,
    reject_rows INT NOT NULL DEFAULT 0,
    reject_report TEXT,                     -- "line\treason" per reject
    status VARCHAR(16) NOT NULL DEFAULT 'pending'
        CHECK (status IN ('pending', 'applied', 'rejected')),
    maker_id VARCHAR(36) NOT NULL,
    made_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    checker_id VARCHAR(36),
    checked_at DATETIME NULL,
    applied_at DATETIME NULL,
    applied_rows INT NULL,
    unchanged_rows INT NULL
);

CREATE TABLE IF NOT EXISTS export_logs (
    id VARCHAR(36) PRIMARY KEY,
    kind VARCHAR(191) NOT NULL,             -- 'stocks' / 'stock_movements'
    file_name VARCHAR(191),
    file_sha256 CHAR(64) NOT NULL,          -- SHA-256 of the served CSV body
    bytes BIGINT NOT NULL,
    row_count INT NULL,
    user_id VARCHAR(36) NOT NULL,
    at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

-- SoD partner for the manager (see sqlite3.sql header comment): only the
-- manager role holds SD.STOCK.ADJUST after 0004/0008, so the owner gets
-- it too and a maker can always find a checker.
INSERT IGNORE INTO role_permissions (id, role_id, permission_id, created_at) VALUES
    ('sd-rp-o3', 'sd-role-owner', 'sd-perm-3',
     DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY));
