-- ===========================================================================
-- 0008_role_workspace -- Phase 14 (enterprise role workspaces): two extra
-- permission codes so the sidebar nav and the page gate can treat the money
-- area and the audit trail as their own regions, plus the demo staff
-- passwords so the cashier and driver workspaces are actually signable.
--
-- Finance ops cleanup (wiki/finance.md 4.3, decided 2026-12-11): SD.FINANCE
-- moves OFF sd-role-manager onto the new SD-FINANCE role (0004 seeds the
-- role + its signable account sd.staff9), and SD-OWNER (sd.staff10) joins as
-- the executive approval tier. The distribution below is the one and only
-- place the grants are written - sidebar nav, auth_gate's route table and
-- the page handlers all read role_permissions at runtime, so this table IS
-- the gate's data. Every row is INSERT OR IGNORE with a unique (role_id,
-- permission_id) pair: re-running is a no-op and no pair can duplicate.
--   manager  = SELL, PRODUCT.MGMT, STOCK.ADJUST, REPORT.VIEW, USER.MGMT,
--              DISCOUNT, REFUND, SETTINGS, AUDIT          (no SD.FINANCE)
--   cashier  = SELL, DISCOUNT, REPORT.VIEW                (unchanged)
--   driver   = none                                        (unchanged)
--   finance  = REPORT.VIEW, SD.FINANCE
--   owner    = REPORT.VIEW, SD.FINANCE, SD.AUDIT
-- 0005_auth only armed sd.staff1, so sd.staff2/3/9/10 get the same demo hash
-- (salt webc2026 + posadmin1) when still blank - INSERT OR IGNORE and the
-- guarded UPDATE keep the file idempotent once applied.
-- ===========================================================================

INSERT OR IGNORE INTO permissions (id, perm_code, perm_name, module_name) VALUES
    ('sd-perm-9',  'SD.FINANCE', 'គ្រប់គ្រងហិរញ្ញវត្ថុ', 'finance'),
    ('sd-perm-10', 'SD.AUDIT',   'តាមដានកំណត់ត្រា', 'audit');

-- SD.FINANCE left the manager: sd-rp-m9 is deliberately NOT re-created
-- (INSERT OR IGNORE cannot remove a row an older deployment already has -
-- a live dev database that ran the pre-cleanup 0008 needs
--   DELETE FROM role_permissions WHERE id = 'sd-rp-m9';
-- once; fresh databases never get it).
INSERT OR IGNORE INTO role_permissions (id, role_id, permission_id) VALUES
    ('sd-rp-m10', 'sd-role-manager', 'sd-perm-10'),
    ('sd-rp-f4',  'sd-role-finance', 'sd-perm-4'),
    ('sd-rp-f9',  'sd-role-finance', 'sd-perm-9'),
    ('sd-rp-o4',  'sd-role-owner',   'sd-perm-4'),
    ('sd-rp-o9',  'sd-role-owner',   'sd-perm-9'),
    ('sd-rp-o10', 'sd-role-owner',   'sd-perm-10');

UPDATE users
   SET password_hash = 'webc2026$21a55faf92fddf66cd1d6c1f160c8c39535fdeb5fd1a0858332fb304814ca7ea'
 WHERE id IN ('sd-user-2', 'sd-user-3', 'sd-user-9', 'sd-user-10')
   AND (password_hash IS NULL OR password_hash = '');
