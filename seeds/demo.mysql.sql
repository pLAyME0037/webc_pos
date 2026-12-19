-- Phase 4 Layer 3 demo seeds (mysql), ported verbatim from the old
-- migrations/ data statements: 0004_seed_pos, 0005_auth, 0007_users_contact, 0012_product_content, 0014_review_scale, 0016_finance_core, 0017_role_perm_cleanup, 0019_import_provenance
-- (trigger bodies, users_pos and *_new rebuild copies excluded geo comes from resource/geo_admin.tsv).
-- Runs in the bootstrap transaction via src/db/seed_demo.c, gated so it never re-seeds.

INSERT IGNORE INTO org_units (id, parent_id, ou_code, ou_name, ou_type_dict_id, created_at) VALUES
    ('sd-ou-phm', NULL, 'SD-MAIN', 'ហាងកណ្តាលភ្នំពេញ', 'BRANCH',
     DATE_SUB(UTC_TIMESTAMP(), INTERVAL 300 DAY));

INSERT IGNORE INTO categories (id, parent_id, cat_code, name, created_at) VALUES
    ('sd-cat-1', NULL, 'SD-CAT-01', 'ទូរស័ព្ទ', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 280 DAY)),
    ('sd-cat-2', NULL, 'SD-CAT-02', 'កុំព្យូទ័រ', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 280 DAY)),
    ('sd-cat-3', NULL, 'SD-CAT-03', 'គ្រឿងបន្លាស់', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 280 DAY)),
    ('sd-cat-4', NULL, 'SD-CAT-04', 'អាគុយ និងថ្ម', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 280 DAY)),
    ('sd-cat-5', NULL, 'SD-CAT-05', 'ឧបករណ៍ការពារ', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 280 DAY));

INSERT IGNORE INTO products (id, category_id, product_type_dict_id, sku, name,
                                base_currency, base_price_minor, cost_price_minor,
                                tax_rate_bps, created_at)
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 50)
SELECT 'sd-prod-' || LPAD(n, 3, '0'),
       'sd-cat-' || ((n - 1) % 5 + 1),
       'PHYSICAL',
       'SD-P-' || LPAD(n, 3, '0'),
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
       DATE_SUB(UTC_TIMESTAMP(), INTERVAL 200 DAY)
FROM seq;

INSERT IGNORE INTO product_variants (id, product_id, sku, variant_name,
                                        price_delta_minor, created_at)
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 50)
SELECT 'sd-var-' || LPAD(n, 3, '0'),
       'sd-prod-' || LPAD(n, 3, '0'),
       'SD-V-' || LPAD(n, 3, '0'),
       CASE WHEN n % 2 = 0 THEN 'ពណ៌ខ្មៅ' ELSE 'ពណ៌ស' END || ' · ' || LPAD(n, 3, '0'),
       CASE WHEN n % 4 = 0 THEN 2000000 ELSE 0 END,
       DATE_SUB(UTC_TIMESTAMP(), INTERVAL 200 DAY)
FROM seq;

INSERT IGNORE INTO inventory_stocks (id, org_unit_id, product_id, variant_id,
                                        quantity_milli, min_threshold_milli,
                                        max_threshold_milli, created_at)
WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 50)
SELECT 'sd-stock-' || LPAD(n, 3, '0'),
       'sd-ou-phm',
       'sd-prod-' || LPAD(n, 3, '0'),
       'sd-var-' || LPAD(n, 3, '0'),
       CASE WHEN n <= 6 THEN (2 + n) * 1000 ELSE (10 + ((n * 7) % 120)) * 1000 END,
       CASE WHEN n <= 6 THEN 10000 ELSE 5000 END,
       200000,
       DATE_SUB(UTC_TIMESTAMP(), INTERVAL 190 DAY)
FROM seq;

