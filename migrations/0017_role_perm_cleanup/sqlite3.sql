-- ============================================================================
-- 0017_role_perm_cleanup -- one role family, full permission distribution.
--
-- 0016 seeded a second role family (ROLE_ADMIN/MANAGER/FINANCE/OWNER, codes
-- without the SD- prefix) that duplicates sd-role-manager/finance/owner and
-- holds zero permissions and zero user links - nothing in src/ reads those
-- codes. 0016 also seeded 12 enterprise permissions (FIN_*, PAYROLL_*,
-- EXP_*, POS_SHIFT_APPROVE) that were granted to NO role, so the gate could
-- never hand them out.
--
-- This migration:
--   1. re-points approval_rules.required_role_id at the sd-role-* family
--      (FK is ON DELETE RESTRICT, so the UPDATE must land first),
--   2. deletes the 4 orphan ROLE_* rows,
--   3. grants the 12 orphan permissions to the sd roles that own them:
--        manager = POS_SHIFT_APPROVE, EXP_APPROVE_MANAGER
--        finance = FIN_GL_POST, FIN_PERIOD_LOCK, FIN_BANK_RECON,
--                  FIN_BILL_PAY, PAYROLL_CREATE, EXP_APPROVE_FINANCE
--        owner   = FIN_BILL_APPROVE, PAYROLL_APPROVE, EXP_APPROVE_EXEC,
--                  FIN_INVESTOR_MANAGE
--        driver  = none (dashboard + deliveries are ungated by design)
--
-- After this file every seeded permission is reachable by at least one live
-- role and there is exactly one role family (SD-* codes) - the invariant
-- pos_test's seeder-hygiene block asserts.
-- NOTE: no semicolons inside comments (the runner splits on the semicolon).
-- ============================================================================

-- 1. approval rules move to the sd family before the orphans go away
UPDATE approval_rules SET required_role_id = 'sd-role-manager'
 WHERE required_role_id = 'ROLE_MANAGER';
UPDATE approval_rules SET required_role_id = 'sd-role-finance'
 WHERE required_role_id = 'ROLE_FINANCE';
UPDATE approval_rules SET required_role_id = 'sd-role-owner'
 WHERE required_role_id = 'ROLE_OWNER';

-- 2. drop the duplicate family (no user_roles, no role_permissions, and
--    after step 1 no approval_rules reference them)
DELETE FROM roles
 WHERE id IN ('ROLE_ADMIN', 'ROLE_MANAGER', 'ROLE_FINANCE', 'ROLE_OWNER');

-- 3. distribute the 12 orphaned permissions (INSERT OR IGNORE keeps the
--    unique (role_id, permission_id) pair duplicate-free on re-run)
INSERT OR IGNORE INTO role_permissions (id, role_id, permission_id) VALUES
    ('sd-rp-17-m1', 'sd-role-manager', 'PERM_SHIFT_APPROVE'),
    ('sd-rp-17-m2', 'sd-role-manager', 'PERM_EXP_MGR'),
    ('sd-rp-17-f1', 'sd-role-finance', 'PERM_GL_POST'),
    ('sd-rp-17-f2', 'sd-role-finance', 'PERM_PERIOD_LOCK'),
    ('sd-rp-17-f3', 'sd-role-finance', 'PERM_BANK_RECON'),
    ('sd-rp-17-f4', 'sd-role-finance', 'PERM_BILL_PAY'),
    ('sd-rp-17-f5', 'sd-role-finance', 'PERM_PAYROLL_RUN'),
    ('sd-rp-17-f6', 'sd-role-finance', 'PERM_EXP_FIN'),
    ('sd-rp-17-o1', 'sd-role-owner', 'PERM_BILL_APPROVE'),
    ('sd-rp-17-o2', 'sd-role-owner', 'PERM_PAYROLL_APPROVE'),
    ('sd-rp-17-o3', 'sd-role-owner', 'PERM_EXP_EXEC'),
    ('sd-rp-17-o4', 'sd-role-owner', 'PERM_INV_EQUITY');
