-- ============================================================================
-- 0015_activity_blame -- PostgreSQL port (in-place ALTERs + indexes).
-- ============================================================================

ALTER TABLE audit_logs
    ADD COLUMN actor_role TEXT NULL,
    ADD COLUMN ip TEXT NULL,
    ADD COLUMN user_agent TEXT NULL,
    ADD COLUMN request_path TEXT NULL,
    ADD COLUMN reason TEXT NULL,
    ADD COLUMN severity TEXT NOT NULL DEFAULT 'INFO',
    ADD COLUMN source TEXT NOT NULL DEFAULT 'POS';

CREATE INDEX idx_audit_logs_created
    ON audit_logs(created_at DESC, id DESC);
CREATE INDEX idx_audit_logs_user
    ON audit_logs(user_id, created_at DESC, id DESC);
CREATE INDEX idx_audit_logs_table
    ON audit_logs(table_name, created_at DESC, id DESC);
CREATE INDEX idx_audit_logs_severity
    ON audit_logs(severity, created_at DESC, id DESC);

ALTER TABLE customer_interactions
    ADD COLUMN visitor_id TEXT NULL,
    ADD COLUMN source TEXT NOT NULL DEFAULT 'POS';

-- The FK <select> engine scopes every option list to deleted_at IS NULL,
-- interaction_kind_dicts (0014) is a fixed enum and never needed one.
ALTER TABLE interaction_kind_dicts ADD COLUMN deleted_at TIMESTAMP NULL;

CREATE INDEX idx_customer_interactions_visitor
    ON customer_interactions(visitor_id, created_at DESC, id DESC);
CREATE INDEX idx_customer_interactions_source
    ON customer_interactions(source, kind, created_at DESC, id DESC);