INSERT IGNORE INTO customers (id, customer_type_dict_id, loyalty_points, created_at) VALUES
    ('sd-cus-1', 'TIER_2', 240, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 120 DAY)),
    ('sd-cus-2', 'TIER_1', 35,  DATE_SUB(UTC_TIMESTAMP(), INTERVAL 120 DAY)),
    ('sd-cus-3', 'TIER_3', 860, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 115 DAY)),
    ('sd-cus-4', 'TIER_1', 10,  DATE_SUB(UTC_TIMESTAMP(), INTERVAL 115 DAY)),
    ('sd-cus-5', 'TIER_2', 415, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 110 DAY)),
    ('sd-cus-6', 'TIER_3', 720, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 110 DAY)),
    ('sd-cus-7', 'TIER_1', 55,  DATE_SUB(UTC_TIMESTAMP(), INTERVAL 105 DAY)),
    ('sd-cus-8', 'TIER_2', 330, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 105 DAY));

INSERT IGNORE INTO users (id, org_unit_id, first_name, last_name, username, email, phone,
                             password_hash, user_type_dict_id, customer_id,
                             village_id, status, created_at) VALUES
    ('sd-user-1', 'sd-ou-phm', 'សុខ',   'ដារា',   'sd.staff1', 'sd.staff1@pos.kh', '0121000001', '', 'ADMIN',   NULL, '7426', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-user-2', 'sd-ou-phm', 'ចាន់ថា', 'ស្រីពៅ', 'sd.staff2', 'sd.staff2@pos.kh', '0121000002', '', 'ADMIN',   NULL, '941', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-user-3', 'sd-ou-phm', 'វណ្ណារ៉ា', 'សុខ',   'sd.staff3', 'sd.staff3@pos.kh', '0121000003', '', 'ADMIN',   NULL, '10433', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-user-9', 'sd-ou-phm', 'សុហ៊ា',  'ចាន់រតនា', 'sd.staff9',  'sd.staff9@pos.kh',  '0121000009', '', 'ADMIN', NULL, '7426', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-user-10', 'sd-ou-phm', 'អ៊ុក',  'សុម៉ារី', 'sd.staff10', 'sd.staff10@pos.kh', '0121000010', '', 'ADMIN', NULL, '941', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-user-4', NULL,        'ឡាច',   'វិចិត្រ', 'sd.cust1',  'sd.cust1@pos.kh',  '0122000001', '', 'CUSTOMER', 'sd-cus-1', NULL, 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 100 DAY)),
    ('sd-user-5', NULL,        'សែស',   'ម៉ាលី',  'sd.cust2',  'sd.cust2@pos.kh',  '0122000002', '', 'CUSTOMER', 'sd-cus-2', NULL, 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 100 DAY)),
    ('sd-user-6', NULL,        'រតនៈ',  'ស្រីណែត','sd.cust3',  'sd.cust3@pos.kh',  '0122000003', '', 'CUSTOMER', 'sd-cus-3', NULL, 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 95 DAY)),
    ('sd-user-7', NULL,        'គង់',   'សុផល',   'sd.cust4',  'sd.cust4@pos.kh',  '0122000004', '', 'CUSTOMER', 'sd-cus-5', NULL, 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 95 DAY)),
    ('sd-user-8', NULL,        'ប៉ែន',  'សុជាតា', 'sd.cust5',  'sd.cust5@pos.kh',  '0122000005', '', 'CUSTOMER', 'sd-cus-6', NULL, 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 90 DAY));

INSERT IGNORE INTO staff (id, user_id, org_unit_id, staff_code, staff_type_dict_id,
                             hire_date, created_at) VALUES
    ('sd-stf-1', 'sd-user-1', 'sd-ou-phm', 'SD-STF-01', 'MANAGER',   '2025-01-06', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-stf-2', 'sd-user-2', 'sd-ou-phm', 'SD-STF-02', 'CASHIER',   '2025-03-03', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-stf-3', 'sd-user-3', 'sd-ou-phm', 'SD-STF-03', 'DRIVER',    '2025-06-02', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-stf-9', 'sd-user-9', 'sd-ou-phm', 'SD-STF-09', 'SUPERVISOR', '2025-02-10', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)),
    ('sd-stf-10', 'sd-user-10', 'sd-ou-phm', 'SD-STF-10', 'MANAGER',  '2024-11-15', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY));

