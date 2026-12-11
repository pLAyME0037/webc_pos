-- ============================================================================
-- MYSQL/MARIADB ENTERPRISE FINANCE MODULE (migration 0016_finance_core)
-- Depends on: 0003_pos_eshop (integer money/stock + pos_shifts), 0015
-- (the plan in wiki/finance.md called this 0010_finance_core, but 0010
-- through 0015 were already taken by account_switch..activity_blame, so
-- it lands last).
-- Base reporting currency: KHR (whole integer Riels).
-- Foreign currency USD: integer cents (100 = $1.00).
-- Exchange rate scaling: fx_rate_x100 = KHR * 100 per 1 major unit (KHR = 100).
-- Conversion helper: base_khr = (usd_cents * fx_rate_x100 + 5000) / 10000.
--
-- financial_ledgers (legacy REAL dollars) is dropped at the end of this
-- file: chart_of_accounts + journal_entries + journal_lines replace it.
-- ============================================================================


-- ============================================================================
-- 1. CURRENCIES, EXCHANGE RATES, COA, COST CENTERS & FISCAL PERIODS
-- ============================================================================

CREATE TABLE IF NOT EXISTS currencies (
    code VARCHAR(191) PRIMARY KEY CHECK (code IN ('KHR', 'USD')),
    name TEXT NOT NULL,
    symbol TEXT NOT NULL,
    minor_unit_scale INT NOT NULL CHECK (minor_unit_scale IN (1, 100)),
    is_base INT NOT NULL DEFAULT 0 CHECK (is_base IN (0, 1)),
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1))
);

CREATE TABLE IF NOT EXISTS exchange_rates (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    from_currency VARCHAR(191) NOT NULL,
    to_currency VARCHAR(191) NOT NULL,
    rate_type VARCHAR(191) NOT NULL CHECK (rate_type IN ('POS_CASHIER', 'MARKET_MID', 'GDT_DAILY', 'GDT_15TH', 'GDT_MONTH_END', 'BANK_SETTLEMENT')),
    rate_x100 BIGINT NOT NULL CHECK (rate_x100 > 0), -- 405000 = 4,050.00 KHR per 1 USD
    effective_date VARCHAR(191) NOT NULL, -- YYYY-MM-DD
    source_note TEXT,
    created_by TEXT,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (from_currency != to_currency),
    UNIQUE(from_currency, to_currency, rate_type, effective_date)
);

CREATE TABLE IF NOT EXISTS chart_of_accounts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    parent_id VARCHAR(36),
    account_code VARCHAR(191) NOT NULL UNIQUE,
    account_name VARCHAR(191) NOT NULL,
    account_type VARCHAR(191) NOT NULL CHECK (account_type IN ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'COGS', 'EXPENSE')),
    normal_balance TEXT NOT NULL CHECK (normal_balance IN ('DEBIT', 'CREDIT')),
    is_postable INT NOT NULL DEFAULT 1 CHECK (is_postable IN (0, 1)),
    is_system INT NOT NULL DEFAULT 0 CHECK (is_system IN (0, 1)),
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS cost_centers (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    cc_code VARCHAR(191) NOT NULL UNIQUE,
    cc_name VARCHAR(191) NOT NULL,
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS fiscal_periods (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    period_code VARCHAR(191) NOT NULL UNIQUE, -- YYYY-MM
    start_date VARCHAR(191) NOT NULL,
    end_date VARCHAR(191) NOT NULL,
    status VARCHAR(191) NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'CLOSING', 'LOCKED')),
    locked_by TEXT,
    locked_at DATETIME NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (start_date <= end_date)
);


-- ============================================================================
-- 2. APPEND-ONLY DOUBLE-ENTRY GENERAL LEDGER
-- ============================================================================

CREATE TABLE IF NOT EXISTS journal_entries (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    entry_no VARCHAR(191) NOT NULL UNIQUE,
    org_unit_id VARCHAR(36) NOT NULL,
    period_id VARCHAR(36) NOT NULL,
    entry_date VARCHAR(191) NOT NULL, -- YYYY-MM-DD
    source_type VARCHAR(191) NOT NULL CHECK (source_type IN (
        'POS_SALE', 'POS_REFUND', 'POS_SHIFT_CLOSE', 'BANK_RECON',
        'VENDOR_BILL', 'VENDOR_PAYMENT', 'AR_INVOICE', 'AR_RECEIPT',
        'INVENTORY_ADJUST', 'STOCK_SHRINKAGE', 'PAYROLL_RUN', 'EXPENSE_PAYOUT',
        'ASSET_DEPRECIATION', 'EQUITY_INFLOW', 'DIVIDEND', 'LOAN_TX', 'MANUAL_ADJ', 'REVERSAL'
    )),
    source_id VARCHAR(36),
    description TEXT NOT NULL,
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'POSTED', 'REVERSED')),
    reverses_entry_id VARCHAR(36),
    reversed_by_entry_id VARCHAR(36),
    created_by TEXT NOT NULL,
    posted_by TEXT,
    posted_at DATETIME NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS journal_lines (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    journal_entry_id VARCHAR(36) NOT NULL,
    line_no INT NOT NULL CHECK (line_no > 0),
    account_id VARCHAR(36) NOT NULL,
    cost_center_id VARCHAR(36),
    entry_type VARCHAR(191) NOT NULL CHECK (entry_type IN ('DEBIT', 'CREDIT')),
    currency_code VARCHAR(191) NOT NULL DEFAULT 'KHR',
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    base_amount_khr BIGINT NOT NULL CHECK (base_amount_khr > 0),
    memo TEXT,
    UNIQUE(journal_entry_id, line_no)
);


-- ============================================================================
-- 3. POS SHIFT BLIND COUNTS, CASH MOVEMENTS & BANK RECONCILIATION
-- ============================================================================

CREATE TABLE IF NOT EXISTS pos_shift_counts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    shift_id VARCHAR(36) NOT NULL,
    payment_method_dict_id VARCHAR(36) NOT NULL,
    currency_code VARCHAR(191) NOT NULL,
    counted_minor BIGINT NOT NULL CHECK (counted_minor >= 0),
    expected_minor BIGINT NOT NULL DEFAULT 0 CHECK (expected_minor >= 0),
    variance_minor BIGINT NOT NULL DEFAULT 0, -- counted_minor - expected_minor
    variance_khr BIGINT NOT NULL DEFAULT 0,
    counted_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    UNIQUE(shift_id, payment_method_dict_id, currency_code)
);

CREATE TABLE IF NOT EXISTS pos_cash_movements (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    shift_id VARCHAR(36) NOT NULL,
    movement_type VARCHAR(191) NOT NULL CHECK (movement_type IN ('FLOAT_IN', 'SAFE_DROP', 'PETTY_PAYOUT')),
    currency_code VARCHAR(191) NOT NULL,
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr BIGINT NOT NULL CHECK (base_amount_khr > 0),
    reason TEXT NOT NULL,
    created_by TEXT NOT NULL,
    approved_by TEXT,
    journal_entry_id VARCHAR(36),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS bank_accounts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    account_id VARCHAR(36) NOT NULL,
    bank_name VARCHAR(191) NOT NULL, -- Cash Safe, ABA Bank, Wing, ACLEDA
    account_number VARCHAR(191) NOT NULL,
    account_type VARCHAR(191) NOT NULL CHECK (account_type IN ('CASH_SAFE', 'BANK', 'EWALLET_MERCHANT')),
    currency_code VARCHAR(191) NOT NULL,
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    UNIQUE(bank_name, account_number, currency_code)
);

