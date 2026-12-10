-- ============================================================================
-- POSTGRES PORT OF 0003_pos_eshop (canonical dialect: sqlite3)
-- Types translated (TIMESTAMP, DOUBLE PRECISION, gen_random_uuid),
-- inline REFERENCES kept, table order honours FK targets.
-- TRIGGERs are not ported (the sqlite3 file is canonical).
-- The postgres driver exec is currently a stub - this file is a
-- specification, not yet exercised by the test suite.
-- ==========================================================================


-- ============================================================================
-- 1. SYSTEM CONFIG, I18N & MASTER DICTIONARIES
-- ============================================================================

CREATE TABLE IF NOT EXISTS system_configs (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    config_key TEXT NOT NULL UNIQUE,
    config_value TEXT,
    json_payload TEXT,
    is_encrypted INTEGER NOT NULL DEFAULT 0 CHECK (is_encrypted IN (0, 1)),
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS dictionaries (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    category TEXT NOT NULL, -- PRODUCT_TYPE, CUSTOMER_TYPE, STAFF_TYPE, ORDER_STATUS, PAYMENT_METHOD
    code TEXT NOT NULL,
    label TEXT NOT NULL,
    sort_order INTEGER NOT NULL DEFAULT 0,
    metadata TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL,
    UNIQUE(category, code)
);

CREATE TABLE IF NOT EXISTS languages (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    code TEXT NOT NULL UNIQUE, -- en, km, zh
    name TEXT NOT NULL,
    is_default INTEGER NOT NULL DEFAULT 0 CHECK (is_default IN (0, 1)),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- Seed dictionary rows with literal ids. FK column defaults reference
-- these ids ('CUSTOMER', 'TIER_1'), so they must exist before any
-- users/customers insert. Codes double as ids (globally unique).
INSERT INTO dictionaries (id, category, code, label, sort_order) VALUES
    ('CUSTOMER', 'USER_TYPE', 'CUSTOMER', 'អតិថិជន', 1),
    ('ADMIN', 'USER_TYPE', 'ADMIN', 'អ្នកគ្រប់គ្រង', 2),
    ('GUEST', 'USER_TYPE', 'GUEST', 'ភ្ញៀវ', 3),
    ('TIER_1', 'CUSTOMER_TYPE', 'TIER_1', 'ថ្នាក់ទី ១', 1),
    ('TIER_2', 'CUSTOMER_TYPE', 'TIER_2', 'ថ្នាក់ទី ២', 2),
    ('TIER_3', 'CUSTOMER_TYPE', 'TIER_3', 'ថ្នាក់ទី ៣', 3),
    ('MANAGER', 'STAFF_TYPE', 'MANAGER', 'អ្នកគ្រប់គ្រងហាង', 1),
    ('CASHIER', 'STAFF_TYPE', 'CASHIER', 'អ្នកគិតលុយ', 2),
    ('SUPERVISOR', 'STAFF_TYPE', 'SUPERVISOR', 'អ្នកត្រួតពិនិត្យ', 3),
    ('DRIVER', 'STAFF_TYPE', 'DRIVER', 'អ្នកដឹកជញ្ជូន', 4),
    ('BRANCH', 'ORG_TYPE', 'BRANCH', 'សាខា', 1),
    ('WAREHOUSE', 'ORG_TYPE', 'WAREHOUSE', 'ឃ្លាំង', 2),
    ('HEADQUARTER', 'ORG_TYPE', 'HEADQUARTER', 'ការិយាល័យកណ្តាល', 3),
    ('PHYSICAL', 'PRODUCT_TYPE', 'PHYSICAL', 'ទំនិញផ្លែក', 1),
    ('DIGITAL', 'PRODUCT_TYPE', 'DIGITAL', 'ទំនិញឌីជីថល', 2),
    ('SERVICE', 'PRODUCT_TYPE', 'SERVICE', 'សេវាកម្ម', 3),
    ('PENDING', 'ORDER_STATUS', 'PENDING', 'កំពុងរង់ចាំ', 1),
    ('PAID', 'ORDER_STATUS', 'PAID', 'បានបង់ប្រាក់', 2),
    ('PACKED', 'ORDER_STATUS', 'PACKED', 'បានផ្គត់ផ្គង់', 3),
    ('SHIPPED', 'ORDER_STATUS', 'SHIPPED', 'បានផ្ញើ', 4),
    ('DELIVERED', 'ORDER_STATUS', 'DELIVERED', 'បានដឹកជញ្ជូន', 5),
    ('CANCELLED', 'ORDER_STATUS', 'CANCELLED', 'បានលុបចោល', 6),
    ('CASH', 'PAYMENT_METHOD', 'CASH', 'សាច់ប្រាក់', 1),
    ('CARD', 'PAYMENT_METHOD', 'CARD', 'កាត', 2),
    ('KHQR', 'PAYMENT_METHOD', 'KHQR', 'KHQR', 3),
    ('TRANSFER', 'PAYMENT_METHOD', 'TRANSFER', 'ផ្ទេរប្រាក់', 4) ON CONFLICT DO NOTHING;

-- Seed languages for the i18n page.
INSERT INTO languages (id, code, name, is_default, is_active) VALUES
    ('lang_km', 'km', 'ភាសាខ្មែរ', 1, 1),
    ('lang_en', 'en', 'English', 0, 1) ON CONFLICT DO NOTHING;

CREATE TABLE IF NOT EXISTS translations (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    language_id TEXT NOT NULL REFERENCES languages(id) ON DELETE RESTRICT,
    trans_key TEXT NOT NULL,
    trans_value TEXT NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL,
    UNIQUE(language_id, trans_key)
);

-- ============================================================================
-- 2. GEO ADMIN AREAS (CAMBODIA)
-- ============================================================================
-- The four official admin-area tables. users/staff carry village_id ->
-- villages(id), so these MUST exist before them. `id` is the surrogate key
-- (UUID default). The official MOC code rides along as prov_id / dist_id /
-- comm_id / vill_id and is deliberately NOT the key - the source export
-- ships a renumbered duplicate district (Odongkmeachey, codes 505 and 509,
-- same province) so commune codes are unique only within a district and
-- village codes only within a commune. Seed rows are sqlite-only
-- (0009_geo_admin), like 0004_seed_pos. Inline REFERENCES are dropped:
-- sqlite3 is the canonical FK dialect.

CREATE TABLE IF NOT EXISTS provinces (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    prov_id TEXT NOT NULL UNIQUE,
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS districts (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    dist_id TEXT NOT NULL UNIQUE,
    province_id TEXT NOT NULL REFERENCES provinces(id),
    type TEXT NOT NULL,
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS communes (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    comm_id TEXT NOT NULL,
    district_id TEXT NOT NULL REFERENCES districts(id),
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS villages (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    vill_id TEXT NOT NULL,
    commune_id TEXT NOT NULL REFERENCES communes(id),
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    is_not_active TEXT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- ============================================================================
-- 3. ORGANIZATIONAL UNITS & RBAC (USERS, STAFF, ROLES, PERMISSIONS)
-- ============================================================================

CREATE TABLE IF NOT EXISTS org_units (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    parent_id TEXT REFERENCES org_units(id) ON DELETE RESTRICT,
    ou_code TEXT NOT NULL UNIQUE,
    ou_name TEXT NOT NULL,
    ou_type_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
    metadata TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- ============================================================================
-- 4. CUSTOMERS & INTERACTION JSON DATA
-- ============================================================================

CREATE TABLE IF NOT EXISTS customers (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    customer_type_dict_id TEXT NOT NULL DEFAULT 'TIER_1' REFERENCES dictionaries(id) ON DELETE RESTRICT,
    loyalty_points INTEGER NOT NULL DEFAULT 0,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS users (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    org_unit_id TEXT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    first_name TEXT NOT NULL,
    last_name TEXT NOT NULL,
    gender INT NOT NULL DEFAULT 1 CHECK (gender IN (1, 0, -1)), -- (1 = 'MALE', 0 = 'FEMALE', -1 = 'NON')
    username TEXT NOT NULL UNIQUE,
    email TEXT NOT NULL UNIQUE,
    phone TEXT NOT NULL UNIQUE,
    password_hash TEXT NOT NULL,
    user_type_dict_id TEXT NOT NULL DEFAULT 'CUSTOMER' REFERENCES dictionaries(id) ON DELETE RESTRICT,
    customer_id TEXT NULL REFERENCES customers(id) ON DELETE RESTRICT,
    village_id TEXT NULL REFERENCES villages(id) ON DELETE RESTRICT,
    status INT NOT NULL DEFAULT 1 CHECK (status IN (1, 0, -1)), -- (1 = 'ACTIVE', 0 = 'INACTIVE', -1 = 'SUSPENDED')
    name TEXT GENERATED ALWAYS AS (TRIM(first_name || ' ' || last_name)) STORED, -- composed read: views, fk labels, search
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- -----------------------------------------------------------------
-- users: demo (0002) shape -> POS shape, migrated IN PLACE.
-- Table swap instead of ALTER so every POS column, constraint and
-- default lands exactly as the vision schema defines them. DROP
-- before RENAME keeps notes.user_id REFERENCES users(id) pointing
-- at the name "users". db.c runs migrations with foreign_keys=OFF
-- (PRAGMA is a no-op inside the transaction), which is what makes
-- the DROP legal while notes still holds user ids. Deviations from
-- the vision: phone is NULL-able and profile_pic is kept, both for
-- demo compatibility, password_hash defaults to ''.
-- -----------------------------------------------------------------
CREATE TABLE users_pos (
    id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text),
    org_unit_id TEXT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    first_name TEXT NOT NULL,
    last_name TEXT NOT NULL,
    gender INT NOT NULL DEFAULT 1 CHECK (gender IN (1, 0, -1)), -- (1 = 'MALE', 0 = 'FEMALE', -1 = 'NON')
    username TEXT NOT NULL UNIQUE,
    email TEXT NOT NULL UNIQUE,
    phone TEXT NULL UNIQUE,
    password_hash TEXT NOT NULL DEFAULT '',
    user_type_dict_id TEXT NOT NULL DEFAULT 'CUSTOMER' REFERENCES dictionaries(id) ON DELETE RESTRICT,
    customer_id TEXT NULL REFERENCES customers(id) ON DELETE RESTRICT,
    village_id TEXT NULL REFERENCES villages(id) ON DELETE RESTRICT,
    status INT NOT NULL DEFAULT 1 CHECK (status IN (1, 0, -1)), -- (1 = 'ACTIVE', 0 = 'INACTIVE', -1 = 'SUSPENDED')
    name TEXT GENERATED ALWAYS AS (TRIM(first_name || ' ' || last_name)) STORED, -- composed read: views, fk labels, search
    profile_pic BYTEA NULL, -- kept from the demo schema (superset of vision)
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);
-- Copy demo rows (timestamps carried over). Colliding usernames/emails
-- are de-duplicated here because the POS shape enforces UNIQUE: the
-- first row by id keeps the value, later rows get '_dup<id>' in the
-- username and '+dup<id>' before the '@' in the email.
INSERT INTO users_pos (id, first_name, last_name, username, email, profile_pic, created_at, updated_at)
SELECT src.id,
       CASE WHEN position(' ' in src.name) > 0
            THEN substr(src.name, 1, position(' ' in src.name) - 1) ELSE src.name END,
       CASE WHEN position(' ' in src.name) > 0
            THEN substr(src.name, position(' ' in src.name) + 1) ELSE '' END,
       CASE WHEN (SELECT count(*) FROM users d WHERE d.username = src.username) > 1
                 AND src.id <> (SELECT MIN(d.id) FROM users d WHERE d.username = src.username)
            THEN src.username || '_dup' || src.id ELSE src.username END,
       CASE WHEN (SELECT count(*) FROM users d WHERE d.email = src.email) > 1
                 AND src.id <> (SELECT MIN(d.id) FROM users d WHERE d.email = src.email)
            THEN substr(src.email, 1, strpos(src.email, '@')) || 'dup' || src.id || substr(src.email, strpos(src.email, '@')) ELSE src.email END,
       src.profile_pic, src.created_at, src.updated_at
FROM users AS src ON CONFLICT DO NOTHING;
DROP TABLE users;
ALTER TABLE users_pos RENAME TO users;


CREATE TABLE IF NOT EXISTS staff (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    user_id TEXT NOT NULL UNIQUE REFERENCES users(id) ON DELETE RESTRICT,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    staff_code TEXT NOT NULL UNIQUE,
    staff_type_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
    salary NUMERIC NULL,
    hire_date TEXT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS roles (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    org_unit_id TEXT REFERENCES org_units(id) ON DELETE RESTRICT,
    role_code TEXT NOT NULL UNIQUE,
    role_name TEXT NOT NULL,
    description TEXT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS permissions (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    perm_code TEXT NOT NULL UNIQUE,
    perm_name TEXT NOT NULL,
    module_name TEXT NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS role_permissions (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    role_id TEXT NOT NULL REFERENCES roles(id) ON DELETE RESTRICT,
    permission_id TEXT NOT NULL REFERENCES permissions(id) ON DELETE RESTRICT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL,
    UNIQUE(role_id, permission_id)
);

CREATE TABLE IF NOT EXISTS user_roles (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    user_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    role_id TEXT NOT NULL REFERENCES roles(id) ON DELETE RESTRICT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL,
    UNIQUE(user_id, role_id)
);

-- ============================================================================
-- 5. PRODUCT CATALOG & INVENTORY STOCK
-- ============================================================================

CREATE TABLE IF NOT EXISTS categories (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    parent_id TEXT REFERENCES categories(id) ON DELETE RESTRICT,
    cat_code TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS products (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    category_id TEXT NOT NULL REFERENCES categories(id) ON DELETE RESTRICT,
    product_type_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
    sku TEXT NOT NULL UNIQUE,
    barcode TEXT,
    name TEXT NOT NULL,
    base_currency TEXT NOT NULL DEFAULT 'KHR' CHECK (base_currency IN ('KHR', 'USD')),
    base_price_minor BIGINT NOT NULL DEFAULT 0 CHECK (base_price_minor >= 0),
    cost_price_minor BIGINT NOT NULL DEFAULT 0 CHECK (cost_price_minor >= 0), -- Phase 1: kept (FIFO COGS replaces it in 0010)
    tax_rate_bps INTEGER NOT NULL DEFAULT 0 CHECK (tax_rate_bps >= 0 AND tax_rate_bps <= 10000),
    metadata TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS product_variants (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    sku TEXT NOT NULL UNIQUE,
    variant_name TEXT NOT NULL,
    price_delta_minor BIGINT NOT NULL DEFAULT 0,
    attributes TEXT DEFAULT NULL, -- JSON: { "size": "L", "flavor": "Chocolate" }
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS inventory_stocks (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
    quantity_milli BIGINT NOT NULL DEFAULT 0 CHECK (quantity_milli >= 0), -- 1000 = 1.000 unit
    min_threshold_milli BIGINT NOT NULL DEFAULT 0 CHECK (min_threshold_milli >= 0),
    max_threshold_milli BIGINT NOT NULL DEFAULT 0 CHECK (max_threshold_milli >= 0),
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL,
    UNIQUE(org_unit_id, product_id, variant_id)
);

-- Immutable stock audit history (no updated_at, no deleted_at: financial
-- history is never soft-deleted). unit_cost/total_cost are frozen KHR at
-- movement time so later supplier price changes cannot rewrite COGS.
CREATE TABLE IF NOT EXISTS stock_ledger (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    stock_id TEXT NOT NULL REFERENCES inventory_stocks(id) ON DELETE RESTRICT,
    reference_type TEXT NOT NULL, -- ORDER, PURCHASE, ADJUST, RETURN, GRN, SHRINKAGE, TRANSFER, OPENING
    reference_id TEXT,
    qty_change_milli BIGINT NOT NULL CHECK (qty_change_milli != 0),
    balance_after_milli BIGINT NOT NULL CHECK (balance_after_milli >= 0),
    unit_cost_khr BIGINT NOT NULL DEFAULT 0 CHECK (unit_cost_khr >= 0),
    total_cost_khr BIGINT NOT NULL DEFAULT 0, -- signed: negative on stock out, positive on stock in
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    note TEXT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS customer_interactions (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    user_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    customer_id TEXT REFERENCES customers(id) ON DELETE RESTRICT,
    interaction_type TEXT NOT NULL, -- REVIEW, LIKE, COMMENT, CART_TOUCH
    raw_payload TEXT NOT NULL, -- JSON: [{ User_id=001, Product: { Cake: id=2, Like=true, Comment="I order this Today!"} }]
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- ============================================================================
-- 6. POS SHIFTS, ORDERS, ITEMS, DELIVERY & FINANCIALS
-- ============================================================================

CREATE TABLE IF NOT EXISTS pos_shifts (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
    reviewed_by_staff_id TEXT REFERENCES staff(id) ON DELETE RESTRICT,
    pos_rate_x100 BIGINT NOT NULL DEFAULT 400000 CHECK (pos_rate_x100 > 0), -- 400000 = 4,000.00 KHR per 1 USD
    opened_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    closed_at TEXT,
    opening_khr BIGINT NOT NULL DEFAULT 0 CHECK (opening_khr >= 0),
    opening_usd_cents BIGINT NOT NULL DEFAULT 0 CHECK (opening_usd_cents >= 0),
    status TEXT NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'SUBMITTED', 'APPROVED', 'LOCKED')),
    notes TEXT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (reviewed_by_staff_id IS NULL OR reviewed_by_staff_id != staff_id)
);

CREATE TABLE IF NOT EXISTS orders (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    shift_id TEXT REFERENCES pos_shifts(id) ON DELETE RESTRICT,
    customer_id TEXT REFERENCES customers(id) ON DELETE RESTRICT,
    staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
    order_number TEXT NOT NULL UNIQUE,
    order_status_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
    currency_code TEXT NOT NULL DEFAULT 'KHR' CHECK (currency_code IN ('KHR', 'USD')),
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0), -- 100 for KHR, KHR*100 per USD for USD
    subtotal_minor BIGINT NOT NULL DEFAULT 0 CHECK (subtotal_minor >= 0),
    discount_minor BIGINT NOT NULL DEFAULT 0 CHECK (discount_minor >= 0),
    tax_minor BIGINT NOT NULL DEFAULT 0 CHECK (tax_minor >= 0),
    delivery_fee_minor BIGINT NOT NULL DEFAULT 0 CHECK (delivery_fee_minor >= 0),
    total_amount_minor BIGINT NOT NULL DEFAULT 0 CHECK (total_amount_minor >= 0),
    base_total_khr BIGINT NOT NULL DEFAULT 0 CHECK (base_total_khr >= 0),
    is_credit_sale INTEGER NOT NULL DEFAULT 0 CHECK (is_credit_sale IN (0, 1)),
    order_metadata TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS order_items (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    order_id TEXT NOT NULL REFERENCES orders(id) ON DELETE RESTRICT,
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
    unit_price_minor BIGINT NOT NULL DEFAULT 0 CHECK (unit_price_minor >= 0),
    qty_milli BIGINT NOT NULL DEFAULT 1000 CHECK (qty_milli > 0),
    discount_minor BIGINT NOT NULL DEFAULT 0 CHECK (discount_minor >= 0),
    tax_minor BIGINT NOT NULL DEFAULT 0 CHECK (tax_minor >= 0),
    total_line_minor BIGINT NOT NULL DEFAULT 0 CHECK (total_line_minor >= 0),
    cogs_khr BIGINT NOT NULL DEFAULT 0 CHECK (cogs_khr >= 0), -- frozen cost at sale time (KHR)
    item_metadata TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS deliveries (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    order_id TEXT NOT NULL UNIQUE REFERENCES orders(id) ON DELETE RESTRICT,
    driver_staff_id TEXT REFERENCES staff(id) ON DELETE RESTRICT,
    delivery_status TEXT NOT NULL DEFAULT 'pending' CHECK (delivery_status IN ('pending', 'in_transit', 'delivered', 'cancelled')),
    recipient_name TEXT NOT NULL,
    recipient_phone TEXT NOT NULL,
    delivery_address TEXT NOT NULL,
    delivery_cost_khr BIGINT NOT NULL DEFAULT 0 CHECK (delivery_cost_khr >= 0),
    dispatched_at TEXT,
    delivered_at TEXT,
    delivery_metadata TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- Immutable cash/QR/card tender records (no deleted_at: financial history
-- is never soft-deleted).
CREATE TABLE IF NOT EXISTS payments (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    order_id TEXT NOT NULL REFERENCES orders(id) ON DELETE RESTRICT,
    shift_id TEXT REFERENCES pos_shifts(id) ON DELETE RESTRICT,
    received_by_staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
    payment_method_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
    payment_type TEXT NOT NULL DEFAULT 'PAYMENT' CHECK (payment_type IN ('PAYMENT', 'REFUND')),
    currency_code TEXT NOT NULL DEFAULT 'KHR' CHECK (currency_code IN ('KHR', 'USD')),
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    tendered_minor BIGINT NOT NULL DEFAULT 0 CHECK (tendered_minor >= 0),
    change_minor BIGINT NOT NULL DEFAULT 0 CHECK (change_minor >= 0),
    change_currency TEXT NOT NULL DEFAULT 'KHR' CHECK (change_currency IN ('KHR', 'USD')),
    applied_minor BIGINT NOT NULL DEFAULT 0 CHECK (applied_minor >= 0),
    base_amount_khr BIGINT NOT NULL DEFAULT 0 CHECK (base_amount_khr >= 0),
    payment_status TEXT NOT NULL DEFAULT 'COMPLETED' CHECK (payment_status IN ('PENDING', 'COMPLETED', 'FAILED', 'REFUNDED')),
    settlement_status TEXT NOT NULL DEFAULT 'UNRECONCILED' CHECK (settlement_status IN ('UNRECONCILED', 'MATCHED', 'SETTLED')),
    transaction_ref TEXT,
    raw_payload TEXT DEFAULT NULL, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS financial_ledgers (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    reference_type TEXT NOT NULL, -- ORDER_PAYMENT, EXPENSE, CASH_IN, CASH_OUT
    reference_id TEXT,
    account_code TEXT NOT NULL,
    entry_type TEXT NOT NULL CHECK (entry_type IN ('DEBIT', 'CREDIT')),
    amount DOUBLE PRECISION NOT NULL,
    balance DOUBLE PRECISION NOT NULL,
    description TEXT,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

-- ============================================================================
-- 7. SYSTEM ALERTS (JSON STORAGE) & AUDIT LOGS
-- ============================================================================

CREATE TABLE IF NOT EXISTS system_alerts (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    user_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    order_id TEXT REFERENCES orders(id) ON DELETE RESTRICT,
    alert_type TEXT NOT NULL, -- MAIL, POPUP, ORDER_DELAY
    raw_payload TEXT NOT NULL, -- JSON: [{ Alert Mail: User_id=001, Alert Popup_seen=true, Message="20 minute take order", Order_id=231, Product [1, 2, 3] }]
    is_seen INTEGER NOT NULL DEFAULT 0 CHECK (is_seen IN (0, 1)),
    is_sent INTEGER NOT NULL DEFAULT 0 CHECK (is_sent IN (0, 1)),
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);

CREATE TABLE IF NOT EXISTS audit_logs (
    id TEXT PRIMARY KEY DEFAULT ((gen_random_uuid()::text)),
    user_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    table_name TEXT NOT NULL,
    record_id TEXT NOT NULL,
    action TEXT NOT NULL CHECK (action IN ('INSERT', 'UPDATE', 'DELETE', 'SOFT_DELETE', 'RESTORE')),
    old_values TEXT, -- JSON
    new_values TEXT, -- JSON
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TIMESTAMP NULL
);


-- ============================================================================
-- 8. INDEXES (PERFORMANCE TUNING)
-- ============================================================================
CREATE INDEX IF NOT EXISTS idx_orders_org_unit ON orders(org_unit_id, deleted_at);
CREATE INDEX IF NOT EXISTS idx_orders_shift ON orders(shift_id, created_at);
CREATE INDEX IF NOT EXISTS idx_orders_customer ON orders(customer_id, deleted_at);
CREATE INDEX IF NOT EXISTS idx_orders_staff ON orders(staff_id, deleted_at);
CREATE INDEX IF NOT EXISTS idx_order_items_order ON order_items(order_id, deleted_at);
CREATE INDEX IF NOT EXISTS idx_payments_order ON payments(order_id, payment_status);
CREATE INDEX IF NOT EXISTS idx_payments_shift ON payments(shift_id, settlement_status);
CREATE INDEX IF NOT EXISTS idx_stock_ledger_ref ON stock_ledger(stock_id, reference_type, created_at);
CREATE INDEX IF NOT EXISTS idx_deliveries_order ON deliveries(order_id, deleted_at);
CREATE INDEX IF NOT EXISTS idx_stocks_product ON inventory_stocks(product_id, org_unit_id, deleted_at);
CREATE INDEX IF NOT EXISTS idx_alerts_user ON system_alerts(user_id, is_seen, deleted_at);
CREATE INDEX IF NOT EXISTS idx_translations_lookup ON translations(language_id, trans_key, deleted_at);


-- ============================================================================
-- 9. ACTIVE VIEWS & FINANCIAL REPORTING VIEW
-- ============================================================================

CREATE VIEW IF NOT EXISTS v_active_users AS 
SELECT * FROM users WHERE deleted_at IS NULL;

CREATE VIEW IF NOT EXISTS v_active_products AS 
SELECT * FROM products WHERE deleted_at IS NULL;

CREATE VIEW IF NOT EXISTS v_active_orders AS 
SELECT * FROM orders WHERE deleted_at IS NULL;

-- Comprehensive POS & Delivery Financial Report View.
-- Fixed vs the raw vision file: customers has no name column (person
-- names live in users.customer_id) and payment sums use a derived
-- table, so no GROUP BY over bare columns is needed.
CREATE VIEW IF NOT EXISTS v_pos_sales_delivery_report AS
SELECT
    o.id AS order_id,
    o.order_number,
    o.created_at AS order_date,
    ou.ou_name AS branch_name,
    cu.name AS customer_name,
    su.name AS cashier_name,
    o.currency_code,
    o.subtotal_minor,
    o.discount_minor,
    o.tax_minor,
    o.delivery_fee_minor,
    o.total_amount_minor,
    o.base_total_khr,
    d.delivery_status,
    d.delivery_cost_khr AS driver_payout_cost_khr,
    COALESCE(p.paid_khr, 0) AS total_paid_khr
FROM orders o
JOIN org_units ou ON o.org_unit_id = ou.id
JOIN staff st ON o.staff_id = st.id
JOIN users su ON su.id = st.user_id
LEFT JOIN (SELECT customer_id, MIN(name) AS name FROM users
           WHERE customer_id IS NOT NULL AND deleted_at IS NULL
           GROUP BY customer_id) cu ON cu.customer_id = o.customer_id
LEFT JOIN deliveries d ON o.id = d.order_id AND d.deleted_at IS NULL
LEFT JOIN (SELECT order_id,
                  SUM(CASE WHEN payment_type = 'PAYMENT' THEN base_amount_khr
                           ELSE -base_amount_khr END) AS paid_khr
           FROM payments
           WHERE payment_status = 'COMPLETED'
           GROUP BY order_id) p ON p.order_id = o.id
WHERE o.deleted_at IS NULL;