INSERT IGNORE INTO roles (id, org_unit_id, role_code, role_name, description, created_at) VALUES
    ('sd-role-manager',  'sd-ou-phm', 'SD-MANAGER', 'អ្នកគ្រប់គ្រងហាង', 'គ្រប់គ្រងទាំងអស់',       DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-role-cashier',  'sd-ou-phm', 'SD-CASHIER', 'អ្នកគិតលុយ',       'លក់ និងទទួលប្រាក់',       DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-role-driver',   'sd-ou-phm', 'SD-DRIVER',  'អ្នកដឹកជញ្ជូន',     'ដឹកជញ្ជូនកម្មង់',         DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-role-finance',  'sd-ou-phm', 'SD-FINANCE', 'អ្នកគ្រប់គ្រងហិរញ្ញវត្ថុ', 'ការិយាល័យហិរញ្ញវត្ថុ (wiki/finance.md 4.3)', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-role-owner',    'sd-ou-phm', 'SD-OWNER',   'ម្ចាស់ហាង',        'អនុម័តថវិកាធំ និងការិយាល័យបិទប្រចាំខែ', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY));

INSERT IGNORE INTO permissions (id, perm_code, perm_name, module_name, created_at) VALUES
    ('sd-perm-1', 'SD.SELL',         'លក់ទំនិញ',       'orders',    DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-2', 'SD.PRODUCT.MGMT', 'គ្រប់គ្រងផលិតផល', 'products',  DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-3', 'SD.STOCK.ADJUST', 'កែប្រែស្តុក',     'stocks',    DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-4', 'SD.REPORT.VIEW',  'មើលរបាយការណ៍',   'reports',   DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-5', 'SD.USER.MGMT',    'គ្រប់គ្រងអ្នកប្រើ', 'users',     DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-6', 'SD.DISCOUNT',     'ផ្តល់បញ្ចុតតម្លៃ', 'orders',    DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-7', 'SD.REFUND',       'សងប្រាក់វិញ',     'payments',  DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY)),
    ('sd-perm-8', 'SD.SETTINGS',     'ការកំណត់ប្រព័ន្ធ', 'config',    DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY));

INSERT IGNORE INTO role_permissions (id, role_id, permission_id, created_at) VALUES
    ('sd-rp-m1', 'sd-role-manager', 'sd-perm-1', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m2', 'sd-role-manager', 'sd-perm-2', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m3', 'sd-role-manager', 'sd-perm-3', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m4', 'sd-role-manager', 'sd-perm-4', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m5', 'sd-role-manager', 'sd-perm-5', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m6', 'sd-role-manager', 'sd-perm-6', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m7', 'sd-role-manager', 'sd-perm-7', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-m8', 'sd-role-manager', 'sd-perm-8', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-c1', 'sd-role-cashier', 'sd-perm-1', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-c2', 'sd-role-cashier', 'sd-perm-6', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-rp-c3', 'sd-role-cashier', 'sd-perm-4', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY));

INSERT IGNORE INTO user_roles (id, user_id, role_id, created_at) VALUES
    ('sd-ur-1', 'sd-user-1', 'sd-role-manager', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-ur-2', 'sd-user-2', 'sd-role-cashier', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-ur-3', 'sd-user-3', 'sd-role-driver',  DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-ur-9', 'sd-user-9', 'sd-role-finance', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY)),
    ('sd-ur-10', 'sd-user-10', 'sd-role-owner', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 135 DAY));

