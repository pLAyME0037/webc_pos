-- Phase 4 Layer 3 demo seeds (postgres), ported verbatim from the old
-- migrations/ data statements: 0005_auth, 0014_review_scale, 0016_finance_core, 0017_role_perm_cleanup
-- (trigger bodies, users_pos and *_new rebuild copies excluded geo comes from resource/geo_admin.tsv).
-- Runs in the bootstrap transaction via src/db/seed_demo.c, gated so it never re-seeds.

UPDATE users SET password_hash = 'webc2026$21a55faf92fddf66cd1d6c1f160c8c39535fdeb5fd1a0858332fb304814ca7ea' WHERE id = 'sd-user-1';

UPDATE product_reviews SET root_id = NULL, depth = 0 WHERE parent_id IS NULL;

UPDATE product_reviews r
SET root_id = CASE WHEN p.parent_id IS NULL THEN p.id ELSE p.parent_id END,
    depth = CASE WHEN p.parent_id IS NULL THEN 1 ELSE 2 END
FROM product_reviews p
WHERE p.id = r.parent_id;

UPDATE product_reviews r
SET like_count = x.c
FROM (SELECT review_id, COUNT(*) c FROM review_likes GROUP BY review_id) x
WHERE x.review_id = r.id;

UPDATE product_reviews r
SET reply_count = x.c
FROM (SELECT parent_id, COUNT(*) c FROM product_reviews
      WHERE parent_id IS NOT NULL AND deleted_at IS NULL
      GROUP BY parent_id) x
WHERE x.parent_id = r.id;

INSERT INTO product_review_stars (product_id, rating, count)
SELECT product_id, rating, COUNT(*)
FROM product_reviews
WHERE parent_id IS NULL AND rating IS NOT NULL AND deleted_at IS NULL
GROUP BY product_id, rating
ON CONFLICT DO NOTHING;

UPDATE products p
SET review_count = COALESCE(s.review_count, 0),
    rating_count = COALESCE(s.rating_count, 0),
    rating_sum = COALESCE(s.rating_sum, 0),
    comment_count = COALESCE(s.comment_count, 0)
FROM (
    SELECT product_id,
           SUM(CASE WHEN parent_id IS NULL THEN 1 ELSE 0 END) AS review_count,
           SUM(CASE WHEN parent_id IS NULL AND rating IS NOT NULL
                    THEN 1 ELSE 0 END) AS rating_count,
           COALESCE(SUM(CASE WHEN parent_id IS NULL THEN rating ELSE 0 END), 0)
               AS rating_sum,
           COUNT(*) AS comment_count
    FROM product_reviews
    WHERE deleted_at IS NULL
    GROUP BY product_id
) s
WHERE s.product_id = p.id;

INSERT INTO customer_interaction_kinds (interaction_id, kind)
SELECT id, kind FROM customer_interactions
ON CONFLICT DO NOTHING;

INSERT INTO journal_entries (id, entry_no, org_unit_id, period_id, entry_date,
                                       source_type, source_id, description, status, created_by) VALUES
    ('sd-je-open',  'JE-2026-0001', 'sd-ou-phm', 'FP-2026-01', '2026-01-01',
     'EQUITY_INFLOW', NULL, 'ទុនដំបូងរបស់ហាង', 'DRAFT', 'sd-user-1'),
    ('sd-je-sale',  'JE-2026-0002', 'sd-ou-phm', 'FP-2026-06', '2026-06-15',
     'POS_SALE', NULL, 'លក់តាម POS ពេញថ្ងៃ', 'DRAFT', 'sd-user-1'),
    ('sd-je-draft', 'JE-2026-0003', 'sd-ou-phm', 'FP-2026-12', '2026-12-01',
     'MANUAL_ADJ', NULL, 'សេសសល់សាច់ប្រាក់ (រង់ចាំពិនិត្យ)', 'DRAFT', 'sd-user-1') ON CONFLICT DO NOTHING;

INSERT INTO journal_lines (id, journal_entry_id, line_no, account_id, entry_type,
                                     currency_code, amount_minor, fx_rate_x100, base_amount_khr, memo) VALUES
    ('sd-jl-open-1', 'sd-je-open', 1, 'COA_1030', 'DEBIT',  'KHR', 50000000, 100, 50000000, NULL),
    ('sd-jl-open-2', 'sd-je-open', 2, 'COA_3010', 'CREDIT', 'KHR', 50000000, 100, 50000000, NULL),
    ('sd-jl-sale-1', 'sd-je-sale', 1, 'COA_1010', 'DEBIT',  'KHR', 1250000,  100, 1250000,  NULL),
    ('sd-jl-sale-2', 'sd-je-sale', 2, 'COA_4010', 'CREDIT', 'KHR', 1250000,  100, 1250000,  NULL),
    ('sd-jl-dr-1',   'sd-je-draft', 1, 'COA_6240', 'DEBIT',  'KHR', 5000,     100, 5000,     NULL),
    ('sd-jl-dr-2',   'sd-je-draft', 2, 'COA_1010', 'CREDIT', 'KHR', 5000,     100, 5000,     NULL) ON CONFLICT DO NOTHING;

UPDATE journal_entries
   SET status = 'POSTED', posted_by = 'sd-user-1',
       posted_at = now() - INTERVAL '150 days'
 WHERE id IN ('sd-je-open', 'sd-je-sale');

UPDATE approval_rules SET required_role_id = 'sd-role-manager'
 WHERE required_role_id = 'ROLE_MANAGER';

UPDATE approval_rules SET required_role_id = 'sd-role-finance'
 WHERE required_role_id = 'ROLE_FINANCE';

UPDATE approval_rules SET required_role_id = 'sd-role-owner'
 WHERE required_role_id = 'ROLE_OWNER';

DELETE FROM roles
 WHERE id IN ('ROLE_ADMIN', 'ROLE_MANAGER', 'ROLE_FINANCE', 'ROLE_OWNER');

INSERT INTO role_permissions (id, role_id, permission_id) VALUES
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
    ('sd-rp-17-o4', 'sd-role-owner', 'PERM_INV_EQUITY')
ON CONFLICT DO NOTHING;
