-- ============================================================================
-- 0015_activity_blame -- MySQL/MariaDB port (in-place ALTERs, no triggers).
-- TEXT cannot back a plain index in MySQL, so the columns that participate
-- in the tracker indexes are narrowed to VARCHAR first.
-- ============================================================================

ALTER TABLE audit_logs
    ADD COLUMN actor_role TEXT NULL,
    ADD COLUMN ip TEXT NULL,
    ADD COLUMN user_agent TEXT NULL,
    ADD COLUMN request_path TEXT NULL,
    ADD COLUMN reason TEXT NULL,
    ADD COLUMN severity VARCHAR(16) NOT NULL DEFAULT 'INFO',
    ADD COLUMN source VARCHAR(16) NOT NULL DEFAULT 'POS';

-- table_name/severity are indexed below - TEXT would exceed the 3072-byte
-- key limit.
ALTER TABLE audit_logs
    MODIFY COLUMN table_name VARCHAR(64) NOT NULL;

CREATE INDEX idx_audit_logs_created
    ON audit_logs(created_at, id);
CREATE INDEX idx_audit_logs_user
    ON audit_logs(user_id, created_at, id);
CREATE INDEX idx_audit_logs_table
    ON audit_logs(table_name, created_at, id);
CREATE INDEX idx_audit_logs_severity
    ON audit_logs(severity, created_at, id);

ALTER TABLE customer_interactions
    ADD COLUMN visitor_id VARCHAR(36) NULL,
    ADD COLUMN source VARCHAR(16) NOT NULL DEFAULT 'POS';

CREATE INDEX idx_customer_interactions_visitor
    ON customer_interactions(visitor_id, created_at, id);
CREATE INDEX idx_customer_interactions_source
    ON customer_interactions(source, kind, created_at, id);

-- The FK <select> engine scopes every option list to deleted_at IS NULL,
-- interaction_kind_dicts (0014) is a fixed enum and never needed one.
ALTER TABLE interaction_kind_dicts
    ADD COLUMN deleted_at DATETIME NULL;