INSERT IGNORE INTO pos_shifts (id, org_unit_id, staff_id, opened_at, closed_at,
                                  opening_khr, opening_usd_cents,
                                  status, notes, created_at) VALUES
    ('sd-shift-1', 'sd-ou-phm', 'sd-stf-1',
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 5 DAY), INTERVAL 8 HOUR),
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 5 DAY), INTERVAL 17 HOUR),
     0, 20000, 'LOCKED', 'សុតសិល',
     DATE_SUB(UTC_TIMESTAMP(), INTERVAL 5 DAY)),
    ('sd-shift-2', 'sd-ou-phm', 'sd-stf-2',
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY), INTERVAL 8 HOUR),
     NULL, 0, 15000, 'OPEN', NULL,
     DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY));

INSERT IGNORE INTO order_items (id, order_id, product_id, variant_id,
                                   unit_price_minor, qty_milli,
                                   discount_minor, tax_minor, total_line_minor,
                                   cogs_khr, created_at)
WITH RECURSIVE o(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM o WHERE n < 42),
               k(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM k WHERE i < 2)
SELECT 'sd-item-' || LPAD(o.n, 3, '0') || '-' || k.i,
       'sd-ord-' || LPAD(o.n, 3, '0'),
       'sd-prod-' || LPAD(((o.n * 3 + k.i * 7) % 50) + 1, 3, '0'),
       'sd-var-' || LPAD(((o.n * 3 + k.i * 7) % 50) + 1, 3, '0'),
       p.base_price_minor,
       (((o.n + k.i) % 4) + 1) * 1000,
       0,
       0,
       p.base_price_minor * (((o.n + k.i) % 4) + 1),
       p.cost_price_minor * (((o.n + k.i) % 4) + 1) * 40,
       DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL (((42 - o.n) DIV 3)) DAY), INTERVAL (((o.n % 9) + 8)) HOUR)
FROM o, k, products p
WHERE p.id = 'sd-prod-' || LPAD(((o.n * 3 + k.i * 7) % 50) + 1, 3, '0');

INSERT IGNORE INTO orders (id, org_unit_id, shift_id, customer_id, staff_id,
                              order_number, order_status_dict_id,
                              currency_code, fx_rate_x100,
                              subtotal_minor, discount_minor, tax_minor,
                              delivery_fee_minor, total_amount_minor,
                              base_total_khr,
                              created_at, updated_at)
WITH RECURSIVE n(k) AS (SELECT 1 UNION ALL SELECT k + 1 FROM n WHERE k < 42)
SELECT 'sd-ord-' || LPAD(k, 3, '0'),
       'sd-ou-phm',
       CASE WHEN k % 5 = 0 THEN NULL
            WHEN k % 2 = 0 THEN 'sd-shift-1'
            ELSE 'sd-shift-2' END,
       CASE WHEN k % 5 = 0 THEN NULL
            ELSE 'sd-cus-' || ((k % 8) + 1) END,
       'sd-stf-' || ((k % 3) + 1),
       'SD-ORD-' || LPAD(k, 3, '0'),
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
         WHERE i.order_id = 'sd-ord-' || LPAD(k, 3, '0')),
       0, 0,
       CASE WHEN k % 3 = 0 THEN 350 ELSE 0 END,
       (SELECT SUM(i.total_line_minor)
          FROM order_items i
         WHERE i.order_id = 'sd-ord-' || LPAD(k, 3, '0'))
       + CASE WHEN k % 3 = 0 THEN 350 ELSE 0 END,
       ((SELECT SUM(i.total_line_minor)
           FROM order_items i
          WHERE i.order_id = 'sd-ord-' || LPAD(k, 3, '0'))
        + CASE WHEN k % 3 = 0 THEN 350 ELSE 0 END) * 40,
       DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL (((42 - k) DIV 3)) DAY), INTERVAL (((k % 9) + 8)) HOUR),
       DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL (((42 - k) DIV 3)) DAY), INTERVAL (((k % 9) + 8)) HOUR)
FROM n;

INSERT IGNORE INTO payments (id, order_id, shift_id, received_by_staff_id,
                                payment_method_dict_id, payment_type,
                                currency_code, fx_rate_x100,
                                tendered_minor, change_minor,
                                applied_minor, base_amount_khr,
                                payment_status, transaction_ref, created_at)