CREATE TABLE IF NOT EXISTS bank_statements (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    bank_account_id VARCHAR(36) NOT NULL,
    statement_date VARCHAR(191) NOT NULL,
    opening_balance_minor BIGINT NOT NULL,
    closing_balance_minor BIGINT NOT NULL,
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'RECONCILED')),
    imported_by TEXT NOT NULL,
    reconciled_by TEXT,
    reconciled_at DATETIME NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS bank_statement_lines (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    statement_id VARCHAR(36) NOT NULL,
    tx_date VARCHAR(191) NOT NULL,
    external_ref TEXT,
    description TEXT NOT NULL,
    amount_minor BIGINT NOT NULL, -- positive credit/deposit, negative debit/fee
    fee_minor BIGINT NOT NULL DEFAULT 0 CHECK (fee_minor >= 0),
    match_status VARCHAR(191) NOT NULL DEFAULT 'UNMATCHED' CHECK (match_status IN ('UNMATCHED', 'MATCHED', 'FEE_POSTED', 'DISPUTED')),
    matched_payment_id VARCHAR(36),
    journal_entry_id VARCHAR(36),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);


-- ============================================================================
-- 4. PURCHASING (3-WAY MATCH), FIFO STOCK LOTS & ACCOUNTS PAYABLE
-- ============================================================================

CREATE TABLE IF NOT EXISTS vendors (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    vendor_code VARCHAR(191) NOT NULL UNIQUE,
    vendor_name VARCHAR(191) NOT NULL,
    contact_name VARCHAR(191),
    phone TEXT,
    email TEXT,
    village_id VARCHAR(36),
    default_currency VARCHAR(191) NOT NULL DEFAULT 'KHR',
    payment_terms_days INT NOT NULL DEFAULT 0 CHECK (payment_terms_days >= 0),
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    deleted_at TEXT DEFAULT NULL
);

CREATE TABLE IF NOT EXISTS purchase_requisitions (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    cost_center_id VARCHAR(36),
    pr_number VARCHAR(191) NOT NULL UNIQUE,
    requested_by_user_id VARCHAR(36) NOT NULL,
    approved_by_user_id VARCHAR(36),
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'SUBMITTED', 'APPROVED', 'REJECTED', 'CONVERTED')),
    reason TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (approved_by_user_id IS NULL OR approved_by_user_id != requested_by_user_id)
);

