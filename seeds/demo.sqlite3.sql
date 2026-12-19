-- Phase 4 Layer 3 demo seeds (sqlite3), ported verbatim from the old
-- migrations/ data statements: 0004_seed_pos, 0005_auth, 0007_users_contact, 0008_role_workspace, 0012_product_content, 0014_review_scale, 0016_finance_core, 0017_role_perm_cleanup, 0019_import_provenance
-- (trigger bodies, users_pos and *_new rebuild copies excluded geo comes from resource/geo_admin.tsv).
-- Runs in the bootstrap transaction via src/db/seed_demo.c, gated so it never re-seeds.

INSERT OR IGNORE INTO org_units (id, parent_id, ou_code, ou_name, ou_type_dict_id, created_at) VALUES
    ('sd-ou-phm', NULL, 'SD-MAIN', 'ហាងកណ្តាលភ្នំពេញ', 'BRANCH',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-300 days'));

INSERT OR IGNORE INTO categories (id, parent_id, cat_code, name, created_at) VALUES
    ('sd-cat-1', NULL, 'SD-CAT-01', 'ទូរស័ព្ទ', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-280 days')),
    ('sd-cat-2', NULL, 'SD-CAT-02', 'កុំព្យូទ័រ', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-280 days')),
    ('sd-cat-3', NULL, 'SD-CAT-03', 'គ្រឿងបន្លាស់', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-280 days')),
    ('sd-cat-4', NULL, 'SD-CAT-04', 'អាគុយ និងថ្ម', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-280 days')),
    ('sd-cat-5', NULL, 'SD-CAT-05', 'ឧបករណ៍ការពារ', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-280 days'));

INSERT OR IGNORE INTO products (id, category_id, product_type_dict_id, sku, name,
                                base_currency, base_price_minor, cost_price_minor,
                                tax_rate_bps, created_at)
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 50)
SELECT 'sd-prod-' || printf('%03d', n),
       'sd-cat-' || ((n - 1) % 5 + 1),
       'PHYSICAL',
       'SD-P-' || printf('%03d', n),
       (SELECT w.label FROM
            (SELECT 1 AS i, 'ស្តង់ដារ' AS label UNION ALL
             SELECT 2, 'ល្បឿនលឿន' UNION ALL
             SELECT 3, 'ស៊េរីថ្មី' UNION ALL
             SELECT 4, 'រឹងមាំ' UNION ALL
             SELECT 5, 'តូចល្មម') w
        WHERE w.i = (n % 5) + 1)
       || ' ' ||
       (SELECT u.label FROM
            (SELECT 1 AS i, 'ទូរស័ព្ទឆ្លាត' AS label UNION ALL
             SELECT 2, 'កុំព្យូទ័រលើតុ' UNION ALL
             SELECT 3, 'កាសស៊ីស' UNION ALL
             SELECT 4, 'ខ្សែសាក USB' UNION ALL
             SELECT 5, 'ថ្មសាកពាក់លើ' UNION ALL
             SELECT 6, 'គំរបការពារ' UNION ALL
             SELECT 7, 'កញ្ចក់ការពារ' UNION ALL
             SELECT 8, 'ម៉ោនឆ្លុះ' UNION ALL
             SELECT 9, 'បន្ទះឥវ៉ាន់' UNION ALL
             SELECT 10, 'ថាសផ្ទុក') u
        WHERE u.i = (n % 10) + 1)
       || ' ' || n,
       'USD',
       (15 + ((n * 37) % 900)) * 100,
       (15 + ((n * 37) % 900)) * 60, 
       CASE WHEN n % 4 = 0 THEN 1000 ELSE 0 END,
       strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-200 days')
FROM seq;

INSERT OR IGNORE INTO product_variants (id, product_id, sku, variant_name,
                                        price_delta_minor, created_at)
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 50)
SELECT 'sd-var-' || printf('%03d', n),
       'sd-prod-' || printf('%03d', n),
       'SD-V-' || printf('%03d', n),
       CASE WHEN n % 2 = 0 THEN 'ពណ៌ខ្មៅ' ELSE 'ពណ៌ស' END || ' · ' || printf('%03d', n),
       CASE WHEN n % 4 = 0 THEN 2000000 ELSE 0 END,
       strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-200 days')
FROM seq;

INSERT OR IGNORE INTO inventory_stocks (id, org_unit_id, product_id, variant_id,
                                        quantity_milli, min_threshold_milli,
                                        max_threshold_milli, created_at)
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 50)
SELECT 'sd-stock-' || printf('%03d', n),
       'sd-ou-phm',
       'sd-prod-' || printf('%03d', n),
       'sd-var-' || printf('%03d', n),
       CASE WHEN n <= 6 THEN (2 + n) * 1000 ELSE (10 + ((n * 7) % 120)) * 1000 END,
       CASE WHEN n <= 6 THEN 10000 ELSE 5000 END,
       200000,
       strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-190 days')
FROM seq;

INSERT OR IGNORE INTO customers (id, customer_type_dict_id, loyalty_points, created_at) VALUES
    ('sd-cus-1', 'TIER_2', 240, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-120 days')),
    ('sd-cus-2', 'TIER_1', 35,  strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-120 days')),
    ('sd-cus-3', 'TIER_3', 860, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-115 days')),
    ('sd-cus-4', 'TIER_1', 10,  strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-115 days')),
    ('sd-cus-5', 'TIER_2', 415, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-110 days')),
    ('sd-cus-6', 'TIER_3', 720, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-110 days')),
    ('sd-cus-7', 'TIER_1', 55,  strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-105 days')),
    ('sd-cus-8', 'TIER_2', 330, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-105 days'));

INSERT OR IGNORE INTO users (id, org_unit_id, first_name, last_name, username, email, phone,
                             password_hash, user_type_dict_id, customer_id,
                             village_id, status, created_at) VALUES
    ('sd-user-1', 'sd-ou-phm', 'សុខ',   'ដារា',   'sd.staff1', 'sd.staff1@pos.kh', '0121000001', '', 'ADMIN',   NULL, '7426', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-user-2', 'sd-ou-phm', 'ចាន់ថា', 'ស្រីពៅ', 'sd.staff2', 'sd.staff2@pos.kh', '0121000002', '', 'ADMIN',   NULL, '941', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-user-3', 'sd-ou-phm', 'វណ្ណារ៉ា', 'សុខ',   'sd.staff3', 'sd.staff3@pos.kh', '0121000003', '', 'ADMIN',   NULL, '10433', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-user-9', 'sd-ou-phm', 'សុហ៊ា',  'ចាន់រតនា', 'sd.staff9',  'sd.staff9@pos.kh',  '0121000009', '', 'ADMIN', NULL, '7426', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-user-10', 'sd-ou-phm', 'អ៊ុក',  'សុម៉ារី', 'sd.staff10', 'sd.staff10@pos.kh', '0121000010', '', 'ADMIN', NULL, '941', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-user-4', NULL,        'ឡាច',   'វិចិត្រ', 'sd.cust1',  'sd.cust1@pos.kh',  '0122000001', '', 'CUSTOMER', 'sd-cus-1', NULL, 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-100 days')),
    ('sd-user-5', NULL,        'សែស',   'ម៉ាលី',  'sd.cust2',  'sd.cust2@pos.kh',  '0122000002', '', 'CUSTOMER', 'sd-cus-2', NULL, 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-100 days')),
    ('sd-user-6', NULL,        'រតនៈ',  'ស្រីណែត','sd.cust3',  'sd.cust3@pos.kh',  '0122000003', '', 'CUSTOMER', 'sd-cus-3', NULL, 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-95 days')),
    ('sd-user-7', NULL,        'គង់',   'សុផល',   'sd.cust4',  'sd.cust4@pos.kh',  '0122000004', '', 'CUSTOMER', 'sd-cus-5', NULL, 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-95 days')),
    ('sd-user-8', NULL,        'ប៉ែន',  'សុជាតា', 'sd.cust5',  'sd.cust5@pos.kh',  '0122000005', '', 'CUSTOMER', 'sd-cus-6', NULL, 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-90 days'));

INSERT OR IGNORE INTO staff (id, user_id, org_unit_id, staff_code, staff_type_dict_id,
                             hire_date, created_at) VALUES
    ('sd-stf-1', 'sd-user-1', 'sd-ou-phm', 'SD-STF-01', 'MANAGER',   '2025-01-06', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-stf-2', 'sd-user-2', 'sd-ou-phm', 'SD-STF-02', 'CASHIER',   '2025-03-03', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-stf-3', 'sd-user-3', 'sd-ou-phm', 'SD-STF-03', 'DRIVER',    '2025-06-02', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-stf-9', 'sd-user-9', 'sd-ou-phm', 'SD-STF-09', 'SUPERVISOR', '2025-02-10', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')),
    ('sd-stf-10', 'sd-user-10', 'sd-ou-phm', 'SD-STF-10', 'MANAGER',  '2024-11-15', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days'));

INSERT OR IGNORE INTO roles (id, org_unit_id, role_code, role_name, description, created_at) VALUES
    ('sd-role-manager',  'sd-ou-phm', 'SD-MANAGER', 'អ្នកគ្រប់គ្រងហាង', 'គ្រប់គ្រងទាំងអស់',       strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-role-cashier',  'sd-ou-phm', 'SD-CASHIER', 'អ្នកគិតលុយ',       'លក់ និងទទួលប្រាក់',       strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-role-driver',   'sd-ou-phm', 'SD-DRIVER',  'អ្នកដឹកជញ្ជូន',     'ដឹកជញ្ជូនកម្មង់',         strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-role-finance',  'sd-ou-phm', 'SD-FINANCE', 'អ្នកគ្រប់គ្រងហិរញ្ញវត្ថុ', 'ការិយាល័យហិរញ្ញវត្ថុ (wiki/finance.md 4.3)', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-role-owner',    'sd-ou-phm', 'SD-OWNER',   'ម្ចាស់ហាង',        'អនុម័តថវិកាធំ និងការិយាល័យបិទប្រចាំខែ', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days'));

INSERT OR IGNORE INTO permissions (id, perm_code, perm_name, module_name, created_at) VALUES
    ('sd-perm-1', 'SD.SELL',         'លក់ទំនិញ',       'orders',    strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-2', 'SD.PRODUCT.MGMT', 'គ្រប់គ្រងផលិតផល', 'products',  strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-3', 'SD.STOCK.ADJUST', 'កែប្រែស្តុក',     'stocks',    strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-4', 'SD.REPORT.VIEW',  'មើលរបាយការណ៍',   'reports',   strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-5', 'SD.USER.MGMT',    'គ្រប់គ្រងអ្នកប្រើ', 'users',     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-6', 'SD.DISCOUNT',     'ផ្តល់បញ្ចុតតម្លៃ', 'orders',    strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-7', 'SD.REFUND',       'សងប្រាក់វិញ',     'payments',  strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days')),
    ('sd-perm-8', 'SD.SETTINGS',     'ការកំណត់ប្រព័ន្ធ', 'config',    strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-140 days'));

INSERT OR IGNORE INTO role_permissions (id, role_id, permission_id, created_at) VALUES
    ('sd-rp-m1', 'sd-role-manager', 'sd-perm-1', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m2', 'sd-role-manager', 'sd-perm-2', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m3', 'sd-role-manager', 'sd-perm-3', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m4', 'sd-role-manager', 'sd-perm-4', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m5', 'sd-role-manager', 'sd-perm-5', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m6', 'sd-role-manager', 'sd-perm-6', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m7', 'sd-role-manager', 'sd-perm-7', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-m8', 'sd-role-manager', 'sd-perm-8', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-c1', 'sd-role-cashier', 'sd-perm-1', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-c2', 'sd-role-cashier', 'sd-perm-6', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-rp-c3', 'sd-role-cashier', 'sd-perm-4', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days'));

INSERT OR IGNORE INTO user_roles (id, user_id, role_id, created_at) VALUES
    ('sd-ur-1', 'sd-user-1', 'sd-role-manager', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-ur-2', 'sd-user-2', 'sd-role-cashier', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-ur-3', 'sd-user-3', 'sd-role-driver',  strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-ur-9', 'sd-user-9', 'sd-role-finance', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days')),
    ('sd-ur-10', 'sd-user-10', 'sd-role-owner', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-135 days'));

INSERT OR IGNORE INTO pos_shifts (id, org_unit_id, staff_id, opened_at, closed_at,
                                  opening_khr, opening_usd_cents,
                                  status, notes, created_at) VALUES
    ('sd-shift-1', 'sd-ou-phm', 'sd-stf-1',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-5 days', '+8 hours'),
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-5 days', '+17 hours'),
     0, 20000, 'LOCKED', 'សុតសិល',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-5 days')),
    ('sd-shift-2', 'sd-ou-phm', 'sd-stf-2',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-1 days', '+8 hours'),
     NULL, 0, 15000, 'OPEN', NULL,
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-1 days'));

INSERT OR IGNORE INTO order_items (id, order_id, product_id, variant_id,
                                   unit_price_minor, qty_milli,
                                   discount_minor, tax_minor, total_line_minor,
                                   cogs_khr, created_at)
WITH RECURSIVE o(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM o WHERE n < 42),
               k(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM k WHERE i < 2)
SELECT 'sd-item-' || printf('%03d', o.n) || '-' || k.i,
       'sd-ord-' || printf('%03d', o.n),
       'sd-prod-' || printf('%03d', ((o.n * 3 + k.i * 7) % 50) + 1),
       'sd-var-' || printf('%03d', ((o.n * 3 + k.i * 7) % 50) + 1),
       p.base_price_minor,
       (((o.n + k.i) % 4) + 1) * 1000,
       0,
       0,
       p.base_price_minor * (((o.n + k.i) % 4) + 1),
       p.cost_price_minor * (((o.n + k.i) % 4) + 1) * 40,
       strftime('%Y-%m-%dT%H:%M:%fZ', 'now',
                '-' || ((42 - o.n) / 3) || ' days',
                '+' || ((o.n % 9) + 8) || ' hours')
FROM o, k
JOIN products p
  ON p.id = 'sd-prod-' || printf('%03d', ((o.n * 3 + k.i * 7) % 50) + 1);

INSERT OR IGNORE INTO orders (id, org_unit_id, shift_id, customer_id, staff_id,
                              order_number, order_status_dict_id,
                              currency_code, fx_rate_x100,
                              subtotal_minor, discount_minor, tax_minor,
                              delivery_fee_minor, total_amount_minor,
                              base_total_khr,
                              created_at, updated_at)
WITH RECURSIVE n(k) AS (SELECT 1 UNION ALL SELECT k + 1 FROM n WHERE k < 42)
SELECT 'sd-ord-' || printf('%03d', k),
       'sd-ou-phm',
       CASE WHEN k % 5 = 0 THEN NULL
            WHEN k % 2 = 0 THEN 'sd-shift-1'
            ELSE 'sd-shift-2' END,
       CASE WHEN k % 5 = 0 THEN NULL
            ELSE 'sd-cus-' || ((k % 8) + 1) END,
       'sd-stf-' || ((k % 3) + 1),
       'SD-ORD-' || printf('%03d', k),
       (SELECT s.id FROM
            (SELECT 1 AS i, 'PENDING' AS id UNION ALL
             SELECT 2, 'PAID' UNION ALL
             SELECT 3, 'PACKED' UNION ALL
             SELECT 4, 'SHIPPED' UNION ALL
             SELECT 5, 'DELIVERED' UNION ALL
             SELECT 6, 'CANCELLED') s
        WHERE s.i = (k % 6) + 1),
       'USD',
       400000,
       (SELECT SUM(i.total_line_minor)
          FROM order_items i
         WHERE i.order_id = 'sd-ord-' || printf('%03d', k)),
       0, 0,
       CASE WHEN k % 3 = 0 THEN 350 ELSE 0 END,
       (SELECT SUM(i.total_line_minor)
          FROM order_items i
         WHERE i.order_id = 'sd-ord-' || printf('%03d', k))
       + CASE WHEN k % 3 = 0 THEN 350 ELSE 0 END,
       ((SELECT SUM(i.total_line_minor)
           FROM order_items i
          WHERE i.order_id = 'sd-ord-' || printf('%03d', k))
        + CASE WHEN k % 3 = 0 THEN 350 ELSE 0 END) * 40,
       strftime('%Y-%m-%dT%H:%M:%fZ', 'now',
                '-' || ((42 - k) / 3) || ' days',
                '+' || ((k % 9) + 8) || ' hours'),
       strftime('%Y-%m-%dT%H:%M:%fZ', 'now',
                '-' || ((42 - k) / 3) || ' days',
                '+' || ((k % 9) + 8) || ' hours')
FROM n;

INSERT OR IGNORE INTO payments (id, order_id, shift_id, received_by_staff_id,
                                payment_method_dict_id, payment_type,
                                currency_code, fx_rate_x100,
                                tendered_minor, change_minor,
                                applied_minor, base_amount_khr,
                                payment_status, transaction_ref, created_at)
WITH RECURSIVE n(k) AS (SELECT 1 UNION ALL SELECT k + 1 FROM n WHERE k < 42)
SELECT 'sd-pay-' || printf('%03d', k),
       'sd-ord-' || printf('%03d', k),
       o.shift_id,
       o.staff_id,
       (SELECT m.id FROM
            (SELECT 1 AS i, 'CASH' AS id UNION ALL
             SELECT 2, 'CARD' UNION ALL
             SELECT 3, 'KHQR' UNION ALL
             SELECT 4, 'TRANSFER') m
        WHERE m.i = (k % 4) + 1),
       'PAYMENT',
       o.currency_code,
       o.fx_rate_x100,
       CASE WHEN k % 4 = 0 THEN o.total_amount_minor / 2
            ELSE o.total_amount_minor END,
       0,
       CASE WHEN k % 4 = 0 THEN o.total_amount_minor / 2
            ELSE o.total_amount_minor END,
       (CASE WHEN k % 4 = 0 THEN o.total_amount_minor / 2
             ELSE o.total_amount_minor END) * 40,
       CASE WHEN k % 7 = 0 THEN 'PENDING' ELSE 'COMPLETED' END,
       'TXN-SD-' || printf('%04d', k),
       o.created_at
FROM n
JOIN orders o ON o.id = 'sd-ord-' || printf('%03d', k);

INSERT OR IGNORE INTO deliveries (id, order_id, driver_staff_id, delivery_status,
                                  recipient_name, recipient_phone, delivery_address,
                                  delivery_cost_khr, dispatched_at, delivered_at, created_at)
WITH RECURSIVE n(k) AS (SELECT 3 UNION ALL SELECT k + 3 FROM n WHERE k < 42)
SELECT 'sd-del-' || printf('%03d', k),
       'sd-ord-' || printf('%03d', k),
       'sd-stf-3',
       (SELECT s.id FROM
            (SELECT 1 AS i, 'pending' AS id UNION ALL
             SELECT 2, 'in_transit' UNION ALL
             SELECT 3, 'delivered' UNION ALL
             SELECT 4, 'cancelled') s
        WHERE s.i = ((k / 3) % 4) + 1),
       (SELECT r.name FROM
            (SELECT 1 AS i, 'សុខ គឹមហុង' AS name UNION ALL
             SELECT 2, 'ចាន់ ស្រីនាថ' UNION ALL
             SELECT 3, 'វណ្ណ រតនៈ') r
        WHERE r.i = ((k / 3) % 3) + 1),
       '012' || printf('%07d', k),
       (SELECT a.name FROM
            (SELECT 1 AS i, 'ផ្លូវ២៧១ ភ្នំពេញ' AS name UNION ALL
             SELECT 2, 'ផ្លូវសម្តេចជុំ ភ្នំពេញ' UNION ALL
             SELECT 3, 'ផ្លូវ៦០៦ ភ្នំពេញ') a
        WHERE a.i = ((k / 3) % 3) + 1),
       ((2 + (k % 4)) * 4000),
       o.created_at,
       CASE WHEN ((k / 3) % 4) + 1 = 3
            THEN strftime('%Y-%m-%dT%H:%M:%fZ', 'now',
                          '-' || ((42 - k) / 3) || ' days',
                          '+' || ((k % 9) + 10) || ' hours')
            ELSE NULL END,
       o.created_at
FROM n
JOIN orders o ON o.id = 'sd-ord-' || printf('%03d', k);

INSERT OR IGNORE INTO system_alerts (id, user_id, order_id, alert_type, raw_payload,
                                     is_seen, is_sent, created_at) VALUES
    ('sd-alert-1', 'sd-user-1', 'sd-ord-003', 'MAIL',
     '[{"Alert Mail":"កម្មង់ SD-ORD-003 រង់ចាំការបញ្ជាក់"}]', 1, 1,
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-3 days', '+9 hours')),
    ('sd-alert-2', 'sd-user-4', NULL, 'POPUP',
     '[{"Popup_seen":false,"Message":"សុំផ្លាស់ប្តូរទំនិញ"}]', 0, 0,
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-2 days', '+13 hours')),
    ('sd-alert-3', 'sd-user-2', 'sd-ord-015', 'ORDER_DELAY',
     '[{"Message":"យឺតជាង ២០ នាទី"}]', 1, 0,
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-1 days', '+10 hours')),
    ('sd-alert-4', 'sd-user-3', NULL, 'MAIL',
     '[{"Alert Mail":"ជូនដំណឹងផ្សារថ្មី"}]', 0, 1,
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-1 days', '+16 hours'));

INSERT OR IGNORE INTO audit_logs (id, user_id, table_name, record_id, action,
                                  old_values, new_values, created_at) VALUES
    ('sd-aud-1', 'sd-user-2', 'products', 'sd-prod-001', 'UPDATE',
     '{"base_price_minor": 4500}', '{"base_price_minor": 5200}',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-4 days', '+10 hours')),
    ('sd-aud-2', 'sd-user-1', 'orders', 'sd-ord-001', 'INSERT',
     NULL, '{"order_number": "SD-ORD-001", "total_amount_minor": 9650}',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-14 days', '+8 hours')),
    ('sd-aud-3', 'sd-user-3', 'inventory_stocks', 'sd-stock-001', 'UPDATE',
     '{"quantity_milli": 20000}', '{"quantity_milli": 3000}',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-2 days', '+11 hours')),
    ('sd-aud-4', 'sd-user-2', 'customers', 'sd-cus-3', 'UPDATE',
     '{"loyalty_points": 700}', '{"loyalty_points": 860}',
     strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-1 days', '+14 hours'));

UPDATE users SET password_hash = 'webc2026$21a55faf92fddf66cd1d6c1f160c8c39535fdeb5fd1a0858332fb304814ca7ea' WHERE id = 'sd-user-1';

UPDATE orders
SET created_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now',
                          CASE id WHEN 'sd-ord-040' THEN '-3 hours'
                                  WHEN 'sd-ord-041' THEN '-2 hours'
                                  ELSE '-1 hour' END),
    updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now',
                          CASE id WHEN 'sd-ord-040' THEN '-3 hours'
                                  WHEN 'sd-ord-041' THEN '-2 hours'
                                  ELSE '-1 hour' END)
WHERE id IN ('sd-ord-040', 'sd-ord-041', 'sd-ord-042');

UPDATE users SET phone = username WHERE phone IS NULL;

INSERT OR IGNORE INTO permissions (id, perm_code, perm_name, module_name) VALUES
    ('sd-perm-9',  'SD.FINANCE', 'គ្រប់គ្រងហិរញ្ញវត្ថុ', 'finance'),
    ('sd-perm-10', 'SD.AUDIT',   'តាមដានកំណត់ត្រា', 'audit');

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

INSERT OR IGNORE INTO product_images (id, product_id, kind, name, image, sort_order, created_at, updated_at) VALUES
    ('sd-pic-001', 'sd-prod-001', 'MAIN',    'រូបមុខផលិតផល',   '/resource/image/user1.png',       0, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-80 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-80 days')),
    ('sd-pic-002', 'sd-prod-001', 'DETAIL',  'លម្អិតជិត',       '/resource/image/company_icon.png', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-80 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-80 days')),
    ('sd-pic-003', 'sd-prod-002', 'GALLERY', 'បណ្ដុំរូបភាព',     '/resource/image/user1.png',       0, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-75 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-75 days')),
    ('sd-pic-004', 'sd-prod-050', 'MAIN',    'រូបមុខផលិតផល',   '/resource/image/know_me.png',     0, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-70 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-70 days')),
    ('sd-pic-005', 'sd-prod-050', 'PACKAGE', 'កញ្ចប់ផលិតផល',   '/resource/image/company_icon.png', 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-70 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-70 days'));

-- root_id/depth/like_count/reply_count: the old flow computed these in
-- 0014's product_reviews rebuild (the strict parent/root/depth CHECK now
-- applies from day one, and the trg_review_likes_* counters are gone).
INSERT OR IGNORE INTO product_reviews (id, product_id, user_id, parent_id, root_id, depth, rating, body, like_count, reply_count, created_at, updated_at) VALUES
    ('sd-rev-1', 'sd-prod-050', 'sd-user-4', NULL,    NULL,     0, 5, 'ឆ្ងាញ់ខ្លាំងណាស់ សាកម្តងទៀតជាមិនខាន', 2, 1, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-60 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-60 days')),
    ('sd-rev-2', 'sd-prod-050', 'sd-user-5', 'sd-rev-1', 'sd-rev-1', 1, NULL, 'យល់ស្រប! ខ្ញុំក៏ដូចគ្នា',              1, 0, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-59 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-59 days')),
    ('sd-rev-3', 'sd-prod-050', 'sd-user-5', NULL,    NULL,     0, 4, 'សេវាលឿន តម្លៃសមរម្យ',                  1, 0, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-55 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-55 days')),
    ('sd-rev-4', 'sd-prod-001', 'sd-user-6', NULL,    NULL,     0, 3, 'ប្រើបានល្អ ប៉ុន្តែចង់ឃើញពណ៌ផ្សេងទៀត', 0, 0, strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-50 days'), strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-50 days'));

INSERT OR IGNORE INTO review_likes (id, review_id, user_id, created_at) VALUES
    ('sd-like-1', 'sd-rev-1', 'sd-user-1', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-58 days')),
    ('sd-like-2', 'sd-rev-1', 'sd-user-5', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-58 days')),
    ('sd-like-3', 'sd-rev-2', 'sd-user-1', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-57 days')),
    ('sd-like-4', 'sd-rev-3', 'sd-user-2', strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-54 days'));

INSERT INTO product_review_stars (product_id, rating, count)
SELECT product_id, rating, COUNT(*)
FROM product_reviews
WHERE parent_id IS NULL AND rating IS NOT NULL AND deleted_at IS NULL
GROUP BY product_id, rating;

UPDATE products SET
    review_count = (SELECT COUNT(*) FROM product_reviews r
                    WHERE r.product_id = products.id
                      AND r.parent_id IS NULL AND r.deleted_at IS NULL),
    rating_count = (SELECT COUNT(*) FROM product_reviews r
                    WHERE r.product_id = products.id
                      AND r.parent_id IS NULL AND r.rating IS NOT NULL
                      AND r.deleted_at IS NULL),
    rating_sum = COALESCE((SELECT SUM(r.rating) FROM product_reviews r
                           WHERE r.product_id = products.id
                             AND r.parent_id IS NULL
                             AND r.rating IS NOT NULL
                             AND r.deleted_at IS NULL), 0),
    comment_count = (SELECT COUNT(*) FROM product_reviews r
                     WHERE r.product_id = products.id
                       AND r.deleted_at IS NULL);

INSERT OR IGNORE INTO customer_interaction_kinds (interaction_id, kind)
SELECT id, kind FROM customer_interactions;

INSERT OR IGNORE INTO journal_entries (id, entry_no, org_unit_id, period_id, entry_date,
                                       source_type, source_id, description, status, created_by) VALUES
    ('sd-je-open',  'JE-2026-0001', 'sd-ou-phm', 'FP-2026-01', '2026-01-01',
     'EQUITY_INFLOW', NULL, 'ទុនដំបូងរបស់ហាង', 'DRAFT', 'sd-user-1'),
    ('sd-je-sale',  'JE-2026-0002', 'sd-ou-phm', 'FP-2026-06', '2026-06-15',
     'POS_SALE', NULL, 'លក់តាម POS ពេញថ្ងៃ', 'DRAFT', 'sd-user-1'),
    ('sd-je-draft', 'JE-2026-0003', 'sd-ou-phm', 'FP-2026-12', '2026-12-01',
     'MANUAL_ADJ', NULL, 'សេសសល់សាច់ប្រាក់ (រង់ចាំពិនិត្យ)', 'DRAFT', 'sd-user-1');

INSERT OR IGNORE INTO journal_lines (id, journal_entry_id, line_no, account_id, entry_type,
                                     currency_code, amount_minor, fx_rate_x100, base_amount_khr, memo) VALUES
    ('sd-jl-open-1', 'sd-je-open', 1, 'COA_1030', 'DEBIT',  'KHR', 50000000, 100, 50000000, NULL),
    ('sd-jl-open-2', 'sd-je-open', 2, 'COA_3010', 'CREDIT', 'KHR', 50000000, 100, 50000000, NULL),
    ('sd-jl-sale-1', 'sd-je-sale', 1, 'COA_1010', 'DEBIT',  'KHR', 1250000,  100, 1250000,  NULL),
    ('sd-jl-sale-2', 'sd-je-sale', 2, 'COA_4010', 'CREDIT', 'KHR', 1250000,  100, 1250000,  NULL),
    ('sd-jl-dr-1',   'sd-je-draft', 1, 'COA_6240', 'DEBIT',  'KHR', 5000,     100, 5000,     NULL),
    ('sd-jl-dr-2',   'sd-je-draft', 2, 'COA_1010', 'CREDIT', 'KHR', 5000,     100, 5000,     NULL);

UPDATE journal_entries
   SET status = 'POSTED', posted_by = 'sd-user-1',
       posted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-150 days')
 WHERE id IN ('sd-je-open', 'sd-je-sale');

UPDATE approval_rules SET required_role_id = 'sd-role-manager'
 WHERE required_role_id = 'ROLE_MANAGER';

UPDATE approval_rules SET required_role_id = 'sd-role-finance'
 WHERE required_role_id = 'ROLE_FINANCE';

UPDATE approval_rules SET required_role_id = 'sd-role-owner'
 WHERE required_role_id = 'ROLE_OWNER';

DELETE FROM roles
 WHERE id IN ('ROLE_ADMIN', 'ROLE_MANAGER', 'ROLE_FINANCE', 'ROLE_OWNER');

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

INSERT OR IGNORE INTO role_permissions (id, role_id, permission_id) VALUES
    ('sd-rp-o3', 'sd-role-owner', 'sd-perm-3');