WITH RECURSIVE n(k) AS (SELECT 1 UNION ALL SELECT k + 1 FROM n WHERE k < 42)
SELECT 'sd-pay-' || LPAD(k, 3, '0'),
       'sd-ord-' || LPAD(k, 3, '0'),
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
       CASE WHEN k % 4 = 0 THEN o.total_amount_minor DIV 2
            ELSE o.total_amount_minor END,
       0,
       CASE WHEN k % 4 = 0 THEN o.total_amount_minor DIV 2
            ELSE o.total_amount_minor END,
       (CASE WHEN k % 4 = 0 THEN o.total_amount_minor DIV 2
             ELSE o.total_amount_minor END) * 40,
       CASE WHEN k % 7 = 0 THEN 'PENDING' ELSE 'COMPLETED' END,
       'TXN-SD-' || LPAD(k, 4, '0'),
       o.created_at
FROM n
JOIN orders o ON o.id = 'sd-ord-' || LPAD(k, 3, '0');

INSERT IGNORE INTO deliveries (id, order_id, driver_staff_id, delivery_status,
                                  recipient_name, recipient_phone, delivery_address,
                                  delivery_cost_khr, dispatched_at, delivered_at, created_at)
WITH RECURSIVE n(k) AS (SELECT 3 UNION ALL SELECT k + 3 FROM n WHERE k < 42)
SELECT 'sd-del-' || LPAD(k, 3, '0'),
       'sd-ord-' || LPAD(k, 3, '0'),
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
       '012' || LPAD(k, 7, '0'),
       (SELECT a.name FROM
            (SELECT 1 AS i, 'ផ្លូវ២៧១ ភ្នំពេញ' AS name UNION ALL
             SELECT 2, 'ផ្លូវសម្តេចជុំ ភ្នំពេញ' UNION ALL
             SELECT 3, 'ផ្លូវ៦០៦ ភ្នំពេញ') a
        WHERE a.i = ((k / 3) % 3) + 1),
       ((2 + (k % 4)) * 4000),
       o.created_at,
       CASE WHEN ((k / 3) % 4) + 1 = 3
            THEN DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL (((42 - k) DIV 3)) DAY), INTERVAL (((k % 9) + 10)) HOUR)
            ELSE NULL END,
       o.created_at
FROM n
JOIN orders o ON o.id = 'sd-ord-' || LPAD(k, 3, '0');

INSERT IGNORE INTO system_alerts (id, user_id, order_id, alert_type, raw_payload,
                                     is_seen, is_sent, created_at) VALUES
    ('sd-alert-1', 'sd-user-1', 'sd-ord-003', 'MAIL',
     '[{"Alert Mail":"កម្មង់ SD-ORD-003 រង់ចាំការបញ្ជាក់"}]', 1, 1,
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 3 DAY), INTERVAL 9 HOUR)),
    ('sd-alert-2', 'sd-user-4', NULL, 'POPUP',
     '[{"Popup_seen":false,"Message":"សុំផ្លាស់ប្តូរទំនិញ"}]', 0, 0,
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 2 DAY), INTERVAL 13 HOUR)),
    ('sd-alert-3', 'sd-user-2', 'sd-ord-015', 'ORDER_DELAY',
     '[{"Message":"យឺតជាង ២០ នាទី"}]', 1, 0,
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY), INTERVAL 10 HOUR)),
    ('sd-alert-4', 'sd-user-3', NULL, 'MAIL',
     '[{"Alert Mail":"ជូនដំណឹងផ្សារថ្មី"}]', 0, 1,
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY), INTERVAL 16 HOUR));