CREATE TABLE IF NOT EXISTS purchase_requisition_items (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    pr_id VARCHAR(36) NOT NULL,
    product_id VARCHAR(36) NOT NULL,
    variant_id VARCHAR(36),
    qty_milli BIGINT NOT NULL CHECK (qty_milli > 0),
    est_unit_cost_khr BIGINT NOT NULL DEFAULT 0 CHECK (est_unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS purchase_orders (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    vendor_id VARCHAR(36) NOT NULL,
    pr_id VARCHAR(36),
    po_number VARCHAR(191) NOT NULL UNIQUE,
    currency_code VARCHAR(191) NOT NULL DEFAULT 'KHR',
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor BIGINT NOT NULL DEFAULT 0 CHECK (total_minor >= 0),
    base_total_khr BIGINT NOT NULL DEFAULT 0 CHECK (base_total_khr >= 0),
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'APPROVED', 'PARTIAL_RECEIVED', 'RECEIVED', 'CANCELLED')),
    created_by TEXT NOT NULL,
    approved_by TEXT,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS purchase_order_items (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    po_id VARCHAR(36) NOT NULL,
    product_id VARCHAR(36) NOT NULL,
    variant_id VARCHAR(36),
    ordered_qty_milli BIGINT NOT NULL CHECK (ordered_qty_milli > 0),
    received_qty_milli BIGINT NOT NULL DEFAULT 0 CHECK (received_qty_milli >= 0),
    unit_cost_minor BIGINT NOT NULL CHECK (unit_cost_minor >= 0),
    unit_cost_khr BIGINT NOT NULL CHECK (unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS goods_receipts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    po_id VARCHAR(36) NOT NULL,
    vendor_id VARCHAR(36) NOT NULL,
    grn_number VARCHAR(191) NOT NULL UNIQUE,
    received_by TEXT NOT NULL,
    journal_entry_id VARCHAR(36),
    received_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS goods_receipt_items (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    grn_id VARCHAR(36) NOT NULL,
    po_item_id VARCHAR(36) NOT NULL,
    product_id VARCHAR(36) NOT NULL,
    variant_id VARCHAR(36),
    received_qty_milli BIGINT NOT NULL CHECK (received_qty_milli > 0),
    unit_cost_khr BIGINT NOT NULL CHECK (unit_cost_khr >= 0)
);

-- FIFO Cost Lots: ordered by received_at ASC, id ASC when deducting stock.
CREATE TABLE IF NOT EXISTS stock_cost_lots (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    product_id VARCHAR(36) NOT NULL,
    variant_id VARCHAR(36),
    source_type VARCHAR(191) NOT NULL CHECK (source_type IN ('GRN', 'OPENING', 'RETURN', 'ADJUST_IN', 'TRANSFER_IN')),
    source_item_id VARCHAR(36),
    grn_item_id VARCHAR(36),
    qty_received_milli BIGINT NOT NULL CHECK (qty_received_milli > 0),
    qty_remaining_milli BIGINT NOT NULL CHECK (qty_remaining_milli >= 0 AND qty_remaining_milli <= qty_received_milli),
    unit_cost_khr BIGINT NOT NULL CHECK (unit_cost_khr >= 0),
    received_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

-- Links each outbound stock_ledger movement to exact FIFO lot(s) consumed.
CREATE TABLE IF NOT EXISTS stock_lot_allocations (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    stock_ledger_id VARCHAR(36) NOT NULL,
    lot_id VARCHAR(36) NOT NULL,
    qty_milli BIGINT NOT NULL CHECK (qty_milli > 0),
    unit_cost_khr BIGINT NOT NULL CHECK (unit_cost_khr >= 0),
    total_cost_khr BIGINT NOT NULL CHECK (total_cost_khr >= 0),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS vendor_bills (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    vendor_id VARCHAR(36) NOT NULL,
    bill_type VARCHAR(191) NOT NULL DEFAULT 'PO_STOCK' CHECK (bill_type IN ('PO_STOCK', 'SERVICE_NO_GRN')),
    po_id VARCHAR(36),
    goods_receipt_id VARCHAR(36),
    bill_number VARCHAR(191) NOT NULL UNIQUE,
    vendor_invoice_no VARCHAR(191) NOT NULL,
    bill_date VARCHAR(191) NOT NULL,
    due_date VARCHAR(191) NOT NULL,
    currency_code VARCHAR(191) NOT NULL DEFAULT 'KHR',
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor BIGINT NOT NULL CHECK (total_minor > 0),
    base_total_khr BIGINT NOT NULL CHECK (base_total_khr > 0),
    paid_khr BIGINT NOT NULL DEFAULT 0 CHECK (paid_khr >= 0 AND paid_khr <= base_total_khr),
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'APPROVED', 'PARTIAL', 'PAID', 'VOID')),
    journal_entry_id VARCHAR(36),
    created_by TEXT NOT NULL,
    approved_by TEXT,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (po_id IS NULL OR bill_type = 'SERVICE_NO_GRN' OR goods_receipt_id IS NOT NULL),
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS vendor_bill_items (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    bill_id VARCHAR(36) NOT NULL,
    po_item_id VARCHAR(36),
    grn_item_id VARCHAR(36),
    account_id VARCHAR(36) NOT NULL,
    description TEXT NOT NULL,
    qty_milli BIGINT NOT NULL DEFAULT 1000 CHECK (qty_milli > 0),
    unit_price_minor BIGINT NOT NULL CHECK (unit_price_minor >= 0),
    line_total_minor BIGINT NOT NULL CHECK (line_total_minor >= 0),
    line_total_khr BIGINT NOT NULL CHECK (line_total_khr >= 0)
);

CREATE TABLE IF NOT EXISTS vendor_payments (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    vendor_id VARCHAR(36) NOT NULL,
    bank_account_id VARCHAR(36) NOT NULL,
    payment_date VARCHAR(191) NOT NULL,
    currency_code VARCHAR(191) NOT NULL,
    fx_rate_x100 BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr BIGINT NOT NULL CHECK (base_amount_khr > 0),
    reference_no VARCHAR(191),
    journal_entry_id VARCHAR(36),
    paid_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS vendor_payment_allocations (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    vendor_payment_id VARCHAR(36) NOT NULL,
    bill_id VARCHAR(36) NOT NULL,
    allocated_khr BIGINT NOT NULL CHECK (allocated_khr > 0),
    UNIQUE(vendor_payment_id, bill_id)
);


-- ============================================================================
-- 5. ACCOUNTS RECEIVABLE (CUSTOMER DEBT & CREDIT CONTROL)
-- ============================================================================

CREATE TABLE IF NOT EXISTS customer_credit_accounts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    customer_id VARCHAR(36) NOT NULL UNIQUE,
    credit_limit_khr BIGINT NOT NULL DEFAULT 0 CHECK (credit_limit_khr >= 0),
    payment_terms_days INT NOT NULL DEFAULT 30 CHECK (payment_terms_days >= 0),
    is_blocked INT NOT NULL DEFAULT 0 CHECK (is_blocked IN (0, 1)),
    updated_by TEXT,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS ar_invoices (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    customer_id VARCHAR(36) NOT NULL,
    order_id VARCHAR(36) UNIQUE,
    invoice_no VARCHAR(191) NOT NULL UNIQUE,
    invoice_date VARCHAR(191) NOT NULL,
    due_date VARCHAR(191) NOT NULL,
    currency_code VARCHAR(191) NOT NULL DEFAULT 'KHR',
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor BIGINT NOT NULL CHECK (total_minor > 0),
    base_total_khr BIGINT NOT NULL CHECK (base_total_khr > 0),
    collected_khr BIGINT NOT NULL DEFAULT 0 CHECK (collected_khr >= 0 AND collected_khr <= base_total_khr),
    status VARCHAR(191) NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'PARTIAL', 'PAID', 'WRITTEN_OFF', 'VOID')),
    journal_entry_id VARCHAR(36),
    created_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS ar_receipts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    customer_id VARCHAR(36) NOT NULL,
    bank_account_id VARCHAR(36) NOT NULL,
    receipt_date VARCHAR(191) NOT NULL,
    currency_code VARCHAR(191) NOT NULL,
    fx_rate_x100 BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr BIGINT NOT NULL CHECK (base_amount_khr > 0),
    reference_no VARCHAR(191),
    journal_entry_id VARCHAR(36),
    received_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS ar_receipt_allocations (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    receipt_id VARCHAR(36) NOT NULL,
    invoice_id VARCHAR(36) NOT NULL,
    allocated_khr BIGINT NOT NULL CHECK (allocated_khr > 0),
    UNIQUE(receipt_id, invoice_id)
);


-- ============================================================================
-- 6. DYNAMIC PAYROLL, TAX ON SALARY, NSSF & PRIVATE INSURANCE
-- ============================================================================

CREATE TABLE IF NOT EXISTS staff_payroll_profiles (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    staff_id VARCHAR(36) NOT NULL,
    base_currency VARCHAR(191) NOT NULL DEFAULT 'USD',
    base_salary_minor BIGINT NOT NULL CHECK (base_salary_minor >= 0),
    is_resident INT NOT NULL DEFAULT 1 CHECK (is_resident IN (0, 1)),
    dependents_count INT NOT NULL DEFAULT 0 CHECK (dependents_count >= 0),
    nssf_member_no VARCHAR(191),
    tax_tin TEXT,
    bank_name VARCHAR(191),
    bank_account_no VARCHAR(191),
    private_insurance_enrolled INT NOT NULL DEFAULT 0 CHECK (private_insurance_enrolled IN (0, 1)),
    effective_from VARCHAR(191) NOT NULL,
    effective_to VARCHAR(191),
    created_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS tax_bracket_rules (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    rule_group VARCHAR(191) NOT NULL CHECK (rule_group IN ('TOS_RESIDENT', 'TOS_NON_RESIDENT', 'FRINGE_BENEFIT')),
    band_order INT NOT NULL CHECK (band_order > 0),
    min_khr BIGINT NOT NULL CHECK (min_khr >= 0),
    max_khr BIGINT, -- NULL = unbounded top band
    rate_bps BIGINT NOT NULL CHECK (rate_bps >= 0 AND rate_bps <= 10000),
    quick_deduction_khr BIGINT NOT NULL DEFAULT 0 CHECK (quick_deduction_khr >= 0),
    dependent_relief_khr BIGINT NOT NULL DEFAULT 150000 CHECK (dependent_relief_khr >= 0),
    effective_from VARCHAR(191) NOT NULL,
    effective_to VARCHAR(191),
    CHECK (max_khr IS NULL OR max_khr >= min_khr),
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS nssf_insurance_rules (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    scheme_code VARCHAR(191) NOT NULL CHECK (scheme_code IN ('NSSF_RISK', 'NSSF_HEALTH', 'NSSF_PENSION', 'PRIVATE_INSURANCE')),
    scheme_name VARCHAR(191) NOT NULL,
    calc_mode VARCHAR(191) NOT NULL DEFAULT 'PERCENT_CAPPED' CHECK (calc_mode IN ('PERCENT_CAPPED', 'FIXED_KHR')),
    wage_floor_khr BIGINT NOT NULL DEFAULT 0 CHECK (wage_floor_khr >= 0),
    wage_ceiling_khr BIGINT CHECK (wage_ceiling_khr IS NULL OR wage_ceiling_khr >= wage_floor_khr),
    employer_rate_bps BIGINT NOT NULL DEFAULT 0 CHECK (employer_rate_bps >= 0 AND employer_rate_bps <= 10000),
    employee_rate_bps BIGINT NOT NULL DEFAULT 0 CHECK (employee_rate_bps >= 0 AND employee_rate_bps <= 10000),
    fixed_employer_khr BIGINT NOT NULL DEFAULT 0 CHECK (fixed_employer_khr >= 0),
    fixed_employee_khr BIGINT NOT NULL DEFAULT 0 CHECK (fixed_employee_khr >= 0),
    is_tax_deductible INT NOT NULL DEFAULT 0 CHECK (is_tax_deductible IN (0, 1)),
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    effective_from VARCHAR(191) NOT NULL,
    effective_to VARCHAR(191),
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS payroll_component_types (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    comp_code VARCHAR(191) NOT NULL UNIQUE,
    comp_name VARCHAR(191) NOT NULL,
    comp_kind VARCHAR(191) NOT NULL CHECK (comp_kind IN ('EARNING', 'DEDUCTION')),
    is_taxable INT NOT NULL DEFAULT 1 CHECK (is_taxable IN (0, 1)),
    is_nssf_base INT NOT NULL DEFAULT 0 CHECK (is_nssf_base IN (0, 1)),
    account_id VARCHAR(36)
);

CREATE TABLE IF NOT EXISTS payroll_runs (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    org_unit_id VARCHAR(36) NOT NULL,
    period_id VARCHAR(36) NOT NULL,
    run_code VARCHAR(191) NOT NULL UNIQUE, -- e.g. PAY-2026-12-HQ
    pay_date VARCHAR(191) NOT NULL,
    salary_fx_rate_id VARCHAR(36),
    fx_rate_x100 BIGINT NOT NULL CHECK (fx_rate_x100 > 0), -- GDT 15th rate for ToS
    total_gross_khr BIGINT NOT NULL DEFAULT 0 CHECK (total_gross_khr >= 0),
    total_tax_khr BIGINT NOT NULL DEFAULT 0 CHECK (total_tax_khr >= 0),
    total_nssf_emp_khr BIGINT NOT NULL DEFAULT 0 CHECK (total_nssf_emp_khr >= 0),
    total_nssf_co_khr BIGINT NOT NULL DEFAULT 0 CHECK (total_nssf_co_khr >= 0),
    total_insurance_khr BIGINT NOT NULL DEFAULT 0 CHECK (total_insurance_khr >= 0),
    total_net_khr BIGINT NOT NULL DEFAULT 0 CHECK (total_net_khr >= 0),
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'REVIEWED', 'APPROVED', 'PAID', 'CANCELLED')),
    journal_entry_id VARCHAR(36),
    created_by TEXT NOT NULL,
    approved_by TEXT,
    paid_by TEXT,
    approved_at DATETIME NULL,
    paid_at DATETIME NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (approved_by IS NULL OR approved_by != created_by),
    CHECK (paid_by IS NULL OR paid_by != created_by)
);

CREATE TABLE IF NOT EXISTS payroll_run_items (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    payroll_run_id VARCHAR(36) NOT NULL,
    staff_id VARCHAR(36) NOT NULL,
    profile_id VARCHAR(36) NOT NULL,
    base_salary_khr BIGINT NOT NULL CHECK (base_salary_khr >= 0),
    earnings_khr BIGINT NOT NULL DEFAULT 0 CHECK (earnings_khr >= 0),
    gross_pay_khr BIGINT NOT NULL CHECK (gross_pay_khr >= 0),
    taxable_pay_khr BIGINT NOT NULL CHECK (taxable_pay_khr >= 0),
    tax_on_salary_khr BIGINT NOT NULL DEFAULT 0 CHECK (tax_on_salary_khr >= 0),
    nssf_employee_khr BIGINT NOT NULL DEFAULT 0 CHECK (nssf_employee_khr >= 0),
    nssf_employer_khr BIGINT NOT NULL DEFAULT 0 CHECK (nssf_employer_khr >= 0),
    private_ins_emp_khr BIGINT NOT NULL DEFAULT 0 CHECK (private_ins_emp_khr >= 0),
    private_ins_co_khr BIGINT NOT NULL DEFAULT 0 CHECK (private_ins_co_khr >= 0),
    other_deductions_khr BIGINT NOT NULL DEFAULT 0 CHECK (other_deductions_khr >= 0),
    net_pay_khr BIGINT NOT NULL CHECK (net_pay_khr >= 0),
    rule_snapshot_json TEXT NOT NULL, -- Frozen audit JSON of brackets & NSSF rules used
    UNIQUE(payroll_run_id, staff_id)
);

CREATE TABLE IF NOT EXISTS payroll_run_component_lines (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    run_item_id VARCHAR(36) NOT NULL,
    component_type_id VARCHAR(36) NOT NULL,
    amount_khr BIGINT NOT NULL CHECK (amount_khr > 0),
    note TEXT
);


-- ============================================================================
-- 7. BUDGETS, ADMIN EXPENSE BOARD, FINANCE REQUESTS & FIXED ASSETS
-- ============================================================================

CREATE TABLE IF NOT EXISTS budgets (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    period_id VARCHAR(36) NOT NULL,
    cost_center_id VARCHAR(36) NOT NULL,
    account_id VARCHAR(36) NOT NULL,
    cap_khr BIGINT NOT NULL CHECK (cap_khr >= 0),
    enforce_mode VARCHAR(191) NOT NULL DEFAULT 'WARN' CHECK (enforce_mode IN ('WARN', 'HARD_BLOCK')),
    created_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    UNIQUE(period_id, cost_center_id, account_id)
);

CREATE TABLE IF NOT EXISTS approval_rules (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    domain VARCHAR(191) NOT NULL CHECK (domain IN ('EXPENSE_REQUEST', 'PURCHASE_ORDER', 'PAYROLL_RUN', 'CAPITAL_DEPLOY')),
    min_khr BIGINT NOT NULL DEFAULT 0 CHECK (min_khr >= 0),
    max_khr BIGINT, -- NULL = no upper cap
    required_role_id VARCHAR(36) NOT NULL,
    step_order INT NOT NULL CHECK (step_order > 0),
    require_separate_payer INT NOT NULL DEFAULT 1 CHECK (require_separate_payer IN (0, 1)),
    is_active INT NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    CHECK (max_khr IS NULL OR max_khr >= min_khr)
);

CREATE TABLE IF NOT EXISTS expense_requests (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    request_no VARCHAR(191) NOT NULL UNIQUE,
    org_unit_id VARCHAR(36) NOT NULL,
    cost_center_id VARCHAR(36) NOT NULL,
    account_id VARCHAR(36) NOT NULL,
    budget_id VARCHAR(36),
    request_type VARCHAR(191) NOT NULL CHECK (request_type IN ('ADMIN_BOARD', 'PETTY_CASH', 'OPEX_REIMBURSE', 'FINANCE_EXECUTION', 'REPAIR_FIX', 'CAPEX_ASSET')),
    category_dict_id VARCHAR(36),
    title TEXT NOT NULL,
    description TEXT NOT NULL,
    currency_code VARCHAR(191) NOT NULL DEFAULT 'KHR',
    fx_rate_x100 BIGINT NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr BIGINT NOT NULL CHECK (base_amount_khr > 0),
    receipt_url TEXT,
    status VARCHAR(191) NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'SUBMITTED', 'MANAGER_APPROVED', 'FINANCE_APPROVED', 'EXEC_APPROVED', 'PAID', 'REJECTED', 'CANCELLED')),
    requester_user_id VARCHAR(36) NOT NULL,
    manager_approved_by TEXT,
    finance_approved_by TEXT,
    exec_approved_by TEXT,
    paid_from_bank_id VARCHAR(36),
    paid_by TEXT,
    paid_at DATETIME NULL,
    journal_entry_id VARCHAR(36),
    rejection_reason TEXT,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CHECK (manager_approved_by IS NULL OR manager_approved_by != requester_user_id),
    CHECK (finance_approved_by IS NULL OR finance_approved_by != requester_user_id),
    CHECK (exec_approved_by IS NULL OR exec_approved_by != requester_user_id),
    CHECK (paid_by IS NULL OR paid_by != requester_user_id)
);

CREATE TABLE IF NOT EXISTS approval_logs (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    domain VARCHAR(191) NOT NULL,
    record_id VARCHAR(36) NOT NULL,
    step_order INT NOT NULL DEFAULT 1,
    action VARCHAR(191) NOT NULL CHECK (action IN ('SUBMIT', 'APPROVE', 'REJECT', 'PAY', 'LOCK')),
    actor_user_id VARCHAR(36) NOT NULL,
    comment TEXT,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS fixed_assets (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    asset_code VARCHAR(191) NOT NULL UNIQUE,
    asset_name VARCHAR(191) NOT NULL,
    org_unit_id VARCHAR(36) NOT NULL,
    cost_center_id VARCHAR(36) NOT NULL,
    asset_account_id VARCHAR(36) NOT NULL,
    accum_depr_account_id VARCHAR(36) NOT NULL,
    depr_expense_account_id VARCHAR(36) NOT NULL,
    vendor_bill_id VARCHAR(36),
    expense_request_id VARCHAR(36),
    acquisition_date VARCHAR(191) NOT NULL,
    purchase_cost_khr BIGINT NOT NULL CHECK (purchase_cost_khr > 0),
    salvage_value_khr BIGINT NOT NULL DEFAULT 0 CHECK (salvage_value_khr >= 0 AND salvage_value_khr < purchase_cost_khr),
    useful_life_months INT NOT NULL CHECK (useful_life_months > 0),
    accumulated_depr_khr BIGINT NOT NULL DEFAULT 0 CHECK (accumulated_depr_khr >= 0),
    status VARCHAR(191) NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'FULLY_DEPRECIATED', 'DISPOSED')),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS asset_depreciation_runs (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    asset_id VARCHAR(36) NOT NULL,
    period_id VARCHAR(36) NOT NULL,
    depr_amount_khr BIGINT NOT NULL CHECK (depr_amount_khr > 0),
    journal_entry_id VARCHAR(36) NOT NULL,
    created_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    UNIQUE(asset_id, period_id)
);


-- ============================================================================
-- 8. INVESTORS, EQUITY, LOANS & CAPITAL DEPLOYMENT
-- ============================================================================

CREATE TABLE IF NOT EXISTS stakeholders (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    stakeholder_code VARCHAR(191) NOT NULL UNIQUE,
    full_name VARCHAR(191) NOT NULL,
    stakeholder_type VARCHAR(191) NOT NULL CHECK (stakeholder_type IN ('FOUNDER', 'EQUITY_INVESTOR', 'LENDER', 'BANK')),
    phone TEXT,
    email TEXT,
    village_id VARCHAR(36),
    linked_user_id VARCHAR(36),
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS equity_investments (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    stakeholder_id VARCHAR(36) NOT NULL,
    org_unit_id VARCHAR(36) NOT NULL,
    bank_account_id VARCHAR(36) NOT NULL,
    round_name VARCHAR(191) NOT NULL, -- Seed, Series A, Capital Top-Up
    share_class TEXT NOT NULL DEFAULT 'COMMON',
    shares_issued INT NOT NULL DEFAULT 0 CHECK (shares_issued >= 0),
    ownership_bps BIGINT NOT NULL DEFAULT 0 CHECK (ownership_bps >= 0 AND ownership_bps <= 10000),
    currency_code VARCHAR(191) NOT NULL,
    fx_rate_x100 BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    base_amount_khr BIGINT NOT NULL CHECK (base_amount_khr > 0),
    invested_date VARCHAR(191) NOT NULL,
    journal_entry_id VARCHAR(36),
    recorded_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS dividends (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    period_id VARCHAR(36) NOT NULL,
    declared_date VARCHAR(191) NOT NULL,
    total_dividend_khr BIGINT NOT NULL CHECK (total_dividend_khr > 0),
    status VARCHAR(191) NOT NULL DEFAULT 'DECLARED' CHECK (status IN ('DECLARED', 'APPROVED', 'PAID')),
    journal_entry_id VARCHAR(36),
    declared_by TEXT NOT NULL,
    approved_by TEXT,
    CHECK (approved_by IS NULL OR approved_by != declared_by)
);

CREATE TABLE IF NOT EXISTS dividend_payouts (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    dividend_id VARCHAR(36) NOT NULL,
    stakeholder_id VARCHAR(36) NOT NULL,
    bank_account_id VARCHAR(36) NOT NULL,
    currency_code VARCHAR(191) NOT NULL,
    gross_khr BIGINT NOT NULL CHECK (gross_khr > 0),
    wht_khr BIGINT NOT NULL DEFAULT 0 CHECK (wht_khr >= 0),
    net_paid_khr BIGINT NOT NULL CHECK (net_paid_khr > 0),
    journal_entry_id VARCHAR(36),
    paid_at TEXT
);

CREATE TABLE IF NOT EXISTS financing_loans (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    loan_code VARCHAR(191) NOT NULL UNIQUE,
    stakeholder_id VARCHAR(36) NOT NULL,
    org_unit_id VARCHAR(36) NOT NULL,
    bank_account_id VARCHAR(36) NOT NULL,
    liability_account_id VARCHAR(36) NOT NULL,
    currency_code VARCHAR(191) NOT NULL,
    fx_rate_x100 BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    principal_minor BIGINT NOT NULL CHECK (principal_minor > 0),
    principal_khr BIGINT NOT NULL CHECK (principal_khr > 0),
    outstanding_principal_khr BIGINT NOT NULL CHECK (outstanding_principal_khr >= 0),
    annual_interest_bps BIGINT NOT NULL DEFAULT 0 CHECK (annual_interest_bps >= 0),
    disbursed_date VARCHAR(191) NOT NULL,
    maturity_date VARCHAR(191) NOT NULL,
    status VARCHAR(191) NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'PAID_OFF', 'DEFAULTED')),
    journal_entry_id VARCHAR(36)
);

CREATE TABLE IF NOT EXISTS loan_schedules (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    loan_id VARCHAR(36) NOT NULL,
    installment_no INT NOT NULL CHECK (installment_no > 0),
    due_date VARCHAR(191) NOT NULL,
    principal_due_khr BIGINT NOT NULL CHECK (principal_due_khr >= 0),
    interest_due_khr BIGINT NOT NULL CHECK (interest_due_khr >= 0),
    status VARCHAR(191) NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING', 'PARTIAL', 'PAID')),
    UNIQUE(loan_id, installment_no)
);

CREATE TABLE IF NOT EXISTS loan_payments (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    loan_id VARCHAR(36) NOT NULL,
    schedule_id VARCHAR(36),
    bank_account_id VARCHAR(36) NOT NULL,
    payment_date VARCHAR(191) NOT NULL,
    currency_code VARCHAR(191) NOT NULL,
    fx_rate_x100 BIGINT NOT NULL CHECK (fx_rate_x100 > 0),
    principal_paid_khr BIGINT NOT NULL CHECK (principal_paid_khr >= 0),
    interest_paid_khr BIGINT NOT NULL CHECK (interest_paid_khr >= 0),
    wht_khr BIGINT NOT NULL DEFAULT 0 CHECK (wht_khr >= 0),
    journal_entry_id VARCHAR(36),
    paid_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS capital_deployments (
    id VARCHAR(36) PRIMARY KEY DEFAULT ((UUID())),
    project_code VARCHAR(191) NOT NULL UNIQUE,
    project_name VARCHAR(191) NOT NULL,
    org_unit_id VARCHAR(36) NOT NULL,
    cost_center_id VARCHAR(36) NOT NULL,
    allocated_khr BIGINT NOT NULL CHECK (allocated_khr > 0),
    start_date VARCHAR(191) NOT NULL,
    target_roi_bps BIGINT NOT NULL DEFAULT 0,
    status VARCHAR(191) NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('PLANNED', 'ACTIVE', 'COMPLETED', 'CANCELLED')),
    created_by TEXT NOT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);


-- ============================================================================
-- 9. INDEXES
-- ============================================================================

CREATE INDEX IF NOT EXISTS idx_fx_lookup ON exchange_rates(from_currency, to_currency, rate_type, effective_date DESC);
CREATE INDEX IF NOT EXISTS idx_je_period_status ON journal_entries(period_id, status, entry_date);
CREATE INDEX IF NOT EXISTS idx_je_source ON journal_entries(source_type, source_id);
CREATE INDEX IF NOT EXISTS idx_jl_account ON journal_lines(account_id, cost_center_id);
CREATE INDEX IF NOT EXISTS idx_lots_fifo ON stock_cost_lots(org_unit_id, product_id, variant_id, qty_remaining_milli, received_at, id);
CREATE INDEX IF NOT EXISTS idx_lot_alloc_ledger ON stock_lot_allocations(stock_ledger_id);
CREATE INDEX IF NOT EXISTS idx_vendor_bills_aging ON vendor_bills(vendor_id, status, due_date);
CREATE INDEX IF NOT EXISTS idx_ar_invoices_aging ON ar_invoices(customer_id, status, due_date);
CREATE INDEX IF NOT EXISTS idx_expense_req_status ON expense_requests(org_unit_id, status, request_type);
CREATE INDEX IF NOT EXISTS idx_payroll_profile_eff ON staff_payroll_profiles(staff_id, effective_from, effective_to);


-- ============================================================================
-- 10. FINANCIAL INTEGRITY, IMMUTABILITY & SEGREGATION-OF-DUTIES TRIGGERS
-- ============================================================================

-- Integrity triggers live in sqlite3.sql (the canonical dialect):
-- the mysql driver splits scripts naively on semicolons so a BEGIN..END
-- trigger body cannot travel in this file, and the postgres driver is
-- still a stub. The same rules are enforced in C before/inside the
-- transaction (see wiki/finance.md section 3): balance, locked period and
-- Segregation-of-Duties checks run in the request handlers.
-- ============================================================================
-- 11. REPORTING VIEWS
-- ============================================================================

-- Operational Stock & Income Rollup: Day / Week / Month / Year (Buy-In, Sell-Out, COGS, Shrinkage)
CREATE VIEW IF NOT EXISTS v_finance_stock_flow_daily AS
SELECT
    DATE_FORMAT(sl.created_at, '%Y-%m-%d') AS tx_day,
    CONCAT(YEAR(sl.created_at), '-W', LPAD(WEEK(sl.created_at), 2, '0')) AS tx_week,
    DATE_FORMAT(sl.created_at, '%Y-%m') AS tx_month,
    YEAR(sl.created_at) AS tx_year,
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
    CAST(DATEDIFF(CURDATE(), ar.due_date) AS INT) AS days_overdue,
    CASE
        WHEN CURDATE() <= ar.due_date THEN 'CURRENT'
        WHEN DATEDIFF(CURDATE(), ar.due_date) <= 30 THEN '1_30_DAYS'
        WHEN DATEDIFF(CURDATE(), ar.due_date) <= 60 THEN '31_60_DAYS'
        WHEN DATEDIFF(CURDATE(), ar.due_date) <= 90 THEN '61_90_DAYS'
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
    CAST(DATEDIFF(CURDATE(), vb.due_date) AS INT) AS days_overdue,
    CASE
        WHEN CURDATE() <= vb.due_date THEN 'CURRENT'
        WHEN DATEDIFF(CURDATE(), vb.due_date) <= 30 THEN '1_30_DAYS'
        WHEN DATEDIFF(CURDATE(), vb.due_date) <= 60 THEN '31_60_DAYS'
        WHEN DATEDIFF(CURDATE(), vb.due_date) <= 90 THEN '61_90_DAYS'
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


-- ============================================================================
-- 12. BASELINE SEEDS (CURRENCIES, COA, DICTIONARIES, RBAC, CAMBODIA PAYROLL)
-- ============================================================================

INSERT IGNORE INTO currencies (code, name, symbol, minor_unit_scale, is_base, is_active) VALUES
    ('KHR', 'Cambodian Riel', '៛', 1, 1, 1),
    ('USD', 'US Dollar', '$', 100, 0, 1);

INSERT IGNORE INTO dictionaries (id, category, code, label, sort_order) VALUES
    ('FINANCE_STAFF', 'STAFF_TYPE', 'FINANCE', 'ហិរញ្ញវត្ថុ', 5),
    ('OWNER_STAFF', 'STAFF_TYPE', 'OWNER', 'ម្ចាស់អាជីវកម្ម', 6),
    ('EXP_SNACKS', 'EXPENSE_CATEGORY', 'SNACKS_BEVERAGES', 'អាហារសម្រន់ និងភេសជ្ជៈ', 1),
    ('EXP_PARTY', 'EXPENSE_CATEGORY', 'TEAM_PARTY', 'កម្មវិធីជួបជុំបុគ្គលិក', 2),
    ('EXP_SUPPLIES', 'EXPENSE_CATEGORY', 'OFFICE_SUPPLIES', 'សម្ភារៈការិយាល័យ', 3),
    ('EXP_REPAIR', 'EXPENSE_CATEGORY', 'REPAIR_MAINT', 'ជួសជុល និងថែទាំ', 4),
    ('EXP_UTILITIES', 'EXPENSE_CATEGORY', 'UTILITIES', 'ទឹក ភ្លើង និងអ៊ីនធឺណិត', 5),
    ('EXP_CAPEX', 'EXPENSE_CATEGORY', 'CAPEX', 'សម្ភារៈទ្រព្យសកម្ម', 6),
    ('DELIVERY_APP', 'PAYMENT_METHOD', 'DELIVERY_APP', 'កម្មវិធីដឹកជញ្ជូន', 5);

INSERT IGNORE INTO roles (id, role_code, role_name, description) VALUES
    ('ROLE_ADMIN', 'ADMIN', 'System Admin', 'Manages users, configs, and master dictionaries'),
    ('ROLE_MANAGER', 'MANAGER', 'Store Manager', 'Approves POS shifts, refunds, and team requests'),
    ('ROLE_FINANCE', 'FINANCE', 'Finance Officer', 'Reconciles banks, pays vendor bills, runs payroll, closes periods'),
    ('ROLE_OWNER', 'OWNER', 'Executive Owner', 'Final approval for high-value CapEx, loans, dividends, and payroll lock');

INSERT IGNORE INTO permissions (id, perm_code, perm_name, module_name) VALUES
    ('PERM_GL_POST', 'FIN_GL_POST', 'Post Journal Entries', 'FINANCE'),
    ('PERM_PERIOD_LOCK', 'FIN_PERIOD_LOCK', 'Lock Fiscal Periods', 'FINANCE'),
    ('PERM_BANK_RECON', 'FIN_BANK_RECON', 'Reconcile Bank Statements', 'FINANCE'),
    ('PERM_BILL_APPROVE', 'FIN_BILL_APPROVE', 'Approve Vendor Bills', 'FINANCE'),
    ('PERM_BILL_PAY', 'FIN_BILL_PAY', 'Release Vendor Payments', 'FINANCE'),
    ('PERM_SHIFT_APPROVE', 'POS_SHIFT_APPROVE', 'Approve Blind Shift Close', 'POS'),
    ('PERM_EXP_MGR', 'EXP_APPROVE_MANAGER', 'Manager Expense Approval', 'FINANCE'),
    ('PERM_EXP_FIN', 'EXP_APPROVE_FINANCE', 'Finance Expense Approval', 'FINANCE'),
    ('PERM_EXP_EXEC', 'EXP_APPROVE_EXEC', 'Executive Expense Approval', 'FINANCE'),
    ('PERM_PAYROLL_RUN', 'PAYROLL_CREATE', 'Create Payroll Runs', 'PAYROLL'),
    ('PERM_PAYROLL_APPROVE', 'PAYROLL_APPROVE', 'Approve and Lock Payroll', 'PAYROLL'),
    ('PERM_INV_EQUITY', 'FIN_INVESTOR_MANAGE', 'Manage Equity and Loans', 'FINANCE');

INSERT IGNORE INTO chart_of_accounts (id, account_code, account_name, account_type, normal_balance, is_postable, is_system) VALUES
    ('COA_1000', '1000', 'Assets', 'ASSET', 'DEBIT', 0, 1),
    ('COA_1010', '1010', 'POS Cash Drawer KHR', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1011', '1011', 'POS Cash Drawer USD', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1020', '1020', 'Petty Cash Fund', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1030', '1030', 'Bank and KHQR Clearing', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1100', '1100', 'Accounts Receivable', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1200', '1200', 'Inventory Stock Asset', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1500', '1500', 'Fixed Assets Cost', 'ASSET', 'DEBIT', 1, 1),
    ('COA_1590', '1590', 'Accumulated Depreciation', 'ASSET', 'CREDIT', 1, 1),
    ('COA_2000', '2000', 'Liabilities', 'LIABILITY', 'CREDIT', 0, 1),
    ('COA_2010', '2010', 'Accounts Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2020', '2020', 'GRN Unbilled Clearing', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2110', '2110', 'Salaries Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2120', '2120', 'Tax on Salary Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2130', '2130', 'NSSF Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2140', '2140', 'Private Insurance Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2200', '2200', 'Loans Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_2300', '2300', 'Dividends Payable', 'LIABILITY', 'CREDIT', 1, 1),
    ('COA_3000', '3000', 'Equity', 'EQUITY', 'CREDIT', 0, 1),
    ('COA_3010', '3010', 'Owner and Investor Paid-In Capital', 'EQUITY', 'CREDIT', 1, 1),
    ('COA_3200', '3200', 'Retained Earnings', 'EQUITY', 'CREDIT', 1, 1),
    ('COA_4000', '4000', 'Revenue', 'REVENUE', 'CREDIT', 0, 1),
    ('COA_4010', '4010', 'POS and E-Shop Sales Revenue', 'REVENUE', 'CREDIT', 1, 1),
    ('COA_4020', '4020', 'Delivery Fee Revenue', 'REVENUE', 'CREDIT', 1, 1),
    ('COA_4900', '4900', 'Realized FX Gain', 'REVENUE', 'CREDIT', 1, 1),
    ('COA_5000', '5000', 'Cost of Goods Sold', 'COGS', 'DEBIT', 0, 1),
    ('COA_5010', '5010', 'Cost of Goods Sold (FIFO)', 'COGS', 'DEBIT', 1, 1),
    ('COA_6000', '6000', 'Operating Expenses', 'EXPENSE', 'DEBIT', 0, 1),
    ('COA_6110', '6110', 'Salaries and Wages Expense', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6120', '6120', 'Employer NSSF Expense', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6130', '6130', 'Employer Insurance Expense', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6210', '6210', 'Staff Snacks, Beverages and Events', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6220', '6220', 'Repairs and Maintenance', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6230', '6230', 'Bank and Card MDR Fees', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6240', '6240', 'Cash Over and Short Variance', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6250', '6250', 'Depreciation Expense', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6510', '6510', 'Inventory Shrinkage and Write-Off', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6610', '6610', 'Loan Interest Expense', 'EXPENSE', 'DEBIT', 1, 1),
    ('COA_6900', '6900', 'Realized FX Loss', 'EXPENSE', 'DEBIT', 1, 1);

-- Resident and Non-Resident Cambodia Tax on Salary Brackets
INSERT IGNORE INTO tax_bracket_rules (id, rule_group, band_order, min_khr, max_khr, rate_bps, quick_deduction_khr, dependent_relief_khr, effective_from) VALUES
    ('TOS_RES_1', 'TOS_RESIDENT', 1, 0, 1500000, 0, 0, 150000, '2023-01-01'),
    ('TOS_RES_2', 'TOS_RESIDENT', 2, 1500001, 2000000, 500, 75000, 150000, '2023-01-01'),
    ('TOS_RES_3', 'TOS_RESIDENT', 3, 2000001, 8500000, 1000, 175000, 150000, '2023-01-01'),
    ('TOS_RES_4', 'TOS_RESIDENT', 4, 8500001, 12500000, 15000, 600000, 150000, '2023-01-01'),
    ('TOS_RES_5', 'TOS_RESIDENT', 5, 12500001, NULL, 2000, 1225000, 150000, '2023-01-01'),
    ('TOS_NONRES_1', 'TOS_NON_RESIDENT', 1, 0, NULL, 2000, 0, 0, '2023-01-01');

-- Cambodia NSSF Rules (Prakas No. 234 effective 2026-11-01: floor 600k, ceiling 1.5M)
INSERT IGNORE INTO nssf_insurance_rules (id, scheme_code, scheme_name, calc_mode, wage_floor_khr, wage_ceiling_khr, employer_rate_bps, employee_rate_bps, is_tax_deductible, effective_from) VALUES
    ('NSSF_RISK_2026', 'NSSF_RISK', 'NSSF Occupational Risk', 'PERCENT_CAPPED', 600000, 1500000, 80, 0, 0, '2026-11-01'),
    ('NSSF_HEALTH_2026', 'NSSF_HEALTH', 'NSSF Health Care', 'PERCENT_CAPPED', 600000, 1500000, 260, 0, 0, '2026-11-01'),
    ('NSSF_PENSION_2026', 'NSSF_PENSION', 'NSSF Pension Scheme', 'PERCENT_CAPPED', 600000, 1500000, 200, 200, 0, '2026-11-01');

INSERT IGNORE INTO payroll_component_types (id, comp_code, comp_name, comp_kind, is_taxable, is_nssf_base, account_id) VALUES
    ('PC_OT', 'OVERTIME', 'Overtime Pay', 'EARNING', 1, 1, 'COA_6110'),
    ('PC_BONUS', 'BONUS', 'Performance Bonus', 'EARNING', 1, 0, 'COA_6110'),
    ('PC_COMM', 'COMMISSION', 'Sales Commission', 'EARNING', 1, 0, 'COA_6110'),
    ('PC_ALLOW', 'ALLOWANCE', 'Meal and Transport Allowance', 'EARNING', 1, 0, 'COA_6110'),
    ('PC_ADV', 'CASH_ADVANCE', 'Salary Advance Recovery', 'DEDUCTION', 0, 0, 'COA_2110');

-- Tiered Approval Matrix (KHR thresholds)
INSERT IGNORE INTO approval_rules (id, domain, min_khr, max_khr, required_role_id, step_order, require_separate_payer) VALUES
    ('AR_EXP_S1', 'EXPENSE_REQUEST', 0, 800000, 'ROLE_MANAGER', 1, 0),
    ('AR_EXP_S2', 'EXPENSE_REQUEST', 0, 8000000, 'ROLE_FINANCE', 2, 1),
    ('AR_EXP_S3', 'EXPENSE_REQUEST', 8000001, NULL, 'ROLE_OWNER', 3, 1),
    ('AR_PAY_S1', 'PAYROLL_RUN', 0, NULL, 'ROLE_OWNER', 1, 1);


-- ============================================================================
-- 13. LEGACY LEDGER RETIREMENT + OPERATIONAL SEEDS
-- ============================================================================

-- financial_ledgers (legacy REAL dollars, see 0003) is replaced by
-- chart_of_accounts + journal_entries + journal_lines above.
DROP TABLE IF EXISTS financial_ledgers;

-- One OPEN fiscal period per month of 2026 - posting (and the locked-period
-- trigger test) needs a period covering the entry_date.
INSERT IGNORE INTO fiscal_periods (id, period_code, start_date, end_date, status) VALUES
    ('FP-2026-01', '2026-01', '2026-01-01', '2026-01-31', 'OPEN'),
    ('FP-2026-02', '2026-02', '2026-02-01', '2026-02-28', 'OPEN'),
    ('FP-2026-03', '2026-03', '2026-03-01', '2026-03-31', 'OPEN'),
    ('FP-2026-04', '2026-04', '2026-04-01', '2026-04-30', 'OPEN'),
    ('FP-2026-05', '2026-05', '2026-05-01', '2026-05-31', 'OPEN'),
    ('FP-2026-06', '2026-06', '2026-06-01', '2026-06-30', 'OPEN'),
    ('FP-2026-07', '2026-07', '2026-07-01', '2026-07-31', 'OPEN'),
    ('FP-2026-08', '2026-08', '2026-08-01', '2026-08-31', 'OPEN'),
    ('FP-2026-09', '2026-09', '2026-09-01', '2026-09-30', 'OPEN'),
    ('FP-2026-10', '2026-10', '2026-10-01', '2026-10-31', 'OPEN'),
    ('FP-2026-11', '2026-11', '2026-11-01', '2026-11-30', 'OPEN'),
    ('FP-2026-12', '2026-12', '2026-12-01', '2026-12-31', 'OPEN');

-- The C backend's fixed POS FX (SALE_/CHECKOUT_FX_USD_X100 = 400000) and
-- the GDT mid-month reference rate.
INSERT IGNORE INTO exchange_rates (id, from_currency, to_currency, rate_type, rate_x100, effective_date, source_note, created_by) VALUES
    ('FX-USD-KHR-POS-2026',   'USD', 'KHR', 'POS_CASHIER', 400000, '2026-01-01', 'POS fixed rate',   'sd-user-1'),
    ('FX-USD-KHR-GDT15-2026', 'USD', 'KHR', 'GDT_15TH',    405000, '2026-01-01', 'GDT mid-month ref', 'sd-user-1');

-- /pos/finance (read_only) shows journal headers: two POSTED entries with
-- balanced lines and one DRAFT the tests can try to post. Entries are
-- inserted as DRAFT - trg_je_prevent_insert_posted rejects a direct
-- non-DRAFT insert - then promoted with UPDATE (the balance/period checks
-- in trg_je_validate_before_post run on that UPDATE).
INSERT IGNORE INTO journal_entries (id, entry_no, org_unit_id, period_id, entry_date,
                                       source_type, source_id, description, status, created_by) VALUES
    ('sd-je-open',  'JE-2026-0001', 'sd-ou-phm', 'FP-2026-01', '2026-01-01',
     'EQUITY_INFLOW', NULL, 'ទុនដំបូងរបស់ហាង', 'DRAFT', 'sd-user-1'),
    ('sd-je-sale',  'JE-2026-0002', 'sd-ou-phm', 'FP-2026-06', '2026-06-15',
     'POS_SALE', NULL, 'លក់តាម POS ពេញថ្ងៃ', 'DRAFT', 'sd-user-1'),
    ('sd-je-draft', 'JE-2026-0003', 'sd-ou-phm', 'FP-2026-12', '2026-12-01',
     'MANUAL_ADJ', NULL, 'សេសសល់សាច់ប្រាក់ (រង់ចាំពិនិត្យ)', 'DRAFT', 'sd-user-1');

INSERT IGNORE INTO journal_lines (id, journal_entry_id, line_no, account_id, entry_type,
                                     currency_code, amount_minor, fx_rate_x100, base_amount_khr, memo) VALUES
    ('sd-jl-open-1', 'sd-je-open', 1, 'COA_1030', 'DEBIT',  'KHR', 50000000, 100, 50000000, NULL),
    ('sd-jl-open-2', 'sd-je-open', 2, 'COA_3010', 'CREDIT', 'KHR', 50000000, 100, 50000000, NULL),
    ('sd-jl-sale-1', 'sd-je-sale', 1, 'COA_1010', 'DEBIT',  'KHR', 1250000,  100, 1250000,  NULL),
    ('sd-jl-sale-2', 'sd-je-sale', 2, 'COA_4010', 'CREDIT', 'KHR', 1250000,  100, 1250000,  NULL),
    ('sd-jl-dr-1',   'sd-je-draft', 1, 'COA_6240', 'DEBIT',  'KHR', 5000,     100, 5000,     NULL),
    ('sd-jl-dr-2',   'sd-je-draft', 2, 'COA_1010', 'CREDIT', 'KHR', 5000,     100, 5000,     NULL);

UPDATE journal_entries
   SET status = 'POSTED', posted_by = 'sd-user-1',
       posted_at = DATE_SUB(UTC_TIMESTAMP(), INTERVAL 150 DAY)
 WHERE id IN ('sd-je-open', 'sd-je-sale');
