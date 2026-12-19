-- Portable unified schema (expanded per dialect by src/db/schema.c).
-- No INSERTs (Phase 4 C seeders) and no TRIGGERs (Phase 5 C invariants).

-- ============================================================================
-- 1. SYSTEM CONFIG, I18N & DICTIONARIES
-- ============================================================================

CREATE TABLE IF NOT EXISTS system_configs (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    config_key @KEY(191) NOT NULL UNIQUE,
    config_value TEXT,
    json_payload TEXT,
    is_encrypted @INT NOT NULL DEFAULT 0 CHECK (is_encrypted IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS dictionaries (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    category @KEY(64) NOT NULL,
    code @KEY(64) NOT NULL,
    label TEXT NOT NULL,
    sort_order @INT NOT NULL DEFAULT 0,
    metadata TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    UNIQUE(category, code)
);

CREATE TABLE IF NOT EXISTS languages (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    code @KEY(64) NOT NULL UNIQUE,
    name TEXT NOT NULL,
    is_default @INT NOT NULL DEFAULT 0 CHECK (is_default IN (0, 1)),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS translations (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    language_id @ID NOT NULL @REF(languages(id) ON DELETE RESTRICT),
    trans_key @KEY(191) NOT NULL,
    trans_value TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    UNIQUE(language_id, trans_key)
);

-- ============================================================================
-- 2. GEO ADMIN AREAS
-- ============================================================================

CREATE TABLE IF NOT EXISTS provinces (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    prov_id @KEY(32) NOT NULL UNIQUE,
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS districts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    dist_id @KEY(32) NOT NULL UNIQUE,
    province_id @ID NOT NULL @REF(provinces(id)),
    type TEXT NOT NULL,
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS communes (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    comm_id @KEY(32) NOT NULL,
    district_id @ID NOT NULL @REF(districts(id)),
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS villages (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    vill_id @KEY(32) NOT NULL,
    commune_id @ID NOT NULL @REF(communes(id)),
    name_kh TEXT NOT NULL,
    name_en TEXT NOT NULL,
    is_not_active TEXT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

-- ============================================================================
-- 3. ORG UNITS, CUSTOMERS, USERS & RBAC
-- ============================================================================

CREATE TABLE IF NOT EXISTS org_units (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    parent_id @ID @REF(org_units(id) ON DELETE RESTRICT),
    ou_code @KEY(64) NOT NULL UNIQUE,
    ou_name TEXT NOT NULL,
    ou_type_dict_id @ID @REF(dictionaries(id) ON DELETE RESTRICT),
    metadata TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS customers (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    customer_type_dict_id @ID NOT NULL DEFAULT 'TIER_1' @REF(dictionaries(id) ON DELETE RESTRICT),
    loyalty_points @INT NOT NULL DEFAULT 0,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS users (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NULL @REF(org_units(id) ON DELETE RESTRICT),
    first_name TEXT NOT NULL,
    last_name TEXT NOT NULL,
    gender @INT NOT NULL DEFAULT 1 CHECK (gender IN (1, 0, -1)),
    username @KEY(191) NOT NULL UNIQUE,
    email @KEY(191) NULL UNIQUE,
    phone @KEY(64) NOT NULL UNIQUE,
    password_hash @KEY(255) NOT NULL DEFAULT '',
    user_type_dict_id @ID NOT NULL DEFAULT 'CUSTOMER' @REF(dictionaries(id) ON DELETE RESTRICT),
    customer_id @ID NULL @REF(customers(id) ON DELETE RESTRICT),
    village_id @ID NULL @REF(villages(id) ON DELETE RESTRICT),
    status @INT NOT NULL DEFAULT 1 CHECK (status IN (1, 0, -1)),
    name @FULLNAME_GEN,
    profile_pic @BLOB NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS user_sessions (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID NOT NULL @REF(users(id) ON DELETE CASCADE),
    created_at @TS_DEFAULT,
    expires_at @TS_TYPE NOT NULL,
    switch_group @KEY(40) NULL
);

CREATE TABLE IF NOT EXISTS staff (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID NOT NULL UNIQUE @REF(users(id) ON DELETE RESTRICT),
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    staff_code @KEY(64) NOT NULL UNIQUE,
    staff_type_dict_id @ID @REF(dictionaries(id) ON DELETE RESTRICT),
    salary NUMERIC NULL,
    hire_date TEXT,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS roles (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID @REF(org_units(id) ON DELETE RESTRICT),
    role_code @KEY(64) NOT NULL UNIQUE,
    role_name TEXT NOT NULL,
    description TEXT,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS permissions (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    perm_code @KEY(64) NOT NULL UNIQUE,
    perm_name TEXT NOT NULL,
    module_name TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS role_permissions (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    role_id @ID NOT NULL @REF(roles(id) ON DELETE RESTRICT),
    permission_id @ID NOT NULL @REF(permissions(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    UNIQUE(role_id, permission_id)
);

CREATE TABLE IF NOT EXISTS user_roles (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    role_id @ID NOT NULL @REF(roles(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    UNIQUE(user_id, role_id)
);

-- ============================================================================
-- 4. CATALOG, INVENTORY & CONTENT
-- ============================================================================

CREATE TABLE IF NOT EXISTS categories (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    parent_id @ID @REF(categories(id) ON DELETE RESTRICT),
    cat_code @KEY(64) NOT NULL UNIQUE,
    name TEXT NOT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS products (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    category_id @ID NOT NULL @REF(categories(id) ON DELETE RESTRICT),
    product_type_dict_id @ID @REF(dictionaries(id) ON DELETE RESTRICT),
    sku @KEY(64) NOT NULL UNIQUE,
    barcode TEXT,
    name TEXT NOT NULL,
    base_currency @KEY(8) NOT NULL DEFAULT 'KHR' CHECK (base_currency IN ('KHR', 'USD')),
    base_price_minor @BIGINT NOT NULL DEFAULT 0 CHECK (base_price_minor >= 0),
    cost_price_minor @BIGINT NOT NULL DEFAULT 0 CHECK (cost_price_minor >= 0),
    tax_rate_bps @INT NOT NULL DEFAULT 0 CHECK (tax_rate_bps >= 0 AND tax_rate_bps <= 10000),
    metadata TEXT DEFAULT NULL,
    review_count @INT NOT NULL DEFAULT 0,
    rating_count @INT NOT NULL DEFAULT 0,
    rating_sum @INT NOT NULL DEFAULT 0,
    comment_count @INT NOT NULL DEFAULT 0,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS product_variants (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    sku @KEY(64) NOT NULL UNIQUE,
    variant_name TEXT NOT NULL,
    price_delta_minor @BIGINT NOT NULL DEFAULT 0,
    attributes TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS inventory_stocks (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    variant_id @ID @REF(product_variants(id) ON DELETE RESTRICT),
    quantity_milli @BIGINT NOT NULL DEFAULT 0 CHECK (quantity_milli >= 0),
    min_threshold_milli @BIGINT NOT NULL DEFAULT 0 CHECK (min_threshold_milli >= 0),
    max_threshold_milli @BIGINT NOT NULL DEFAULT 0 CHECK (max_threshold_milli >= 0),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    UNIQUE(org_unit_id, product_id, variant_id)
);

CREATE TABLE IF NOT EXISTS stock_ledger (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    stock_id @ID NOT NULL @REF(inventory_stocks(id) ON DELETE RESTRICT),
    reference_type @KEY(32) NOT NULL,
    reference_id @ID,
    qty_change_milli @BIGINT NOT NULL CHECK (qty_change_milli != 0),
    balance_after_milli @BIGINT NOT NULL CHECK (balance_after_milli >= 0),
    unit_cost_khr @BIGINT NOT NULL DEFAULT 0 CHECK (unit_cost_khr >= 0),
    total_cost_khr @BIGINT NOT NULL DEFAULT 0,
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    note TEXT,
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS product_images (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    kind TEXT NOT NULL CHECK (kind IN ('MAIN', 'GALLERY', 'DETAIL', 'PACKAGE')),
    name TEXT NOT NULL DEFAULT '',
    image TEXT NOT NULL,
    sort_order @INT NOT NULL DEFAULT 0,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS product_reviews (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    parent_id @ID NULL @REF(product_reviews(id) ON DELETE SET NULL),
    root_id @ID NULL @REF(product_reviews(id) ON DELETE SET NULL),
    depth @INT NOT NULL DEFAULT 0 CHECK (depth >= 0 AND depth <= 5),
    rating @INT NULL CHECK (rating IS NULL OR (rating >= 1 AND rating <= 5)),
    body TEXT NOT NULL,
    flags @INT NOT NULL DEFAULT 0,
    like_count @INT NOT NULL DEFAULT 0,
    reply_count @INT NOT NULL DEFAULT 0,
    @MYSQL_ONLY(root_user_key VARCHAR(80) GENERATED ALWAYS AS (CASE WHEN parent_id IS NULL AND deleted_at IS NULL THEN CONCAT(product_id, ':', user_id) ELSE NULL END) STORED,)
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    CHECK ((parent_id IS NULL AND root_id IS NULL AND depth = 0) OR (parent_id IS NOT NULL AND root_id IS NOT NULL AND depth >= 1 AND depth <= 5))
);

CREATE TABLE IF NOT EXISTS review_likes (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    review_id @ID NOT NULL @REF(product_reviews(id) ON DELETE RESTRICT),
    user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    UNIQUE(review_id, user_id)
);

CREATE TABLE IF NOT EXISTS product_review_stars (
    product_id @ID NOT NULL @REF(products(id) ON DELETE CASCADE),
    rating @INT NOT NULL CHECK (rating >= 1 AND rating <= 5),
    count @INT NOT NULL DEFAULT 0,
    PRIMARY KEY (product_id, rating)
);

-- ============================================================================
-- 5. INTERACTIONS
-- ============================================================================

CREATE TABLE IF NOT EXISTS interaction_kind_dicts (
    id @INT PRIMARY KEY,
    label TEXT NOT NULL,
    sort_order @INT NOT NULL DEFAULT 0,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS customer_interactions (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID @REF(users(id) ON DELETE RESTRICT),
    customer_id @ID @REF(customers(id) ON DELETE RESTRICT),
    kind @INT NOT NULL DEFAULT 0 @REF(interaction_kind_dicts(id) ON DELETE RESTRICT) CHECK (kind >= 0 AND kind <= 7),
    flags @INT NOT NULL DEFAULT 0,
    raw_payload TEXT NOT NULL,
    visitor_id @KEY(36) NULL,
    source @KEY(16) NOT NULL DEFAULT 'POS',
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS customer_interaction_kinds (
    interaction_id @ID NOT NULL @REF(customer_interactions(id) ON DELETE CASCADE),
    kind @INT NOT NULL @REF(interaction_kind_dicts(id) ON DELETE RESTRICT),
    PRIMARY KEY (interaction_id, kind)
);

-- ============================================================================
-- 6. POS SHIFTS, ORDERS, DELIVERIES, PAYMENTS, ALERTS, AUDIT
-- ============================================================================

CREATE TABLE IF NOT EXISTS pos_shifts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    staff_id @ID NOT NULL @REF(staff(id) ON DELETE RESTRICT),
    reviewed_by_staff_id @ID @REF(staff(id) ON DELETE RESTRICT),
    pos_rate_x100 @BIGINT NOT NULL DEFAULT 400000 CHECK (pos_rate_x100 > 0),
    opened_at @TS_DEFAULT,
    closed_at TEXT,
    opening_khr @BIGINT NOT NULL DEFAULT 0 CHECK (opening_khr >= 0),
    opening_usd_cents @BIGINT NOT NULL DEFAULT 0 CHECK (opening_usd_cents >= 0),
    status @KEY(32) NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'SUBMITTED', 'APPROVED', 'LOCKED')),
    notes TEXT,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    CHECK (reviewed_by_staff_id IS NULL OR reviewed_by_staff_id != staff_id)
);

CREATE TABLE IF NOT EXISTS orders (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    shift_id @ID @REF(pos_shifts(id) ON DELETE RESTRICT),
    customer_id @ID @REF(customers(id) ON DELETE RESTRICT),
    staff_id @ID NOT NULL @REF(staff(id) ON DELETE RESTRICT),
    order_number @KEY(64) NOT NULL UNIQUE,
    order_status_dict_id @ID @REF(dictionaries(id) ON DELETE RESTRICT),
    currency_code @KEY(8) NOT NULL DEFAULT 'KHR' CHECK (currency_code IN ('KHR', 'USD')),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    subtotal_minor @BIGINT NOT NULL DEFAULT 0 CHECK (subtotal_minor >= 0),
    discount_minor @BIGINT NOT NULL DEFAULT 0 CHECK (discount_minor >= 0),
    tax_minor @BIGINT NOT NULL DEFAULT 0 CHECK (tax_minor >= 0),
    delivery_fee_minor @BIGINT NOT NULL DEFAULT 0 CHECK (delivery_fee_minor >= 0),
    total_amount_minor @BIGINT NOT NULL DEFAULT 0 CHECK (total_amount_minor >= 0),
    base_total_khr @BIGINT NOT NULL DEFAULT 0 CHECK (base_total_khr >= 0),
    is_credit_sale @INT NOT NULL DEFAULT 0 CHECK (is_credit_sale IN (0, 1)),
    order_metadata TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS order_items (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    order_id @ID NOT NULL @REF(orders(id) ON DELETE RESTRICT),
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    variant_id @ID @REF(product_variants(id) ON DELETE RESTRICT),
    unit_price_minor @BIGINT NOT NULL DEFAULT 0 CHECK (unit_price_minor >= 0),
    qty_milli @BIGINT NOT NULL DEFAULT 1000 CHECK (qty_milli > 0),
    discount_minor @BIGINT NOT NULL DEFAULT 0 CHECK (discount_minor >= 0),
    tax_minor @BIGINT NOT NULL DEFAULT 0 CHECK (tax_minor >= 0),
    total_line_minor @BIGINT NOT NULL DEFAULT 0 CHECK (total_line_minor >= 0),
    cogs_khr @BIGINT NOT NULL DEFAULT 0 CHECK (cogs_khr >= 0),
    item_metadata TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS deliveries (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    order_id @ID NOT NULL UNIQUE @REF(orders(id) ON DELETE RESTRICT),
    driver_staff_id @ID @REF(staff(id) ON DELETE RESTRICT),
    delivery_status @KEY(32) NOT NULL DEFAULT 'pending' CHECK (delivery_status IN ('pending', 'in_transit', 'delivered', 'cancelled')),
    recipient_name TEXT NOT NULL,
    recipient_phone TEXT NOT NULL,
    delivery_address TEXT NOT NULL,
    delivery_cost_khr @BIGINT NOT NULL DEFAULT 0 CHECK (delivery_cost_khr >= 0),
    dispatched_at TEXT,
    delivered_at TEXT,
    delivery_metadata TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS payments (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    order_id @ID NOT NULL @REF(orders(id) ON DELETE RESTRICT),
    shift_id @ID @REF(pos_shifts(id) ON DELETE RESTRICT),
    received_by_staff_id @ID NOT NULL @REF(staff(id) ON DELETE RESTRICT),
    payment_method_dict_id @ID @REF(dictionaries(id) ON DELETE RESTRICT),
    payment_type @KEY(16) NOT NULL DEFAULT 'PAYMENT' CHECK (payment_type IN ('PAYMENT', 'REFUND')),
    currency_code @KEY(8) NOT NULL DEFAULT 'KHR' CHECK (currency_code IN ('KHR', 'USD')),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    tendered_minor @BIGINT NOT NULL DEFAULT 0 CHECK (tendered_minor >= 0),
    change_minor @BIGINT NOT NULL DEFAULT 0 CHECK (change_minor >= 0),
    change_currency @KEY(8) NOT NULL DEFAULT 'KHR' CHECK (change_currency IN ('KHR', 'USD')),
    applied_minor @BIGINT NOT NULL DEFAULT 0 CHECK (applied_minor >= 0),
    base_amount_khr @BIGINT NOT NULL DEFAULT 0 CHECK (base_amount_khr >= 0),
    payment_status @KEY(32) NOT NULL DEFAULT 'COMPLETED' CHECK (payment_status IN ('PENDING', 'COMPLETED', 'FAILED', 'REFUNDED')),
    settlement_status @KEY(32) NOT NULL DEFAULT 'UNRECONCILED' CHECK (settlement_status IN ('UNRECONCILED', 'MATCHED', 'SETTLED')),
    transaction_ref TEXT,
    raw_payload TEXT DEFAULT NULL,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS system_alerts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID @REF(users(id) ON DELETE RESTRICT),
    order_id @ID @REF(orders(id) ON DELETE RESTRICT),
    alert_type TEXT NOT NULL,
    raw_payload TEXT NOT NULL,
    is_seen @INT NOT NULL DEFAULT 0 CHECK (is_seen IN (0, 1)),
    is_sent @INT NOT NULL DEFAULT 0 CHECK (is_sent IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS audit_logs (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    user_id @ID @REF(users(id) ON DELETE RESTRICT),
    actor_role TEXT NULL,
    table_name @KEY(64) NOT NULL,
    record_id @ID NOT NULL,
    action TEXT NOT NULL CHECK (action IN ('INSERT', 'UPDATE', 'DELETE', 'SOFT_DELETE', 'RESTORE')),
    old_values TEXT,
    new_values TEXT,
    ip TEXT NULL,
    user_agent TEXT NULL,
    request_path TEXT NULL,
    reason TEXT NULL,
    severity @KEY(16) NOT NULL DEFAULT 'INFO',
    source @KEY(16) NOT NULL DEFAULT 'POS',
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

-- ============================================================================
-- 7. ENTERPRISE FINANCE CORE
-- ============================================================================

CREATE TABLE IF NOT EXISTS currencies (
    code @KEY(191) PRIMARY KEY CHECK (code IN ('KHR', 'USD')),
    name TEXT NOT NULL,
    symbol TEXT NOT NULL,
    minor_unit_scale @INT NOT NULL CHECK (minor_unit_scale IN (1, 100)),
    is_base @INT NOT NULL DEFAULT 0 CHECK (is_base IN (0, 1)),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1))
);

CREATE TABLE IF NOT EXISTS exchange_rates (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    from_currency @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    to_currency @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    rate_type @KEY(191) NOT NULL CHECK (rate_type IN ('POS_CASHIER', 'MARKET_MID', 'GDT_DAILY', 'GDT_15TH', 'GDT_MONTH_END', 'BANK_SETTLEMENT')),
    rate_x100 @BIGINT NOT NULL CHECK (rate_x100 > 0),
    effective_date @KEY(191) NOT NULL,
    source_note TEXT,
    created_by @ID @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    CHECK (from_currency != to_currency),
    UNIQUE(from_currency, to_currency, rate_type, effective_date)
);

CREATE TABLE IF NOT EXISTS chart_of_accounts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    parent_id @ID @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    account_code @KEY(191) NOT NULL UNIQUE,
    account_name @KEY(191) NOT NULL,
    account_type @KEY(191) NOT NULL CHECK (account_type IN ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'COGS', 'EXPENSE')),
    normal_balance TEXT NOT NULL CHECK (normal_balance IN ('DEBIT', 'CREDIT')),
    is_postable @INT NOT NULL DEFAULT 1 CHECK (is_postable IN (0, 1)),
    is_system @INT NOT NULL DEFAULT 0 CHECK (is_system IN (0, 1)),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS cost_centers (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    cc_code @KEY(191) NOT NULL UNIQUE,
    cc_name @KEY(191) NOT NULL,
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS fiscal_periods (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    period_code @KEY(191) NOT NULL UNIQUE,
    start_date @KEY(191) NOT NULL,
    end_date @KEY(191) NOT NULL,
    status @KEY(191) NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'CLOSING', 'LOCKED')),
    locked_by @ID @REF(users(id) ON DELETE RESTRICT),
    locked_at @TS_NULL,
    created_at @TS_DEFAULT,
    CHECK (start_date <= end_date)
);

CREATE TABLE IF NOT EXISTS journal_entries (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    entry_no @KEY(191) NOT NULL UNIQUE,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    period_id @ID NOT NULL @REF(fiscal_periods(id) ON DELETE RESTRICT),
    entry_date @KEY(191) NOT NULL,
    source_type @KEY(191) NOT NULL CHECK (source_type IN (
        'POS_SALE', 'POS_REFUND', 'POS_SHIFT_CLOSE', 'BANK_RECON',
        'VENDOR_BILL', 'VENDOR_PAYMENT', 'AR_INVOICE', 'AR_RECEIPT',
        'INVENTORY_ADJUST', 'STOCK_SHRINKAGE', 'PAYROLL_RUN', 'EXPENSE_PAYOUT',
        'ASSET_DEPRECIATION', 'EQUITY_INFLOW', 'DIVIDEND', 'LOAN_TX', 'MANUAL_ADJ', 'REVERSAL'
    )),
    source_id @ID,
    description TEXT NOT NULL,
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'POSTED', 'REVERSED')),
    reverses_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    reversed_by_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    posted_by @ID @REF(users(id) ON DELETE RESTRICT),
    posted_at @TS_NULL,
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS journal_lines (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    journal_entry_id @ID NOT NULL @REF(journal_entries(id) ON DELETE RESTRICT),
    line_no @INT NOT NULL CHECK (line_no > 0),
    account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    cost_center_id @ID @REF(cost_centers(id) ON DELETE RESTRICT),
    entry_type @KEY(191) NOT NULL CHECK (entry_type IN ('DEBIT', 'CREDIT')),
    currency_code @KEY(191) NOT NULL DEFAULT 'KHR' @REF(currencies(code) ON DELETE RESTRICT),
    amount_minor @BIGINT NOT NULL CHECK (amount_minor > 0),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    base_amount_khr @BIGINT NOT NULL CHECK (base_amount_khr > 0),
    memo TEXT,
    UNIQUE(journal_entry_id, line_no)
);

CREATE TABLE IF NOT EXISTS pos_shift_counts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    shift_id @ID NOT NULL @REF(pos_shifts(id) ON DELETE RESTRICT),
    payment_method_dict_id @ID NOT NULL @REF(dictionaries(id) ON DELETE RESTRICT),
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    counted_minor @BIGINT NOT NULL CHECK (counted_minor >= 0),
    expected_minor @BIGINT NOT NULL DEFAULT 0 CHECK (expected_minor >= 0),
    variance_minor @BIGINT NOT NULL DEFAULT 0,
    variance_khr @BIGINT NOT NULL DEFAULT 0,
    counted_at @TS_DEFAULT,
    UNIQUE(shift_id, payment_method_dict_id, currency_code)
);

CREATE TABLE IF NOT EXISTS pos_cash_movements (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    shift_id @ID NOT NULL @REF(pos_shifts(id) ON DELETE RESTRICT),
    movement_type @KEY(191) NOT NULL CHECK (movement_type IN ('FLOAT_IN', 'SAFE_DROP', 'PETTY_PAYOUT')),
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    amount_minor @BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr @BIGINT NOT NULL CHECK (base_amount_khr > 0),
    reason TEXT NOT NULL,
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS bank_accounts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    bank_name @KEY(191) NOT NULL,
    account_number @KEY(191) NOT NULL,
    account_type @KEY(191) NOT NULL CHECK (account_type IN ('CASH_SAFE', 'BANK', 'EWALLET_MERCHANT')),
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at @TS_DEFAULT,
    UNIQUE(bank_name, account_number, currency_code)
);

CREATE TABLE IF NOT EXISTS bank_statements (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    statement_date @KEY(191) NOT NULL,
    opening_balance_minor @BIGINT NOT NULL,
    closing_balance_minor @BIGINT NOT NULL,
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'RECONCILED')),
    imported_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    reconciled_by @ID @REF(users(id) ON DELETE RESTRICT),
    reconciled_at @TS_NULL,
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS bank_statement_lines (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    statement_id @ID NOT NULL @REF(bank_statements(id) ON DELETE RESTRICT),
    tx_date @KEY(191) NOT NULL,
    external_ref TEXT,
    description TEXT NOT NULL,
    amount_minor @BIGINT NOT NULL,
    fee_minor @BIGINT NOT NULL DEFAULT 0 CHECK (fee_minor >= 0),
    match_status @KEY(191) NOT NULL DEFAULT 'UNMATCHED' CHECK (match_status IN ('UNMATCHED', 'MATCHED', 'FEE_POSTED', 'DISPUTED')),
    matched_payment_id @ID @REF(payments(id) ON DELETE RESTRICT),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS vendors (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    vendor_code @KEY(191) NOT NULL UNIQUE,
    vendor_name @KEY(191) NOT NULL,
    contact_name @KEY(191),
    phone TEXT,
    email TEXT,
    village_id @ID @REF(villages(id) ON DELETE RESTRICT),
    default_currency @KEY(191) NOT NULL DEFAULT 'KHR' @REF(currencies(code) ON DELETE RESTRICT),
    payment_terms_days @INT NOT NULL DEFAULT 0 CHECK (payment_terms_days >= 0),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

CREATE TABLE IF NOT EXISTS purchase_requisitions (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    cost_center_id @ID @REF(cost_centers(id) ON DELETE RESTRICT),
    pr_number @KEY(191) NOT NULL UNIQUE,
    requested_by_user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    approved_by_user_id @ID @REF(users(id) ON DELETE RESTRICT),
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'SUBMITTED', 'APPROVED', 'REJECTED', 'CONVERTED')),
    reason TEXT NOT NULL,
    created_at @TS_DEFAULT,
    CHECK (approved_by_user_id IS NULL OR approved_by_user_id != requested_by_user_id)
);

CREATE TABLE IF NOT EXISTS purchase_requisition_items (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    pr_id @ID NOT NULL @REF(purchase_requisitions(id) ON DELETE RESTRICT),
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    variant_id @ID @REF(product_variants(id) ON DELETE RESTRICT),
    qty_milli @BIGINT NOT NULL CHECK (qty_milli > 0),
    est_unit_cost_khr @BIGINT NOT NULL DEFAULT 0 CHECK (est_unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS purchase_orders (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    vendor_id @ID NOT NULL @REF(vendors(id) ON DELETE RESTRICT),
    pr_id @ID @REF(purchase_requisitions(id) ON DELETE RESTRICT),
    po_number @KEY(191) NOT NULL UNIQUE,
    currency_code @KEY(191) NOT NULL DEFAULT 'KHR' @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor @BIGINT NOT NULL DEFAULT 0 CHECK (total_minor >= 0),
    base_total_khr @BIGINT NOT NULL DEFAULT 0 CHECK (base_total_khr >= 0),
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'APPROVED', 'PARTIAL_RECEIVED', 'RECEIVED', 'CANCELLED')),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS purchase_order_items (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    po_id @ID NOT NULL @REF(purchase_orders(id) ON DELETE RESTRICT),
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    variant_id @ID @REF(product_variants(id) ON DELETE RESTRICT),
    ordered_qty_milli @BIGINT NOT NULL CHECK (ordered_qty_milli > 0),
    received_qty_milli @BIGINT NOT NULL DEFAULT 0 CHECK (received_qty_milli >= 0),
    unit_cost_minor @BIGINT NOT NULL CHECK (unit_cost_minor >= 0),
    unit_cost_khr @BIGINT NOT NULL CHECK (unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS goods_receipts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    po_id @ID NOT NULL @REF(purchase_orders(id) ON DELETE RESTRICT),
    vendor_id @ID NOT NULL @REF(vendors(id) ON DELETE RESTRICT),
    grn_number @KEY(191) NOT NULL UNIQUE,
    received_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    received_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS goods_receipt_items (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    grn_id @ID NOT NULL @REF(goods_receipts(id) ON DELETE RESTRICT),
    po_item_id @ID NOT NULL @REF(purchase_order_items(id) ON DELETE RESTRICT),
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    variant_id @ID @REF(product_variants(id) ON DELETE RESTRICT),
    received_qty_milli @BIGINT NOT NULL CHECK (received_qty_milli > 0),
    unit_cost_khr @BIGINT NOT NULL CHECK (unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS stock_cost_lots (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    product_id @ID NOT NULL @REF(products(id) ON DELETE RESTRICT),
    variant_id @ID @REF(product_variants(id) ON DELETE RESTRICT),
    source_type @KEY(191) NOT NULL CHECK (source_type IN ('GRN', 'OPENING', 'RETURN', 'ADJUST_IN', 'TRANSFER_IN')),
    source_item_id @ID,
    grn_item_id @ID @REF(goods_receipt_items(id) ON DELETE RESTRICT),
    qty_received_milli @BIGINT NOT NULL CHECK (qty_received_milli > 0),
    qty_remaining_milli @BIGINT NOT NULL CHECK (qty_remaining_milli >= 0 AND qty_remaining_milli <= qty_received_milli),
    unit_cost_khr @BIGINT NOT NULL CHECK (unit_cost_khr >= 0),
    received_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS stock_lot_allocations (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    stock_ledger_id @ID NOT NULL @REF(stock_ledger(id) ON DELETE RESTRICT),
    lot_id @ID NOT NULL @REF(stock_cost_lots(id) ON DELETE RESTRICT),
    qty_milli @BIGINT NOT NULL CHECK (qty_milli > 0),
    unit_cost_khr @BIGINT NOT NULL CHECK (unit_cost_khr >= 0),
    total_cost_khr @BIGINT NOT NULL CHECK (total_cost_khr >= 0),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS vendor_bills (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    vendor_id @ID NOT NULL @REF(vendors(id) ON DELETE RESTRICT),
    bill_type @KEY(191) NOT NULL DEFAULT 'PO_STOCK' CHECK (bill_type IN ('PO_STOCK', 'SERVICE_NO_GRN')),
    po_id @ID @REF(purchase_orders(id) ON DELETE RESTRICT),
    goods_receipt_id @ID @REF(goods_receipts(id) ON DELETE RESTRICT),
    bill_number @KEY(191) NOT NULL UNIQUE,
    vendor_invoice_no @KEY(191) NOT NULL,
    bill_date @KEY(191) NOT NULL,
    due_date @KEY(191) NOT NULL,
    currency_code @KEY(191) NOT NULL DEFAULT 'KHR' @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor @BIGINT NOT NULL CHECK (total_minor > 0),
    base_total_khr @BIGINT NOT NULL CHECK (base_total_khr > 0),
    paid_khr @BIGINT NOT NULL DEFAULT 0 CHECK (paid_khr >= 0 AND paid_khr <= base_total_khr),
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'APPROVED', 'PARTIAL', 'PAID', 'VOID')),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    CHECK (po_id IS NULL OR bill_type = 'SERVICE_NO_GRN' OR goods_receipt_id IS NOT NULL),
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS vendor_bill_items (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    bill_id @ID NOT NULL @REF(vendor_bills(id) ON DELETE RESTRICT),
    po_item_id @ID @REF(purchase_order_items(id) ON DELETE RESTRICT),
    grn_item_id @ID @REF(goods_receipt_items(id) ON DELETE RESTRICT),
    account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    description TEXT NOT NULL,
    qty_milli @BIGINT NOT NULL DEFAULT 1000 CHECK (qty_milli > 0),
    unit_price_minor @BIGINT NOT NULL CHECK (unit_price_minor >= 0),
    line_total_minor @BIGINT NOT NULL CHECK (line_total_minor >= 0),
    line_total_khr @BIGINT NOT NULL CHECK (line_total_khr >= 0)
);

CREATE TABLE IF NOT EXISTS vendor_payments (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    vendor_id @ID NOT NULL @REF(vendors(id) ON DELETE RESTRICT),
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    payment_date @KEY(191) NOT NULL,
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor @BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr @BIGINT NOT NULL CHECK (base_amount_khr > 0),
    reference_no @KEY(191),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    paid_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS vendor_payment_allocations (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    vendor_payment_id @ID NOT NULL @REF(vendor_payments(id) ON DELETE RESTRICT),
    bill_id @ID NOT NULL @REF(vendor_bills(id) ON DELETE RESTRICT),
    allocated_khr @BIGINT NOT NULL CHECK (allocated_khr > 0),
    UNIQUE(vendor_payment_id, bill_id)
);

CREATE TABLE IF NOT EXISTS customer_credit_accounts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    customer_id @ID NOT NULL UNIQUE @REF(customers(id) ON DELETE RESTRICT),
    credit_limit_khr @BIGINT NOT NULL DEFAULT 0 CHECK (credit_limit_khr >= 0),
    payment_terms_days @INT NOT NULL DEFAULT 30 CHECK (payment_terms_days >= 0),
    is_blocked @INT NOT NULL DEFAULT 0 CHECK (is_blocked IN (0, 1)),
    updated_by @ID @REF(users(id) ON DELETE RESTRICT),
    updated_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS ar_invoices (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    customer_id @ID NOT NULL @REF(customers(id) ON DELETE RESTRICT),
    order_id @ID UNIQUE @REF(orders(id) ON DELETE RESTRICT),
    invoice_no @KEY(191) NOT NULL UNIQUE,
    invoice_date @KEY(191) NOT NULL,
    due_date @KEY(191) NOT NULL,
    currency_code @KEY(191) NOT NULL DEFAULT 'KHR' @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor @BIGINT NOT NULL CHECK (total_minor > 0),
    base_total_khr @BIGINT NOT NULL CHECK (base_total_khr > 0),
    collected_khr @BIGINT NOT NULL DEFAULT 0 CHECK (collected_khr >= 0 AND collected_khr <= base_total_khr),
    status @KEY(191) NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'PARTIAL', 'PAID', 'WRITTEN_OFF', 'VOID')),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS ar_receipts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    customer_id @ID NOT NULL @REF(customers(id) ON DELETE RESTRICT),
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    receipt_date @KEY(191) NOT NULL,
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor @BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr @BIGINT NOT NULL CHECK (base_amount_khr > 0),
    reference_no @KEY(191),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    received_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS ar_receipt_allocations (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    receipt_id @ID NOT NULL @REF(ar_receipts(id) ON DELETE RESTRICT),
    invoice_id @ID NOT NULL @REF(ar_invoices(id) ON DELETE RESTRICT),
    allocated_khr @BIGINT NOT NULL CHECK (allocated_khr > 0),
    UNIQUE(receipt_id, invoice_id)
);

CREATE TABLE IF NOT EXISTS staff_payroll_profiles (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    staff_id @ID NOT NULL @REF(staff(id) ON DELETE RESTRICT),
    base_currency @KEY(191) NOT NULL DEFAULT 'USD' @REF(currencies(code) ON DELETE RESTRICT),
    base_salary_minor @BIGINT NOT NULL CHECK (base_salary_minor >= 0),
    is_resident @INT NOT NULL DEFAULT 1 CHECK (is_resident IN (0, 1)),
    dependents_count @INT NOT NULL DEFAULT 0 CHECK (dependents_count >= 0),
    nssf_member_no @KEY(191),
    tax_tin TEXT,
    bank_name @KEY(191),
    bank_account_no @KEY(191),
    private_insurance_enrolled @INT NOT NULL DEFAULT 0 CHECK (private_insurance_enrolled IN (0, 1)),
    effective_from @KEY(191) NOT NULL,
    effective_to @KEY(191),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS tax_bracket_rules (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    rule_group @KEY(191) NOT NULL CHECK (rule_group IN ('TOS_RESIDENT', 'TOS_NON_RESIDENT', 'FRINGE_BENEFIT')),
    band_order @INT NOT NULL CHECK (band_order > 0),
    min_khr @BIGINT NOT NULL CHECK (min_khr >= 0),
    max_khr @BIGINT,
    rate_bps @BIGINT NOT NULL CHECK (rate_bps >= 0 AND rate_bps <= 10000),
    quick_deduction_khr @BIGINT NOT NULL DEFAULT 0 CHECK (quick_deduction_khr >= 0),
    dependent_relief_khr @BIGINT NOT NULL DEFAULT 150000 CHECK (dependent_relief_khr >= 0),
    effective_from @KEY(191) NOT NULL,
    effective_to @KEY(191),
    CHECK (max_khr IS NULL OR max_khr >= min_khr),
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS nssf_insurance_rules (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    scheme_code @KEY(191) NOT NULL CHECK (scheme_code IN ('NSSF_RISK', 'NSSF_HEALTH', 'NSSF_PENSION', 'PRIVATE_INSURANCE')),
    scheme_name @KEY(191) NOT NULL,
    calc_mode @KEY(191) NOT NULL DEFAULT 'PERCENT_CAPPED' CHECK (calc_mode IN ('PERCENT_CAPPED', 'FIXED_KHR')),
    wage_floor_khr @BIGINT NOT NULL DEFAULT 0 CHECK (wage_floor_khr >= 0),
    wage_ceiling_khr @BIGINT CHECK (wage_ceiling_khr IS NULL OR wage_ceiling_khr >= wage_floor_khr),
    employer_rate_bps @BIGINT NOT NULL DEFAULT 0 CHECK (employer_rate_bps >= 0 AND employer_rate_bps <= 10000),
    employee_rate_bps @BIGINT NOT NULL DEFAULT 0 CHECK (employee_rate_bps >= 0 AND employee_rate_bps <= 10000),
    fixed_employer_khr @BIGINT NOT NULL DEFAULT 0 CHECK (fixed_employer_khr >= 0),
    fixed_employee_khr @BIGINT NOT NULL DEFAULT 0 CHECK (fixed_employee_khr >= 0),
    is_tax_deductible @INT NOT NULL DEFAULT 0 CHECK (is_tax_deductible IN (0, 1)),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    effective_from @KEY(191) NOT NULL,
    effective_to @KEY(191),
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS payroll_component_types (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    comp_code @KEY(191) NOT NULL UNIQUE,
    comp_name @KEY(191) NOT NULL,
    comp_kind @KEY(191) NOT NULL CHECK (comp_kind IN ('EARNING', 'DEDUCTION')),
    is_taxable @INT NOT NULL DEFAULT 1 CHECK (is_taxable IN (0, 1)),
    is_nssf_base @INT NOT NULL DEFAULT 0 CHECK (is_nssf_base IN (0, 1)),
    account_id @ID @REF(chart_of_accounts(id) ON DELETE RESTRICT)
);

CREATE TABLE IF NOT EXISTS payroll_runs (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    period_id @ID NOT NULL @REF(fiscal_periods(id) ON DELETE RESTRICT),
    run_code @KEY(191) NOT NULL UNIQUE,
    pay_date @KEY(191) NOT NULL,
    salary_fx_rate_id @ID @REF(exchange_rates(id) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    total_gross_khr @BIGINT NOT NULL DEFAULT 0 CHECK (total_gross_khr >= 0),
    total_tax_khr @BIGINT NOT NULL DEFAULT 0 CHECK (total_tax_khr >= 0),
    total_nssf_emp_khr @BIGINT NOT NULL DEFAULT 0 CHECK (total_nssf_emp_khr >= 0),
    total_nssf_co_khr @BIGINT NOT NULL DEFAULT 0 CHECK (total_nssf_co_khr >= 0),
    total_insurance_khr @BIGINT NOT NULL DEFAULT 0 CHECK (total_insurance_khr >= 0),
    total_net_khr @BIGINT NOT NULL DEFAULT 0 CHECK (total_net_khr >= 0),
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'REVIEWED', 'APPROVED', 'PAID', 'CANCELLED')),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    paid_by @ID @REF(users(id) ON DELETE RESTRICT),
    approved_at @TS_NULL,
    paid_at @TS_NULL,
    created_at @TS_DEFAULT,
    CHECK (approved_by IS NULL OR approved_by != created_by),
    CHECK (paid_by IS NULL OR paid_by != created_by)
);

CREATE TABLE IF NOT EXISTS payroll_run_items (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    payroll_run_id @ID NOT NULL @REF(payroll_runs(id) ON DELETE RESTRICT),
    staff_id @ID NOT NULL @REF(staff(id) ON DELETE RESTRICT),
    profile_id @ID NOT NULL @REF(staff_payroll_profiles(id) ON DELETE RESTRICT),
    base_salary_khr @BIGINT NOT NULL CHECK (base_salary_khr >= 0),
    earnings_khr @BIGINT NOT NULL DEFAULT 0 CHECK (earnings_khr >= 0),
    gross_pay_khr @BIGINT NOT NULL CHECK (gross_pay_khr >= 0),
    taxable_pay_khr @BIGINT NOT NULL CHECK (taxable_pay_khr >= 0),
    tax_on_salary_khr @BIGINT NOT NULL DEFAULT 0 CHECK (tax_on_salary_khr >= 0),
    nssf_employee_khr @BIGINT NOT NULL DEFAULT 0 CHECK (nssf_employee_khr >= 0),
    nssf_employer_khr @BIGINT NOT NULL DEFAULT 0 CHECK (nssf_employer_khr >= 0),
    private_ins_emp_khr @BIGINT NOT NULL DEFAULT 0 CHECK (private_ins_emp_khr >= 0),
    private_ins_co_khr @BIGINT NOT NULL DEFAULT 0 CHECK (private_ins_co_khr >= 0),
    other_deductions_khr @BIGINT NOT NULL DEFAULT 0 CHECK (other_deductions_khr >= 0),
    net_pay_khr @BIGINT NOT NULL CHECK (net_pay_khr >= 0),
    rule_snapshot_json TEXT NOT NULL,
    UNIQUE(payroll_run_id, staff_id)
);

CREATE TABLE IF NOT EXISTS payroll_run_component_lines (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    run_item_id @ID NOT NULL @REF(payroll_run_items(id) ON DELETE RESTRICT),
    component_type_id @ID NOT NULL @REF(payroll_component_types(id) ON DELETE RESTRICT),
    amount_khr @BIGINT NOT NULL CHECK (amount_khr > 0),
    note TEXT
);

CREATE TABLE IF NOT EXISTS budgets (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    period_id @ID NOT NULL @REF(fiscal_periods(id) ON DELETE RESTRICT),
    cost_center_id @ID NOT NULL @REF(cost_centers(id) ON DELETE RESTRICT),
    account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    cap_khr @BIGINT NOT NULL CHECK (cap_khr >= 0),
    enforce_mode @KEY(191) NOT NULL DEFAULT 'WARN' CHECK (enforce_mode IN ('WARN', 'HARD_BLOCK')),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    UNIQUE(period_id, cost_center_id, account_id)
);

CREATE TABLE IF NOT EXISTS approval_rules (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    domain @KEY(191) NOT NULL CHECK (domain IN ('EXPENSE_REQUEST', 'PURCHASE_ORDER', 'PAYROLL_RUN', 'CAPITAL_DEPLOY')),
    min_khr @BIGINT NOT NULL DEFAULT 0 CHECK (min_khr >= 0),
    max_khr @BIGINT,
    required_role_id @ID NOT NULL @REF(roles(id) ON DELETE RESTRICT),
    step_order @INT NOT NULL CHECK (step_order > 0),
    require_separate_payer @INT NOT NULL DEFAULT 1 CHECK (require_separate_payer IN (0, 1)),
    is_active @INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    CHECK (max_khr IS NULL OR max_khr >= min_khr)
);

CREATE TABLE IF NOT EXISTS expense_requests (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    request_no @KEY(191) NOT NULL UNIQUE,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    cost_center_id @ID NOT NULL @REF(cost_centers(id) ON DELETE RESTRICT),
    account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    budget_id @ID @REF(budgets(id) ON DELETE RESTRICT),
    request_type @KEY(191) NOT NULL CHECK (request_type IN ('ADMIN_BOARD', 'PETTY_CASH', 'OPEX_REIMBURSE', 'FINANCE_EXECUTION', 'REPAIR_FIX', 'CAPEX_ASSET')),
    category_dict_id @ID @REF(dictionaries(id) ON DELETE RESTRICT),
    title TEXT NOT NULL,
    description TEXT NOT NULL,
    currency_code @KEY(191) NOT NULL DEFAULT 'KHR' @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    amount_minor @BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr @BIGINT NOT NULL CHECK (base_amount_khr > 0),
    receipt_url TEXT,
    status @KEY(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'SUBMITTED', 'MANAGER_APPROVED', 'FINANCE_APPROVED', 'EXEC_APPROVED', 'PAID', 'REJECTED', 'CANCELLED')),
    requester_user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    manager_approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    finance_approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    exec_approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    paid_from_bank_id @ID @REF(bank_accounts(id) ON DELETE RESTRICT),
    paid_by @ID @REF(users(id) ON DELETE RESTRICT),
    paid_at @TS_NULL,
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    rejection_reason TEXT,
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    CHECK (manager_approved_by IS NULL OR manager_approved_by != requester_user_id),
    CHECK (finance_approved_by IS NULL OR finance_approved_by != requester_user_id),
    CHECK (exec_approved_by IS NULL OR exec_approved_by != requester_user_id),
    CHECK (paid_by IS NULL OR paid_by != requester_user_id)
);

CREATE TABLE IF NOT EXISTS approval_logs (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    domain @KEY(191) NOT NULL,
    record_id @ID NOT NULL,
    step_order @INT NOT NULL DEFAULT 1,
    action @KEY(191) NOT NULL CHECK (action IN ('SUBMIT', 'APPROVE', 'REJECT', 'PAY', 'LOCK')),
    actor_user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    comment TEXT,
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS fixed_assets (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    asset_code @KEY(191) NOT NULL UNIQUE,
    asset_name @KEY(191) NOT NULL,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    cost_center_id @ID NOT NULL @REF(cost_centers(id) ON DELETE RESTRICT),
    asset_account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    accum_depr_account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    depr_expense_account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    vendor_bill_id @ID @REF(vendor_bills(id) ON DELETE RESTRICT),
    expense_request_id @ID @REF(expense_requests(id) ON DELETE RESTRICT),
    acquisition_date @KEY(191) NOT NULL,
    purchase_cost_khr @BIGINT NOT NULL CHECK (purchase_cost_khr > 0),
    salvage_value_khr @BIGINT NOT NULL DEFAULT 0 CHECK (salvage_value_khr >= 0 AND salvage_value_khr < purchase_cost_khr),
    useful_life_months @INT NOT NULL CHECK (useful_life_months > 0),
    accumulated_depr_khr @BIGINT NOT NULL DEFAULT 0 CHECK (accumulated_depr_khr >= 0),
    status @KEY(191) NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'FULLY_DEPRECIATED', 'DISPOSED')),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS asset_depreciation_runs (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    asset_id @ID NOT NULL @REF(fixed_assets(id) ON DELETE RESTRICT),
    period_id @ID NOT NULL @REF(fiscal_periods(id) ON DELETE RESTRICT),
    depr_amount_khr @BIGINT NOT NULL CHECK (depr_amount_khr > 0),
    journal_entry_id @ID NOT NULL @REF(journal_entries(id) ON DELETE RESTRICT),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    UNIQUE(asset_id, period_id)
);

CREATE TABLE IF NOT EXISTS stakeholders (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    stakeholder_code @KEY(191) NOT NULL UNIQUE,
    full_name @KEY(191) NOT NULL,
    stakeholder_type @KEY(191) NOT NULL CHECK (stakeholder_type IN ('FOUNDER', 'EQUITY_INVESTOR', 'LENDER', 'BANK')),
    phone TEXT,
    email TEXT,
    village_id @ID @REF(villages(id) ON DELETE RESTRICT),
    linked_user_id @ID @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS equity_investments (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    stakeholder_id @ID NOT NULL @REF(stakeholders(id) ON DELETE RESTRICT),
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    round_name @KEY(191) NOT NULL,
    share_class TEXT NOT NULL DEFAULT 'COMMON',
    shares_issued @INT NOT NULL DEFAULT 0 CHECK (shares_issued >= 0),
    ownership_bps @BIGINT NOT NULL DEFAULT 0 CHECK (ownership_bps >= 0 AND ownership_bps <= 10000),
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor @BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr @BIGINT NOT NULL CHECK (base_amount_khr > 0),
    invested_date @KEY(191) NOT NULL,
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    recorded_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS dividends (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    period_id @ID NOT NULL @REF(fiscal_periods(id) ON DELETE RESTRICT),
    declared_date @KEY(191) NOT NULL,
    total_dividend_khr @BIGINT NOT NULL CHECK (total_dividend_khr > 0),
    status @KEY(191) NOT NULL DEFAULT 'DECLARED' CHECK (status IN ('DECLARED', 'APPROVED', 'PAID')),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    declared_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    approved_by @ID @REF(users(id) ON DELETE RESTRICT),
    CHECK (approved_by IS NULL OR approved_by != declared_by)
);

CREATE TABLE IF NOT EXISTS dividend_payouts (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    dividend_id @ID NOT NULL @REF(dividends(id) ON DELETE RESTRICT),
    stakeholder_id @ID NOT NULL @REF(stakeholders(id) ON DELETE RESTRICT),
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    gross_khr @BIGINT NOT NULL CHECK (gross_khr > 0),
    wht_khr @BIGINT NOT NULL DEFAULT 0 CHECK (wht_khr >= 0),
    net_paid_khr @BIGINT NOT NULL CHECK (net_paid_khr > 0),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    paid_at TEXT
);

CREATE TABLE IF NOT EXISTS financing_loans (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    loan_code @KEY(191) NOT NULL UNIQUE,
    stakeholder_id @ID NOT NULL @REF(stakeholders(id) ON DELETE RESTRICT),
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    liability_account_id @ID NOT NULL @REF(chart_of_accounts(id) ON DELETE RESTRICT),
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    principal_minor @BIGINT NOT NULL CHECK (principal_minor > 0),
    principal_khr @BIGINT NOT NULL CHECK (principal_khr > 0),
    outstanding_principal_khr @BIGINT NOT NULL CHECK (outstanding_principal_khr >= 0),
    annual_interest_bps @BIGINT NOT NULL DEFAULT 0 CHECK (annual_interest_bps >= 0),
    disbursed_date @KEY(191) NOT NULL,
    maturity_date @KEY(191) NOT NULL,
    status @KEY(191) NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'PAID_OFF', 'DEFAULTED')),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT)
);

CREATE TABLE IF NOT EXISTS loan_schedules (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    loan_id @ID NOT NULL @REF(financing_loans(id) ON DELETE RESTRICT),
    installment_no @INT NOT NULL CHECK (installment_no > 0),
    due_date @KEY(191) NOT NULL,
    principal_due_khr @BIGINT NOT NULL CHECK (principal_due_khr >= 0),
    interest_due_khr @BIGINT NOT NULL CHECK (interest_due_khr >= 0),
    status @KEY(191) NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING', 'PARTIAL', 'PAID')),
    UNIQUE(loan_id, installment_no)
);

CREATE TABLE IF NOT EXISTS loan_payments (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    loan_id @ID NOT NULL @REF(financing_loans(id) ON DELETE RESTRICT),
    schedule_id @ID @REF(loan_schedules(id) ON DELETE RESTRICT),
    bank_account_id @ID NOT NULL @REF(bank_accounts(id) ON DELETE RESTRICT),
    payment_date @KEY(191) NOT NULL,
    currency_code @KEY(191) NOT NULL @REF(currencies(code) ON DELETE RESTRICT),
    fx_rate_x100 @BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    principal_paid_khr @BIGINT NOT NULL CHECK (principal_paid_khr >= 0),
    interest_paid_khr @BIGINT NOT NULL CHECK (interest_paid_khr >= 0),
    wht_khr @BIGINT NOT NULL DEFAULT 0 CHECK (wht_khr >= 0),
    journal_entry_id @ID @REF(journal_entries(id) ON DELETE RESTRICT),
    paid_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

CREATE TABLE IF NOT EXISTS capital_deployments (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    project_code @KEY(191) NOT NULL UNIQUE,
    project_name @KEY(191) NOT NULL,
    org_unit_id @ID NOT NULL @REF(org_units(id) ON DELETE RESTRICT),
    cost_center_id @ID NOT NULL @REF(cost_centers(id) ON DELETE RESTRICT),
    allocated_khr @BIGINT NOT NULL CHECK (allocated_khr > 0),
    start_date @KEY(191) NOT NULL,
    target_roi_bps @BIGINT NOT NULL DEFAULT 0,
    status @KEY(191) NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('PLANNED', 'ACTIVE', 'COMPLETED', 'CANCELLED')),
    created_by @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT
);

-- ============================================================================
-- 8. IMPORT/EXPORT PROVENANCE
-- ============================================================================

CREATE TABLE IF NOT EXISTS import_batches (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    kind @KEY(191) NOT NULL,
    file_name @KEY(191),
    file_sha256 @KEY(64) NOT NULL,
    file_bytes @BIGINT NOT NULL,
    file_text @LONGTEXT NOT NULL,
    maker_org @KEY(191),
    total_rows @INT NOT NULL DEFAULT 0,
    clean_rows @INT NOT NULL DEFAULT 0,
    reject_rows @INT NOT NULL DEFAULT 0,
    reject_report TEXT,
    status @KEY(16) NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'applied', 'rejected')),
    maker_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    made_at @TS_DEFAULT,
    checker_id @ID @REF(users(id) ON DELETE RESTRICT),
    checked_at @TS_NULL,
    applied_at @TS_NULL,
    applied_rows @INT NULL,
    unchanged_rows @INT NULL
);

CREATE TABLE IF NOT EXISTS export_logs (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    kind @KEY(191) NOT NULL,
    file_name @KEY(191),
    file_sha256 @KEY(64) NOT NULL,
    bytes @BIGINT NOT NULL,
    row_count @INT NULL,
    user_id @ID NOT NULL @REF(users(id) ON DELETE RESTRICT),
    at @TS_DEFAULT
);

-- ============================================================================
-- 9. INDEXES
-- ============================================================================

CREATE INDEX @IF_NOT_EXISTS idx_user_sessions_user ON user_sessions(user_id);
CREATE INDEX @IF_NOT_EXISTS idx_user_sessions_expires ON user_sessions(expires_at);
CREATE INDEX @IF_NOT_EXISTS idx_user_sessions_group ON user_sessions(switch_group);
CREATE INDEX @IF_NOT_EXISTS idx_orders_org_unit ON orders(org_unit_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_orders_shift ON orders(shift_id, created_at);
CREATE INDEX @IF_NOT_EXISTS idx_orders_customer ON orders(customer_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_orders_staff ON orders(staff_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_order_items_order ON order_items(order_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_payments_order ON payments(order_id, payment_status);
CREATE INDEX @IF_NOT_EXISTS idx_payments_shift ON payments(shift_id, settlement_status);
CREATE INDEX @IF_NOT_EXISTS idx_stock_ledger_ref ON stock_ledger(stock_id, reference_type, created_at);
CREATE INDEX @IF_NOT_EXISTS idx_deliveries_order ON deliveries(order_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_stocks_product ON inventory_stocks(product_id, org_unit_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_alerts_user ON system_alerts(user_id, is_seen, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_translations_lookup ON translations(language_id, trans_key, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_product_images_product ON product_images(product_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_product_reviews_product_feed ON product_reviews(product_id, created_at, id) @NO_MYSQL(WHERE deleted_at IS NULL);
CREATE INDEX @IF_NOT_EXISTS idx_product_reviews_parent_feed ON product_reviews(parent_id, created_at, id) @NO_MYSQL(WHERE deleted_at IS NULL);
CREATE INDEX @IF_NOT_EXISTS idx_product_reviews_user_feed ON product_reviews(user_id, created_at, id) @NO_MYSQL(WHERE deleted_at IS NULL);
CREATE INDEX @IF_NOT_EXISTS idx_product_reviews_rating ON product_reviews(product_id, rating) @NO_MYSQL(WHERE deleted_at IS NULL AND rating IS NOT NULL);
@NO_MYSQL(CREATE UNIQUE INDEX IF NOT EXISTS uq_product_reviews_root_user ON product_reviews(product_id, user_id) WHERE parent_id IS NULL AND deleted_at IS NULL;)
@MYSQL_ONLY(CREATE UNIQUE INDEX uq_product_reviews_root_user ON product_reviews(root_user_key);)
CREATE INDEX @IF_NOT_EXISTS idx_review_likes_user ON review_likes(user_id, created_at);
CREATE INDEX @IF_NOT_EXISTS idx_customer_interactions_customer ON customer_interactions(customer_id, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_customer_interactions_user ON customer_interactions(user_id, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_customer_interactions_kind ON customer_interactions(kind, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_customer_interactions_visitor ON customer_interactions(visitor_id, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_customer_interactions_source ON customer_interactions(source, kind, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_audit_logs_created ON audit_logs(created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_audit_logs_user ON audit_logs(user_id, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_audit_logs_table ON audit_logs(table_name, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_audit_logs_severity ON audit_logs(severity, created_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_fx_lookup ON exchange_rates(from_currency, to_currency, rate_type, effective_date);
CREATE INDEX @IF_NOT_EXISTS idx_je_period_status ON journal_entries(period_id, status, entry_date);
CREATE INDEX @IF_NOT_EXISTS idx_je_source ON journal_entries(source_type, source_id);
CREATE INDEX @IF_NOT_EXISTS idx_jl_account ON journal_lines(account_id, cost_center_id);
CREATE INDEX @IF_NOT_EXISTS idx_lots_fifo ON stock_cost_lots(org_unit_id, product_id, variant_id, qty_remaining_milli, received_at, id);
CREATE INDEX @IF_NOT_EXISTS idx_lot_alloc_ledger ON stock_lot_allocations(stock_ledger_id);
CREATE INDEX @IF_NOT_EXISTS idx_vendor_bills_aging ON vendor_bills(vendor_id, status, due_date);
CREATE INDEX @IF_NOT_EXISTS idx_ar_invoices_aging ON ar_invoices(customer_id, status, due_date);
CREATE INDEX @IF_NOT_EXISTS idx_expense_req_status ON expense_requests(org_unit_id, status, request_type);
CREATE INDEX @IF_NOT_EXISTS idx_payroll_profile_eff ON staff_payroll_profiles(staff_id, effective_from, effective_to);

-- ============================================================================
-- 10. VIEWS
-- ============================================================================

CREATE VIEW IF NOT EXISTS v_active_users AS
SELECT * FROM users WHERE deleted_at IS NULL;

CREATE VIEW IF NOT EXISTS v_active_products AS
SELECT * FROM products WHERE deleted_at IS NULL;

CREATE VIEW IF NOT EXISTS v_active_orders AS
SELECT * FROM orders WHERE deleted_at IS NULL;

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
    @IFNULL(p.paid_khr, 0) AS total_paid_khr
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

CREATE VIEW IF NOT EXISTS v_geo_hierarchy AS
SELECT
    v.id AS id,
    v.vill_id AS village_code,
    v.name_kh AS village_name,
    c.name_kh AS commune_name,
    d.name_kh AS district_name,
    p.name_kh AS province_name,
    v.deleted_at AS deleted_at,
    v.created_at AS created_at
FROM villages v
JOIN communes c ON v.commune_id = c.id
JOIN districts d ON c.district_id = d.id
JOIN provinces p ON d.province_id = p.id;

CREATE VIEW IF NOT EXISTS v_finance_stock_flow_daily AS
SELECT
    @TS_DAY(sl.created_at) AS tx_day,
    @TS_WEEK(sl.created_at) AS tx_week,
    @TS_MONTH(sl.created_at) AS tx_month,
    @TS_YEAR(sl.created_at) AS tx_year,
    s.org_unit_id,
    SUM(CASE WHEN sl.reference_type IN ('GRN', 'OPENING') THEN sl.total_cost_khr ELSE 0 END) AS buy_in_khr,
    SUM(CASE WHEN sl.reference_type = 'ORDER' THEN -sl.total_cost_khr ELSE 0 END) AS cogs_khr,
    SUM(CASE WHEN sl.reference_type = 'SHRINKAGE' THEN -sl.total_cost_khr ELSE 0 END) AS shrinkage_khr
FROM stock_ledger sl
JOIN inventory_stocks s ON s.id = sl.stock_id
GROUP BY tx_day, tx_week, tx_month, tx_year, s.org_unit_id;

CREATE VIEW IF NOT EXISTS v_trial_balance AS
SELECT
    coa.account_code,
    coa.account_name,
    coa.account_type,
    coa.normal_balance,
    COALESCE(SUM(CASE WHEN jl.entry_type = 'DEBIT' THEN jl.base_amount_khr ELSE 0 END), 0) AS total_debit_khr,
    COALESCE(SUM(CASE WHEN jl.entry_type = 'CREDIT' THEN jl.base_amount_khr ELSE 0 END), 0) AS total_credit_khr,
    COALESCE(SUM(
        CASE
            WHEN coa.normal_balance = 'DEBIT' AND jl.entry_type = 'DEBIT' THEN jl.base_amount_khr
            WHEN coa.normal_balance = 'DEBIT' AND jl.entry_type = 'CREDIT' THEN -jl.base_amount_khr
            WHEN coa.normal_balance = 'CREDIT' AND jl.entry_type = 'CREDIT' THEN jl.base_amount_khr
            ELSE -jl.base_amount_khr
        END
    ), 0) AS net_balance_khr
FROM chart_of_accounts coa
LEFT JOIN journal_lines jl ON jl.account_id = coa.id
LEFT JOIN journal_entries je ON je.id = jl.journal_entry_id AND je.status = 'POSTED'
WHERE coa.is_postable = 1
GROUP BY coa.id, coa.account_code, coa.account_name, coa.account_type, coa.normal_balance;

CREATE VIEW IF NOT EXISTS v_income_statement AS
SELECT
    fp.period_code,
    je.org_unit_id,
    coa.account_type,
    coa.account_code,
    coa.account_name,
    SUM(
        CASE
            WHEN coa.account_type = 'REVENUE' AND jl.entry_type = 'CREDIT' THEN jl.base_amount_khr
            WHEN coa.account_type = 'REVENUE' AND jl.entry_type = 'DEBIT' THEN -jl.base_amount_khr
            WHEN coa.account_type IN ('COGS', 'EXPENSE') AND jl.entry_type = 'DEBIT' THEN jl.base_amount_khr
            ELSE -jl.base_amount_khr
        END
    ) AS amount_khr
FROM journal_lines jl
JOIN journal_entries je ON je.id = jl.journal_entry_id
JOIN fiscal_periods fp ON fp.id = je.period_id
JOIN chart_of_accounts coa ON coa.id = jl.account_id
WHERE je.status = 'POSTED'
  AND coa.account_type IN ('REVENUE', 'COGS', 'EXPENSE')
GROUP BY fp.period_code, je.org_unit_id, coa.account_type, coa.account_code, coa.account_name;

CREATE VIEW IF NOT EXISTS v_balance_sheet AS
SELECT
    coa.account_type,
    coa.account_code,
    coa.account_name,
    SUM(
        CASE
            WHEN coa.normal_balance = 'DEBIT' AND jl.entry_type = 'DEBIT' THEN jl.base_amount_khr
            WHEN coa.normal_balance = 'DEBIT' AND jl.entry_type = 'CREDIT' THEN -jl.base_amount_khr
            WHEN coa.normal_balance = 'CREDIT' AND jl.entry_type = 'CREDIT' THEN jl.base_amount_khr
            ELSE -jl.base_amount_khr
        END
    ) AS balance_khr
FROM journal_lines jl
JOIN journal_entries je ON je.id = jl.journal_entry_id
JOIN chart_of_accounts coa ON coa.id = jl.account_id
WHERE je.status = 'POSTED'
  AND coa.account_type IN ('ASSET', 'LIABILITY', 'EQUITY')
GROUP BY coa.account_type, coa.account_code, coa.account_name;

CREATE VIEW IF NOT EXISTS v_ar_aging AS
SELECT
    ar.id AS invoice_id,
    ar.invoice_no,
    ar.customer_id,
    ar.due_date,
    (ar.base_total_khr - ar.collected_khr) AS balance_due_khr,
    @DAYS_OVERDUE(ar.due_date) AS days_overdue,
    CASE
        WHEN @TODAY_LTE(ar.due_date) THEN 'CURRENT'
        WHEN @OVERDUE_LE(ar.due_date, 30) THEN '1_30_DAYS'
        WHEN @OVERDUE_LE(ar.due_date, 60) THEN '31_60_DAYS'
        WHEN @OVERDUE_LE(ar.due_date, 90) THEN '61_90_DAYS'
        ELSE '90_PLUS_DAYS'
    END AS aging_bucket
FROM ar_invoices ar
WHERE ar.status IN ('OPEN', 'PARTIAL');

CREATE VIEW IF NOT EXISTS v_ap_aging AS
SELECT
    vb.id AS bill_id,
    vb.bill_number,
    vb.vendor_id,
    vb.due_date,
    (vb.base_total_khr - vb.paid_khr) AS balance_due_khr,
    @DAYS_OVERDUE(vb.due_date) AS days_overdue,
    CASE
        WHEN @TODAY_LTE(vb.due_date) THEN 'CURRENT'
        WHEN @OVERDUE_LE(vb.due_date, 30) THEN '1_30_DAYS'
        WHEN @OVERDUE_LE(vb.due_date, 60) THEN '31_60_DAYS'
        WHEN @OVERDUE_LE(vb.due_date, 90) THEN '61_90_DAYS'
        ELSE '90_PLUS_DAYS'
    END AS aging_bucket
FROM vendor_bills vb
WHERE vb.status IN ('APPROVED', 'PARTIAL');

CREATE VIEW IF NOT EXISTS v_budget_vs_actual AS
SELECT
    fp.period_code,
    cc.cc_code,
    cc.cc_name,
    coa.account_code,
    coa.account_name,
    b.cap_khr AS budget_cap_khr,
    COALESCE(SUM(CASE WHEN je.status = 'POSTED' AND jl.entry_type = 'DEBIT' THEN jl.base_amount_khr
                      WHEN je.status = 'POSTED' AND jl.entry_type = 'CREDIT' THEN -jl.base_amount_khr
                      ELSE 0 END), 0) AS actual_khr,
    (b.cap_khr - COALESCE(SUM(CASE WHEN je.status = 'POSTED' AND jl.entry_type = 'DEBIT' THEN jl.base_amount_khr
                                   WHEN je.status = 'POSTED' AND jl.entry_type = 'CREDIT' THEN -jl.base_amount_khr
                                   ELSE 0 END), 0)) AS remaining_khr
FROM budgets b
JOIN fiscal_periods fp ON fp.id = b.period_id
JOIN cost_centers cc ON cc.id = b.cost_center_id
JOIN chart_of_accounts coa ON coa.id = b.account_id
LEFT JOIN journal_lines jl ON jl.account_id = b.account_id AND jl.cost_center_id = b.cost_center_id
LEFT JOIN journal_entries je ON je.id = jl.journal_entry_id AND je.period_id = b.period_id
GROUP BY b.id, fp.period_code, cc.cc_code, cc.cc_name, coa.account_code, coa.account_name, b.cap_khr;

CREATE VIEW IF NOT EXISTS v_payroll_run_report AS
SELECT
    pr.run_code,
    fp.period_code,
    ou.ou_name AS branch_name,
    st.staff_code,
    u.name AS employee_name,
    pri.base_salary_khr,
    pri.earnings_khr,
    pri.gross_pay_khr,
    pri.taxable_pay_khr,
    pri.tax_on_salary_khr,
    pri.nssf_employee_khr,
    pri.nssf_employer_khr,
    pri.private_ins_emp_khr,
    pri.private_ins_co_khr,
    pri.other_deductions_khr,
    pri.net_pay_khr,
    (pri.gross_pay_khr + pri.nssf_employer_khr + pri.private_ins_co_khr) AS total_company_cost_khr,
    pr.status AS run_status
FROM payroll_run_items pri
JOIN payroll_runs pr ON pr.id = pri.payroll_run_id
JOIN fiscal_periods fp ON fp.id = pr.period_id
JOIN org_units ou ON ou.id = pr.org_unit_id
JOIN staff st ON st.id = pri.staff_id
JOIN users u ON u.id = st.user_id;