INSERT IGNORE INTO audit_logs (id, user_id, table_name, record_id, action,
                                  old_values, new_values, created_at) VALUES
    ('sd-aud-1', 'sd-user-2', 'products', 'sd-prod-001', 'UPDATE',
     '{"base_price_minor": 4500}', '{"base_price_minor": 5200}',
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 4 DAY), INTERVAL 10 HOUR)),
    ('sd-aud-2', 'sd-user-1', 'orders', 'sd-ord-001', 'INSERT',
     NULL, '{"order_number": "SD-ORD-001", "total_amount_minor": 9650}',
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 14 DAY), INTERVAL 8 HOUR)),
    ('sd-aud-3', 'sd-user-3', 'inventory_stocks', 'sd-stock-001', 'UPDATE',
     '{"quantity_milli": 20000}', '{"quantity_milli": 3000}',
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 2 DAY), INTERVAL 11 HOUR)),
    ('sd-aud-4', 'sd-user-2', 'customers', 'sd-cus-3', 'UPDATE',
     '{"loyalty_points": 700}', '{"loyalty_points": 860}',
     DATE_ADD(DATE_SUB(UTC_TIMESTAMP(), INTERVAL 1 DAY), INTERVAL 14 HOUR));

UPDATE users SET password_hash = 'webc2026$21a55faf92fddf66cd1d6c1f160c8c39535fdeb5fd1a0858332fb304814ca7ea' WHERE id = 'sd-user-1';

UPDATE users SET password_hash = 'webc2026$21a55faf92fddf66cd1d6c1f160c8c39535fdeb5fd1a0858332fb304814ca7ea' WHERE id = 'sd-user-2';

UPDATE users SET phone = username WHERE phone IS NULL;

INSERT IGNORE INTO product_images (id, product_id, kind, name, image, sort_order, created_at, updated_at) VALUES
    ('sd-pic-001', 'sd-prod-001', 'MAIN',    'រូបមុខផលិតផល',   '/resource/image/user1.png',       0, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 80 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 80 DAY)),
    ('sd-pic-002', 'sd-prod-001', 'DETAIL',  'លម្អិតជិត',       '/resource/image/company_icon.png', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 80 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 80 DAY)),
    ('sd-pic-003', 'sd-prod-002', 'GALLERY', 'បណ្ដុំរូបភាព',     '/resource/image/user1.png',       0, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 75 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 75 DAY)),
    ('sd-pic-004', 'sd-prod-050', 'MAIN',    'រូបមុខផលិតផល',   '/resource/image/know_me.png',     0, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 70 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 70 DAY)),
    ('sd-pic-005', 'sd-prod-050', 'PACKAGE', 'កញ្ចប់ផលិតផល',   '/resource/image/company_icon.png', 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 70 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 70 DAY));

-- root_id/depth/like_count/reply_count: the old flow computed these in
-- 0014's product_reviews rebuild (the strict parent/root/depth CHECK now
-- applies from day one, and the trg_review_likes_* counters are gone).
INSERT IGNORE INTO product_reviews (id, product_id, user_id, parent_id, root_id, depth, rating, body, like_count, reply_count, created_at, updated_at) VALUES
    ('sd-rev-1', 'sd-prod-050', 'sd-user-4', NULL,    NULL,     0, 5, 'ឆ្ងាញ់ខ្លាំងណាស់ សាកម្តងទៀតជាមិនខាន', 2, 1, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 60 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 60 DAY)),
    ('sd-rev-2', 'sd-prod-050', 'sd-user-5', 'sd-rev-1', 'sd-rev-1', 1, NULL, 'យល់ស្រប! ខ្ញុំក៏ដូចគ្នា',             1, 0, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 59 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 59 DAY)),
    ('sd-rev-3', 'sd-prod-050', 'sd-user-5', NULL,    NULL,     0, 4, 'សេវាលឿន តម្លៃសមរម្យ',                 1, 0, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 55 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 55 DAY)),
    ('sd-rev-4', 'sd-prod-001', 'sd-user-6', NULL,    NULL,     0, 3, 'ប្រើបានល្អ ប៉ុន្តែចង់ឃើញពណ៌ផ្សេងទៀត', 0, 0, DATE_SUB(UTC_TIMESTAMP(), INTERVAL 50 DAY), DATE_SUB(UTC_TIMESTAMP(), INTERVAL 50 DAY));

INSERT IGNORE INTO review_likes (id, review_id, user_id, created_at) VALUES
    ('sd-like-1', 'sd-rev-1', 'sd-user-1', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 58 DAY)),
    ('sd-like-2', 'sd-rev-1', 'sd-user-5', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 58 DAY)),
    ('sd-like-3', 'sd-rev-2', 'sd-user-1', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 57 DAY)),
    ('sd-like-4', 'sd-rev-3', 'sd-user-2', DATE_SUB(UTC_TIMESTAMP(), INTERVAL 54 DAY));

UPDATE product_reviews r
LEFT JOIN product_reviews p ON p.id = r.parent_id
SET r.root_id = CASE
        WHEN r.parent_id IS NULL THEN NULL
        WHEN p.parent_id IS NULL THEN p.id
        ELSE p.parent_id
    END,
    r.depth = CASE
        WHEN r.parent_id IS NULL THEN 0
        WHEN p.parent_id IS NULL THEN 1
        ELSE 2
    END;

UPDATE product_reviews SET like_count = 0, reply_count = 0;

UPDATE product_reviews r
JOIN (SELECT review_id, COUNT(*) c FROM review_likes GROUP BY review_id) x
    ON x.review_id = r.id
SET r.like_count = x.c;

UPDATE product_reviews r
JOIN (SELECT parent_id, COUNT(*) c FROM product_reviews
      WHERE parent_id IS NOT NULL AND deleted_at IS NULL
      GROUP BY parent_id) x
    ON x.parent_id = r.id
SET r.reply_count = x.c;

INSERT IGNORE INTO product_review_stars (product_id, rating, count)
SELECT product_id, rating, COUNT(*)
FROM product_reviews
WHERE parent_id IS NULL AND rating IS NOT NULL AND deleted_at IS NULL
GROUP BY product_id, rating;

UPDATE products p
LEFT JOIN (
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
) s ON s.product_id = p.id
SET p.review_count = COALESCE(s.review_count, 0),
    p.rating_count = COALESCE(s.rating_count, 0),
    p.rating_sum = COALESCE(s.rating_sum, 0),
    p.comment_count = COALESCE(s.comment_count, 0);

INSERT IGNORE INTO interaction_kind_dicts (id, label, sort_order) VALUES
    (0, 'Review',     0),
    (1, 'Like',       1),
    (2, 'Comment',    2),
    (3, 'Cart touch', 3),
    (4, 'View',       4),
    (5, 'Share',      5),
    (6, 'Purchase',   6),
    (7, 'Custom',     7);

INSERT IGNORE INTO customer_interaction_kinds (interaction_id, kind)
SELECT id, kind FROM customer_interactions;

UPDATE journal_entries
   SET status = 'POSTED', posted_by = 'sd-user-1',
       posted_at = DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)
 WHERE id IN ('sd-je-open', 'sd-je-sale');

UPDATE approval_rules SET required_role_id = 'sd-role-manager'
 WHERE required_role_id = 'ROLE_MANAGER';

UPDATE approval_rules SET required_role_id = 'sd-role-finance'
 WHERE required_role_id = 'ROLE_FINANCE';

UPDATE approval_rules SET required_role_id = 'sd-role-owner'
 WHERE required_role_id = 'ROLE_OWNER';

DELETE FROM roles
 WHERE id IN ('ROLE_ADMIN', 'ROLE_MANAGER', 'ROLE_FINANCE', 'ROLE_OWNER');

INSERT IGNORE INTO role_permissions (id, role_id, permission_id) VALUES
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

INSERT IGNORE INTO role_permissions (id, role_id, permission_id, created_at) VALUES
    ('sd-rp-o3', 'sd-role-owner', 'sd-perm-3',
     DATE_SUB(UTC_TIMESTAMP(), INTERVAL 140 DAY));
