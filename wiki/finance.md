Plan dynamic effective-dated rules for tax, payroll, and insurance, plus
dual-currency USD/KHR and multi-rate exchange tracking.

### 1. Dynamic Tax, Payroll, and Insurance Engine
- Never hardcode rates or ceilings. Store all rules in versioned tables with
  `effective_from` and `effective_to` dates.
- Example: Cambodia NSSF raised contributory wage limits in November 2026 to KHR
  600,000 minimum and KHR 1,500,000 ceiling.
- The NSSF pension rate is also scheduled to double in October 2027.
- Payroll must calculate NSSF (0.8% occupational risk, 2.6% health care, 2%
  employer pension, 2% employee pension).
- Add custom company/employee insurance rules for private health or life plans
  on top of statutory NSSF.
- Tax on Salary must support progressive resident brackets (0% to 20%),
  non-resident flat 20%, and KHR 150,000 dependent relief.
- POS sales taxes must support configurable item tax rules: VAT, exempt items,
  and product-specific taxes.

### 2. Dual Currency (USD + KHR) and Exchange Rate Tracking
- Pick one General Ledger (GL) reporting currency (USD or KHR). Keep original
  currency and amount on every transaction line.
- Never store money as floating-point numbers. Use integer cents for USD, whole
  integers for KHR, or `DECIMAL(19,4)`.
- Track dated exchange rates by rate type instead of one global rate.
- Cambodia GDT rules require separate rates: daily rate for invoices,
  15th-of-month rate for salary tax, and month-end rate for declarations.
- Also track a separate `POS_CASHIER` rate for retail change and a
  `BANK_SETTLEMENT` rate for payouts.
- Post rate differences between booking time and cash/bank settlement to a
  Realized FX Gain/Loss account.

### 3. POS Finance Controls to Build From Scratch
- **Dual-Drawer Blind Shift Close:** Cashiers count physical USD, KHR, and
  card/QR totals before viewing expected totals. System logs Over/Short variance.
- **Split Tender Tracking:** Record exact USD and KHR cash received and change
  returned so drawer balances stay accurate.
- **Append-Only Double-Entry Ledger:** Never edit or delete posted financial
  rows. Fix errors only with reversing journal entries.
- **COGS Automation:** Each POS sale reduces stock batches (FIFO or Weighted
  Average) and posts COGS automatically.

### 4. Hardening Your Role System
- Roles alone (`Admin`, `Manager`, `Finance`) are not enough. Enforce
  Segregation of Duties (SoD) and permission boundaries in backend checks.
- **Admin:** Manages users, permissions, and system config. Block Admin from
  deleting ledger records or self-approving expenses.
- **Manager:** Approves shift closes, POS refunds, voids, discounts, and team
  expense requests. Cannot approve own requests.
- **Finance:** Reconciles bank and KHQR payouts, verifies 3-way match before
  vendor payment, runs payroll, and locks closed months.
- Add an **Executive/Owner** approval tier for large CapEx, high-value payouts,
  and final payroll lock.

`0003_pos_eshop` schema has 7 critical finance bugs. Fix these before adding new finance tables.

### Bugs and Vulnerabilities in `0003_pos_eshop`

1. **`REAL` floats for money and stock:** `orders`, `payments`, `cash`, and
`financial_ledgers` use `REAL`. Float math breaks accounting balances. Use
integer `KHR` Riels and integer `USD` cents instead.
2. **`payments` and `v_pos_sales_delivery_report` mix currencies:** `payments` has no `currency_code` or exchange rate. `SUM(amount)` adds raw USD and KHR numbers together.
3. **`financial_ledgers` lacks double-entry integrity:** It has no `journal_entry_id` header, no FK on `account_code`, and no `created_by` user. It also has `deleted_at`, letting users hide posted entries.
4. **Soft-delete triggers destroy audit history:** `trg_soft_del_orders` hides `payments`, `trg_soft_del_staff` hides `cash`, and `trg_soft_del_stock_ledger` hides `stock_ledger`. Never soft-delete financial history.
5. **`cash` cannot handle multi-currency or QR/card:** One `opening_cash` and `closing_cash` column cannot track KHR, USD, KHQR, and Card separately.
6. **`stock_ledger` tracks no cost:** Relying on mutable `products.cost_price` breaks historical COGS when supplier prices change.
7. **`staff.salary` uses one `NUMERIC` column:** It misses contract currency, effective dates, dependents, residency status, and NSSF ID.
8. **Minor seed typo:** `dictionaries` and `customers` spell `'TEIR_1'` instead of `'TIER_1'`.

### Finance Module Architecture (`0010_finance_core`)

**1. Core Ledger, Chart of Accounts, and FX**
- `currencies` and `exchange_rates`: Store dated rates per type (`POS_CASHIER`, `MARKET_MID`, `GDT_15TH`, `GDT_MONTH_END`, `BANK_SETTLEMENT`).
- `chart_of_accounts`, `cost_centers`, and `fiscal_periods`: Define account categories and lock closed months.
- `journal_entries` and `journal_lines`: Group balanced debits and credits using `amount_minor`, `currency_code`, `fx_rate_scaled`, and `base_amount_khr`.
- Add SQLite triggers blocking `UPDATE` or `DELETE` on posted journals and blocking posts to locked periods.

**2. Stock Costing, Purchasing (AP), and Customer Debt (AR)**
- `vendors`, `purchase_requisitions`, `purchase_orders`, `goods_receipts`, `vendor_bills`, and `vendor_payments`: Enforce three-way match before Finance pays.
- `stock_cost_lots` and upgraded `stock_ledger`: Track purchase batches (`unit_cost_khr`, `qty_remaining`) for exact COGS and shrinkage write-offs.
- `customer_credit_accounts`, `ar_invoices`, and `ar_receipts`: Enforce credit limits and generate 30/60/90-day AR Aging reports.

**3. POS Multi-Method Shifts and Bank Reconciliation**
- Replace `cash` with `pos_shifts`, `pos_shift_counts` (per channel: `CASH_KHR`, `CASH_USD`, `KHQR`, `CARD`, `TRANSFER`), and `pos_cash_movements`.
- Upgrade `payments`: Add `shift_id`, `currency_code`, `tendered_minor`, `change_minor`, `change_currency`, `base_amount_khr`, and `settlement_status`.
- `bank_accounts`, `bank_statements`, and `bank_statement_lines`: Reconcile KHQR, card, transfer, and cash deposits against bank statements.

**4. Dynamic Payroll, Tax on Salary, and Insurance**
- `staff_payroll_profiles`: Store contract currency, base salary, dependents, residency status, NSSF ID, bank account, and effective dates.
- `tax_bracket_rules` and `nssf_insurance_rules`: Store effective-dated brackets, wage ceilings, basis-point rates, and private insurance plans.
- `payroll_components`, `payroll_runs`, and `payroll_run_items`: Freeze monthly payslip calculations, post GL entries, and export bank payouts.

**5. Expenses, Admin Spend Board, Approvals, and Fixed Assets**
- `budgets`: Set monthly KHR caps per `cost_center_id` and `account_id`.
- `expense_requests`: Unify Admin snack/event board and Finance execution/repair requests with receipt upload and cost center tags.
- `approval_rules` and `approval_logs`: Enforce role thresholds and Segregation of Duties (requester cannot approve, approver cannot pay).
- `fixed_assets` and `asset_depreciation_runs`: Track CapEx items and post monthly depreciation.

**6. Investors, Equity, Loans, and Reports**
- `stakeholders`, `equity_investments`, `dividends`, `financing_loans`, `loan_schedules`, and `capital_deployments`: Track investor ownership, debt schedules, and project ROI.
- Views for Day/Week/Month/Year Stock and Cash flow, P&L, Balance Sheet, Cash Flow Statement, AR/AP Aging, and Budget Variance.

**7. Production DB Portability (`sqlite3` to Postgres or MySQL)**
- Store all money as 64-bit integers (`INTEGER` in SQLite, `BIGINT` in Postgres/MySQL) and IDs as `TEXT`/`CHAR(36)`.
- Validate balanced journal debits and credits inside C backend transactions as well as DB triggers.

```sql
--- a/migrations/0003_pos_eshop.sql
+++ b/migrations/0003_pos_eshop.sql
@@ staff
CREATE TABLE IF NOT EXISTS staff (
        id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
        user_id TEXT NOT NULL UNIQUE REFERENCES users(id) ON DELETE RESTRICT,
        org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
        staff_code TEXT NOT NULL UNIQUE,
        staff_type_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
        -    salary NUMERIC,
        hire_date TEXT,
        created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
        updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
        deleted_at TEXT DEFAULT NULL
        );

```

```sql
@@ products, product_variants, inventory_stocks, stock_ledger
 CREATE TABLE IF NOT EXISTS products (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     category_id TEXT NOT NULL REFERENCES categories(id) ON DELETE RESTRICT,
     product_type_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
     sku TEXT NOT NULL UNIQUE,
     barcode TEXT,
     name TEXT NOT NULL,
-    base_price REAL NOT NULL DEFAULT 0.0,
-    cost_price REAL NOT NULL DEFAULT 0.0,
-    tax_rate REAL NOT NULL DEFAULT 0.0,
+    base_currency TEXT NOT NULL DEFAULT 'KHR' CHECK (base_currency IN ('KHR', 'USD')),
+    base_price_minor INTEGER NOT NULL DEFAULT 0 CHECK (base_price_minor >= 0),
+    tax_rate_bps INTEGER NOT NULL DEFAULT 0 CHECK (tax_rate_bps >= 0 AND tax_rate_bps <= 10000),
     metadata TEXT DEFAULT NULL, -- JSON
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL
 );
 
 CREATE TABLE IF NOT EXISTS product_variants (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
     sku TEXT NOT NULL UNIQUE,
     variant_name TEXT NOT NULL,
-    price_delta REAL NOT NULL DEFAULT 0.0,
+    price_delta_minor INTEGER NOT NULL DEFAULT 0,
     attributes TEXT DEFAULT NULL, -- JSON: { "size": "L", "flavor": "Chocolate" }
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL
 );
 
 CREATE TABLE IF NOT EXISTS inventory_stocks (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
     product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
     variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
-    quantity REAL NOT NULL DEFAULT 0.0,
-    min_threshold REAL NOT NULL DEFAULT 0.0,
-    max_threshold REAL NOT NULL DEFAULT 0.0,
+    quantity_milli INTEGER NOT NULL DEFAULT 0 CHECK (quantity_milli >= 0), -- 1000 = 1.000 unit
+    min_threshold_milli INTEGER NOT NULL DEFAULT 0 CHECK (min_threshold_milli >= 0),
+    max_threshold_milli INTEGER NOT NULL DEFAULT 0 CHECK (max_threshold_milli >= 0),
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL,
     UNIQUE(org_unit_id, product_id, variant_id)
 );
 
+-- Immutable stock audit history (no deleted_at, no updated_at).
 CREATE TABLE IF NOT EXISTS stock_ledger (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     stock_id TEXT NOT NULL REFERENCES inventory_stocks(id) ON DELETE RESTRICT,
-    reference_type TEXT NOT NULL, -- ORDER, PURCHASE, ADJUST, RETURN
+    reference_type TEXT NOT NULL CHECK (reference_type IN ('ORDER', 'GRN', 'ADJUST_IN', 'ADJUST_OUT', 'RETURN', 'SHRINKAGE', 'TRANSFER_IN', 'TRANSFER_OUT', 'OPENING')),
     reference_id TEXT,
-    quantity_change REAL NOT NULL,
-    balance_after REAL NOT NULL,
+    qty_change_milli INTEGER NOT NULL CHECK (qty_change_milli != 0),
+    balance_after_milli INTEGER NOT NULL CHECK (balance_after_milli >= 0),
+    unit_cost_khr INTEGER NOT NULL DEFAULT 0 CHECK (unit_cost_khr >= 0),
+    total_cost_khr INTEGER NOT NULL DEFAULT 0, -- signed: negative on stock out, positive on stock in
+    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
     note TEXT,
-    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    deleted_at TEXT DEFAULT NULL
+    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
 );
```

```sql
@@ customers
 CREATE TABLE IF NOT EXISTS customers (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
-    customer_type_dict_id TEXT NOT NULL DEFAULT 'TEIR_1' REFERENCES dictionaries(id) ON DELETE RESTRICT,
+    customer_type_dict_id TEXT NOT NULL DEFAULT 'TIER_1' REFERENCES dictionaries(id) ON DELETE RESTRICT,
     loyalty_points INTEGER NOT NULL DEFAULT 0,
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL
 );
```

```sql
@@ section 6: pos_shifts, orders, order_items, deliveries, payments
-CREATE TABLE IF NOT EXISTS cash (
+CREATE TABLE IF NOT EXISTS pos_shifts (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
     staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
+    reviewed_by_staff_id TEXT REFERENCES staff(id) ON DELETE RESTRICT,
+    pos_rate_x100 INTEGER NOT NULL DEFAULT 400000 CHECK (pos_rate_x100 > 0), -- 400000 = 4,000.00 KHR per 1 USD
     opened_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     closed_at TEXT,
-    opening_cash REAL NOT NULL DEFAULT 0.0,
-    closing_cash REAL,
-    expected_cash REAL,
-    status TEXT NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'CLOSED', 'AUDITED')),
+    opening_khr INTEGER NOT NULL DEFAULT 0 CHECK (opening_khr >= 0),
+    opening_usd_cents INTEGER NOT NULL DEFAULT 0 CHECK (opening_usd_cents >= 0),
+    status TEXT NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'SUBMITTED', 'APPROVED', 'LOCKED')),
     notes TEXT,
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    deleted_at TEXT DEFAULT NULL
+    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
+    CHECK (reviewed_by_staff_id IS NULL OR reviewed_by_staff_id != staff_id)
 );
 
 CREATE TABLE IF NOT EXISTS orders (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
-    shift_id TEXT REFERENCES cash(id) ON DELETE RESTRICT,
+    shift_id TEXT REFERENCES pos_shifts(id) ON DELETE RESTRICT,
     customer_id TEXT REFERENCES customers(id) ON DELETE RESTRICT,
     staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
     order_number TEXT NOT NULL UNIQUE,
     order_status_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
-    subtotal REAL NOT NULL DEFAULT 0.0,
-    discount_amount REAL NOT NULL DEFAULT 0.0,
-    tax_amount REAL NOT NULL DEFAULT 0.0,
-    delivery_fee REAL NOT NULL DEFAULT 0.0, -- Included for sales/delivery financial reports
-    total_amount REAL NOT NULL DEFAULT 0.0,
+    currency_code TEXT NOT NULL DEFAULT 'KHR' CHECK (currency_code IN ('KHR', 'USD')),
+    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0), -- 100 for KHR, KHR*100 per USD for USD
+    subtotal_minor INTEGER NOT NULL DEFAULT 0 CHECK (subtotal_minor >= 0),
+    discount_minor INTEGER NOT NULL DEFAULT 0 CHECK (discount_minor >= 0),
+    tax_minor INTEGER NOT NULL DEFAULT 0 CHECK (tax_minor >= 0),
+    delivery_fee_minor INTEGER NOT NULL DEFAULT 0 CHECK (delivery_fee_minor >= 0),
+    total_amount_minor INTEGER NOT NULL DEFAULT 0 CHECK (total_amount_minor >= 0),
+    base_total_khr INTEGER NOT NULL DEFAULT 0 CHECK (base_total_khr >= 0),
+    is_credit_sale INTEGER NOT NULL DEFAULT 0 CHECK (is_credit_sale IN (0, 1)),
     order_metadata TEXT DEFAULT NULL, -- JSON
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL
 );
 
 CREATE TABLE IF NOT EXISTS order_items (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     order_id TEXT NOT NULL REFERENCES orders(id) ON DELETE RESTRICT,
     product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
     variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
-    unit_price REAL NOT NULL DEFAULT 0.0,
-    unit_cost REAL NOT NULL DEFAULT 0.0,
-    quantity REAL NOT NULL DEFAULT 1.0,
-    discount_amount REAL NOT NULL DEFAULT 0.0,
-    tax_amount REAL NOT NULL DEFAULT 0.0,
-    total_line REAL NOT NULL DEFAULT 0.0,
+    unit_price_minor INTEGER NOT NULL DEFAULT 0 CHECK (unit_price_minor >= 0),
+    qty_milli INTEGER NOT NULL DEFAULT 1000 CHECK (qty_milli > 0),
+    discount_minor INTEGER NOT NULL DEFAULT 0 CHECK (discount_minor >= 0),
+    tax_minor INTEGER NOT NULL DEFAULT 0 CHECK (tax_minor >= 0),
+    total_line_minor INTEGER NOT NULL DEFAULT 0 CHECK (total_line_minor >= 0),
+    cogs_khr INTEGER NOT NULL DEFAULT 0 CHECK (cogs_khr >= 0), -- Populated from FIFO stock_lot_allocations
     item_metadata TEXT DEFAULT NULL, -- JSON
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL
 );
 
 CREATE TABLE IF NOT EXISTS deliveries (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     order_id TEXT NOT NULL UNIQUE REFERENCES orders(id) ON DELETE RESTRICT,
     driver_staff_id TEXT REFERENCES staff(id) ON DELETE RESTRICT,
     delivery_status TEXT NOT NULL DEFAULT 'pending' CHECK (delivery_status IN ('pending', 'in_transit', 'delivered', 'cancelled')),
     recipient_name TEXT NOT NULL,
     recipient_phone TEXT NOT NULL,
     delivery_address TEXT NOT NULL,
-    delivery_cost REAL NOT NULL DEFAULT 0.0,
+    delivery_cost_khr INTEGER NOT NULL DEFAULT 0 CHECK (delivery_cost_khr >= 0),
     dispatched_at TEXT,
     delivered_at TEXT,
     delivery_metadata TEXT DEFAULT NULL, -- JSON
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
     deleted_at TEXT DEFAULT NULL
 );
 
+-- Immutable cash/QR/card tender records (no deleted_at).
 CREATE TABLE IF NOT EXISTS payments (
     id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
     order_id TEXT NOT NULL REFERENCES orders(id) ON DELETE RESTRICT,
+    shift_id TEXT REFERENCES pos_shifts(id) ON DELETE RESTRICT,
+    received_by_staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
     payment_method_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
-    amount REAL NOT NULL DEFAULT 0.0,
+    payment_type TEXT NOT NULL DEFAULT 'PAYMENT' CHECK (payment_type IN ('PAYMENT', 'REFUND')),
+    currency_code TEXT NOT NULL DEFAULT 'KHR' CHECK (currency_code IN ('KHR', 'USD')),
+    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
+    tendered_minor INTEGER NOT NULL DEFAULT 0 CHECK (tendered_minor >= 0),
+    change_minor INTEGER NOT NULL DEFAULT 0 CHECK (change_minor >= 0),
+    change_currency TEXT NOT NULL DEFAULT 'KHR' CHECK (change_currency IN ('KHR', 'USD')),
+    applied_minor INTEGER NOT NULL DEFAULT 0 CHECK (applied_minor >= 0),
+    base_amount_khr INTEGER NOT NULL DEFAULT 0 CHECK (base_amount_khr >= 0),
     payment_status TEXT NOT NULL DEFAULT 'COMPLETED' CHECK (payment_status IN ('PENDING', 'COMPLETED', 'FAILED', 'REFUNDED')),
+    settlement_status TEXT NOT NULL DEFAULT 'UNRECONCILED' CHECK (settlement_status IN ('UNRECONCILED', 'MATCHED', 'SETTLED')),
     transaction_ref TEXT,
     raw_payload TEXT DEFAULT NULL, -- JSON
     created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    deleted_at TEXT DEFAULT NULL
+    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
 );
 
-CREATE TABLE IF NOT EXISTS financial_ledgers (
-    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab',abs(random()) % 4 + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
-    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
-    reference_type TEXT NOT NULL, -- ORDER_PAYMENT, EXPENSE, CASH_IN, CASH_OUT
-    reference_id TEXT,
-    account_code TEXT NOT NULL,
-    entry_type TEXT NOT NULL CHECK (entry_type IN ('DEBIT', 'CREDIT')),
-    amount REAL NOT NULL,
-    balance REAL NOT NULL,
-    description TEXT,
-    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
-    deleted_at TEXT DEFAULT NULL
-);
+-- financial_ledgers removed; replaced by chart_of_accounts + journal_entries + journal_lines in 0010_finance_core.sql.
```

```sql
@@ dictionary seed, indexes, triggers, views
-    ('TEIR_1', 'CUSTOMER_TYPE', 'TEIR_1', 'ថ្នាក់ទី ១', 1),
-    ('TEIR_2', 'CUSTOMER_TYPE', 'TEIR_2', 'ថ្នាក់ទី ២', 2),
-    ('TEIR_3', 'CUSTOMER_TYPE', 'TEIR_3', 'ថ្នាក់ទី ៣', 3),
+    ('TIER_1', 'CUSTOMER_TYPE', 'TIER_1', 'ថ្នាក់ទី ១', 1),
+    ('TIER_2', 'CUSTOMER_TYPE', 'TIER_2', 'ថ្នាក់ទី ២', 2),
+    ('TIER_3', 'CUSTOMER_TYPE', 'TIER_3', 'ថ្នាក់ទី ៣', 3),
...
 CREATE INDEX IF NOT EXISTS idx_orders_org_unit ON orders(org_unit_id, deleted_at);
+CREATE INDEX IF NOT EXISTS idx_orders_shift ON orders(shift_id, created_at);
 CREATE INDEX IF NOT EXISTS idx_orders_customer ON orders(customer_id, deleted_at);
 CREATE INDEX IF NOT EXISTS idx_orders_staff ON orders(staff_id, deleted_at);
 CREATE INDEX IF NOT EXISTS idx_order_items_order ON order_items(order_id, deleted_at);
-CREATE INDEX IF NOT EXISTS idx_payments_order ON payments(order_id, deleted_at);
+CREATE INDEX IF NOT EXISTS idx_payments_order ON payments(order_id, payment_status);
+CREATE INDEX IF NOT EXISTS idx_payments_shift ON payments(shift_id, settlement_status);
+CREATE INDEX IF NOT EXISTS idx_stock_ledger_ref ON stock_ledger(stock_id, reference_type, created_at);
...
--- ORDER SOFT DELETE -> CASCADE TO ORDER_ITEMS, DELIVERIES, PAYMENTS
-CREATE TRIGGER IF NOT EXISTS trg_soft_del_orders ...
--- ORDER RESTORE -> CASCADE RESTORE
-CREATE TRIGGER IF NOT EXISTS trg_restore_orders ...
--- STAFF SOFT DELETE -> CASCADE TO CASH
-CREATE TRIGGER IF NOT EXISTS trg_soft_del_staff ...
--- STAFF RESTORE -> CASCADE RESTORE
-CREATE TRIGGER IF NOT EXISTS trg_restore_staff ...
--- INVENTORY STOCK SOFT DELETE -> CASCADE TO STOCK_LEDGER
-CREATE TRIGGER IF NOT EXISTS trg_soft_del_stock_ledger ...
--- INVENTORY STOCK RESTORE -> CASCADE RESTORE
-CREATE TRIGGER IF NOT EXISTS trg_restore_stock_ledger ...
+-- Soft-delete cascades on orders/payments, staff/pos_shifts, and stock_ledger removed to protect audit history.
```

```sql
@@ v_pos_sales_delivery_report
 CREATE VIEW IF NOT EXISTS v_pos_sales_delivery_report AS
 SELECT
     o.id AS order_id,
     o.order_number,
     o.created_at AS order_date,
     ou.ou_name AS branch_name,
     cu.name AS customer_name,
     su.name AS cashier_name,
-    o.subtotal,
-    o.discount_amount,
-    o.tax_amount,
-    o.delivery_fee,
-    o.total_amount,
+    o.currency_code,
+    o.subtotal_minor,
+    o.discount_minor,
+    o.tax_minor,
+    o.delivery_fee_minor,
+    o.total_amount_minor,
+    o.base_total_khr,
     d.delivery_status,
-    d.delivery_cost AS driver_payout_cost,
-    (o.delivery_fee - IFNULL(d.delivery_cost, 0.0)) AS delivery_net_margin,
-    IFNULL(p.paid, 0.0) AS total_paid
+    d.delivery_cost_khr AS driver_payout_cost_khr,
+    IFNULL(p.paid_khr, 0) AS total_paid_khr
 FROM orders o
 JOIN org_units ou ON o.org_unit_id = ou.id
 JOIN staff st ON o.staff_id = st.id
 JOIN users su ON su.id = st.user_id
 LEFT JOIN (SELECT customer_id, MIN(name) AS name FROM users
            WHERE customer_id IS NOT NULL AND deleted_at IS NULL
            GROUP BY customer_id) cu ON cu.customer_id = o.customer_id
 LEFT JOIN deliveries d ON o.id = d.order_id AND d.deleted_at IS NULL
-LEFT JOIN (SELECT order_id, SUM(amount) AS paid FROM payments
-           WHERE payment_status = 'COMPLETED' AND deleted_at IS NULL
+LEFT JOIN (SELECT order_id,
+                  SUM(CASE WHEN payment_type = 'PAYMENT' THEN base_amount_khr ELSE -base_amount_khr END) AS paid_khr
+           FROM payments
+           WHERE payment_status = 'COMPLETED'
            GROUP BY order_id) p ON p.order_id = o.id
 WHERE o.deleted_at IS NULL;
```

```sql
-- ============================================================================
-- SQLITE3 ENTERPRISE FINANCE MODULE (migration 0010_finance_core)
-- Depends on: 0003_pos_eshop (patched for integer money/stock + pos_shifts)
-- Base reporting currency: KHR (whole integer Riels).
-- Foreign currency USD: integer cents (100 = $1.00).
-- Exchange rate scaling: fx_rate_x100 = KHR * 100 per 1 major unit (KHR = 100).
-- Conversion helper: base_khr = (usd_cents * fx_rate_x100 + 5000) / 10000.
-- ============================================================================


-- ============================================================================
-- 1. CURRENCIES, EXCHANGE RATES, COA, COST CENTERS & FISCAL PERIODS
-- ============================================================================

CREATE TABLE IF NOT EXISTS currencies (
    code TEXT PRIMARY KEY CHECK (code IN ('KHR', 'USD')),
    name TEXT NOT NULL,
    symbol TEXT NOT NULL,
    minor_unit_scale INTEGER NOT NULL CHECK (minor_unit_scale IN (1, 100)),
    is_base INTEGER NOT NULL DEFAULT 0 CHECK (is_base IN (0, 1)),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1))
);

CREATE TABLE IF NOT EXISTS exchange_rates (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    from_currency TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    to_currency TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    rate_type TEXT NOT NULL CHECK (rate_type IN ('POS_CASHIER', 'MARKET_MID', 'GDT_DAILY', 'GDT_15TH', 'GDT_MONTH_END', 'BANK_SETTLEMENT')),
    rate_x100 INTEGER NOT NULL CHECK (rate_x100 > 0), -- 405000 = 4,050.00 KHR per 1 USD
    effective_date TEXT NOT NULL, -- YYYY-MM-DD
    source_note TEXT,
    created_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (from_currency != to_currency),
    UNIQUE(from_currency, to_currency, rate_type, effective_date)
);

CREATE TABLE IF NOT EXISTS chart_of_accounts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    parent_id TEXT REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    account_code TEXT NOT NULL UNIQUE,
    account_name TEXT NOT NULL,
    account_type TEXT NOT NULL CHECK (account_type IN ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'COGS', 'EXPENSE')),
    normal_balance TEXT NOT NULL CHECK (normal_balance IN ('DEBIT', 'CREDIT')),
    is_postable INTEGER NOT NULL DEFAULT 1 CHECK (is_postable IN (0, 1)),
    is_system INTEGER NOT NULL DEFAULT 0 CHECK (is_system IN (0, 1)),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS cost_centers (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    cc_code TEXT NOT NULL UNIQUE,
    cc_name TEXT NOT NULL,
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS fiscal_periods (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    period_code TEXT NOT NULL UNIQUE, -- YYYY-MM
    start_date TEXT NOT NULL,
    end_date TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'CLOSING', 'LOCKED')),
    locked_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    locked_at TEXT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (start_date <= end_date)
);


-- ============================================================================
-- 2. APPEND-ONLY DOUBLE-ENTRY GENERAL LEDGER
-- ============================================================================

CREATE TABLE IF NOT EXISTS journal_entries (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    entry_no TEXT NOT NULL UNIQUE,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    period_id TEXT NOT NULL REFERENCES fiscal_periods(id) ON DELETE RESTRICT,
    entry_date TEXT NOT NULL, -- YYYY-MM-DD
    source_type TEXT NOT NULL CHECK (source_type IN (
        'POS_SALE', 'POS_REFUND', 'POS_SHIFT_CLOSE', 'BANK_RECON',
        'VENDOR_BILL', 'VENDOR_PAYMENT', 'AR_INVOICE', 'AR_RECEIPT',
        'INVENTORY_ADJUST', 'STOCK_SHRINKAGE', 'PAYROLL_RUN', 'EXPENSE_PAYOUT',
        'ASSET_DEPRECIATION', 'EQUITY_INFLOW', 'DIVIDEND', 'LOAN_TX', 'MANUAL_ADJ', 'REVERSAL'
    )),
    source_id TEXT,
    description TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'POSTED', 'REVERSED')),
    reverses_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    reversed_by_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    posted_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    posted_at TEXT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS journal_lines (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    journal_entry_id TEXT NOT NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    line_no INTEGER NOT NULL CHECK (line_no > 0),
    account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    cost_center_id TEXT REFERENCES cost_centers(id) ON DELETE RESTRICT,
    entry_type TEXT NOT NULL CHECK (entry_type IN ('DEBIT', 'CREDIT')),
    currency_code TEXT NOT NULL DEFAULT 'KHR' REFERENCES currencies(code) ON DELETE RESTRICT,
    amount_minor INTEGER NOT NULL CHECK (amount_minor > 0),
    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    base_amount_khr INTEGER NOT NULL CHECK (base_amount_khr > 0),
    memo TEXT,
    UNIQUE(journal_entry_id, line_no)
);


-- ============================================================================
-- 3. POS SHIFT BLIND COUNTS, CASH MOVEMENTS & BANK RECONCILIATION
-- ============================================================================

CREATE TABLE IF NOT EXISTS pos_shift_counts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    shift_id TEXT NOT NULL REFERENCES pos_shifts(id) ON DELETE RESTRICT,
    payment_method_dict_id TEXT NOT NULL REFERENCES dictionaries(id) ON DELETE RESTRICT,
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    counted_minor INTEGER NOT NULL CHECK (counted_minor >= 0),
    expected_minor INTEGER NOT NULL DEFAULT 0 CHECK (expected_minor >= 0),
    variance_minor INTEGER NOT NULL DEFAULT 0, -- counted_minor - expected_minor
    variance_khr INTEGER NOT NULL DEFAULT 0,
    counted_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    UNIQUE(shift_id, payment_method_dict_id, currency_code)
);

CREATE TABLE IF NOT EXISTS pos_cash_movements (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    shift_id TEXT NOT NULL REFERENCES pos_shifts(id) ON DELETE RESTRICT,
    movement_type TEXT NOT NULL CHECK (movement_type IN ('FLOAT_IN', 'SAFE_DROP', 'PETTY_PAYOUT')),
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    amount_minor INTEGER NOT NULL CHECK (amount_minor > 0),
    base_amount_khr INTEGER NOT NULL CHECK (base_amount_khr > 0),
    reason TEXT NOT NULL,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS bank_accounts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    bank_name TEXT NOT NULL, -- Cash Safe, ABA Bank, Wing, ACLEDA
    account_number TEXT NOT NULL,
    account_type TEXT NOT NULL CHECK (account_type IN ('CASH_SAFE', 'BANK', 'EWALLET_MERCHANT')),
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    UNIQUE(bank_name, account_number, currency_code)
);

CREATE TABLE IF NOT EXISTS bank_statements (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    statement_date TEXT NOT NULL,
    opening_balance_minor INTEGER NOT NULL,
    closing_balance_minor INTEGER NOT NULL,
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'RECONCILED')),
    imported_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    reconciled_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    reconciled_at TEXT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS bank_statement_lines (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    statement_id TEXT NOT NULL REFERENCES bank_statements(id) ON DELETE RESTRICT,
    tx_date TEXT NOT NULL,
    external_ref TEXT,
    description TEXT NOT NULL,
    amount_minor INTEGER NOT NULL, -- positive credit/deposit, negative debit/fee
    fee_minor INTEGER NOT NULL DEFAULT 0 CHECK (fee_minor >= 0),
    match_status TEXT NOT NULL DEFAULT 'UNMATCHED' CHECK (match_status IN ('UNMATCHED', 'MATCHED', 'FEE_POSTED', 'DISPUTED')),
    matched_payment_id TEXT REFERENCES payments(id) ON DELETE RESTRICT,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);


-- ============================================================================
-- 4. PURCHASING (3-WAY MATCH), FIFO STOCK LOTS & ACCOUNTS PAYABLE
-- ============================================================================

CREATE TABLE IF NOT EXISTS vendors (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    vendor_code TEXT NOT NULL UNIQUE,
    vendor_name TEXT NOT NULL,
    contact_name TEXT,
    phone TEXT,
    email TEXT,
    village_id TEXT REFERENCES villages(id) ON DELETE RESTRICT,
    default_currency TEXT NOT NULL DEFAULT 'KHR' REFERENCES currencies(code) ON DELETE RESTRICT,
    payment_terms_days INTEGER NOT NULL DEFAULT 0 CHECK (payment_terms_days >= 0),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    deleted_at TEXT DEFAULT NULL
);

CREATE TABLE IF NOT EXISTS purchase_requisitions (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    cost_center_id TEXT REFERENCES cost_centers(id) ON DELETE RESTRICT,
    pr_number TEXT NOT NULL UNIQUE,
    requested_by_user_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    approved_by_user_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'SUBMITTED', 'APPROVED', 'REJECTED', 'CONVERTED')),
    reason TEXT NOT NULL,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (approved_by_user_id IS NULL OR approved_by_user_id != requested_by_user_id)
);

CREATE TABLE IF NOT EXISTS purchase_requisition_items (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    pr_id TEXT NOT NULL REFERENCES purchase_requisitions(id) ON DELETE RESTRICT,
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
    qty_milli INTEGER NOT NULL CHECK (qty_milli > 0),
    est_unit_cost_khr INTEGER NOT NULL DEFAULT 0 CHECK (est_unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS purchase_orders (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    vendor_id TEXT NOT NULL REFERENCES vendors(id) ON DELETE RESTRICT,
    pr_id TEXT REFERENCES purchase_requisitions(id) ON DELETE RESTRICT,
    po_number TEXT NOT NULL UNIQUE,
    currency_code TEXT NOT NULL DEFAULT 'KHR' REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor INTEGER NOT NULL DEFAULT 0 CHECK (total_minor >= 0),
    base_total_khr INTEGER NOT NULL DEFAULT 0 CHECK (base_total_khr >= 0),
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'APPROVED', 'PARTIAL_RECEIVED', 'RECEIVED', 'CANCELLED')),
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS purchase_order_items (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    po_id TEXT NOT NULL REFERENCES purchase_orders(id) ON DELETE RESTRICT,
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
    ordered_qty_milli INTEGER NOT NULL CHECK (ordered_qty_milli > 0),
    received_qty_milli INTEGER NOT NULL DEFAULT 0 CHECK (received_qty_milli >= 0),
    unit_cost_minor INTEGER NOT NULL CHECK (unit_cost_minor >= 0),
    unit_cost_khr INTEGER NOT NULL CHECK (unit_cost_khr >= 0)
);

CREATE TABLE IF NOT EXISTS goods_receipts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    po_id TEXT NOT NULL REFERENCES purchase_orders(id) ON DELETE RESTRICT,
    vendor_id TEXT NOT NULL REFERENCES vendors(id) ON DELETE RESTRICT,
    grn_number TEXT NOT NULL UNIQUE,
    received_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    received_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS goods_receipt_items (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    grn_id TEXT NOT NULL REFERENCES goods_receipts(id) ON DELETE RESTRICT,
    po_item_id TEXT NOT NULL REFERENCES purchase_order_items(id) ON DELETE RESTRICT,
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
    received_qty_milli INTEGER NOT NULL CHECK (received_qty_milli > 0),
    unit_cost_khr INTEGER NOT NULL CHECK (unit_cost_khr >= 0)
);

-- FIFO Cost Lots: ordered by received_at ASC, id ASC when deducting stock.
CREATE TABLE IF NOT EXISTS stock_cost_lots (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    product_id TEXT NOT NULL REFERENCES products(id) ON DELETE RESTRICT,
    variant_id TEXT REFERENCES product_variants(id) ON DELETE RESTRICT,
    source_type TEXT NOT NULL CHECK (source_type IN ('GRN', 'OPENING', 'RETURN', 'ADJUST_IN', 'TRANSFER_IN')),
    source_item_id TEXT,
    grn_item_id TEXT REFERENCES goods_receipt_items(id) ON DELETE RESTRICT,
    qty_received_milli INTEGER NOT NULL CHECK (qty_received_milli > 0),
    qty_remaining_milli INTEGER NOT NULL CHECK (qty_remaining_milli >= 0 AND qty_remaining_milli <= qty_received_milli),
    unit_cost_khr INTEGER NOT NULL CHECK (unit_cost_khr >= 0),
    received_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

-- Links each outbound stock_ledger movement to exact FIFO lot(s) consumed.
CREATE TABLE IF NOT EXISTS stock_lot_allocations (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    stock_ledger_id TEXT NOT NULL REFERENCES stock_ledger(id) ON DELETE RESTRICT,
    lot_id TEXT NOT NULL REFERENCES stock_cost_lots(id) ON DELETE RESTRICT,
    qty_milli INTEGER NOT NULL CHECK (qty_milli > 0),
    unit_cost_khr INTEGER NOT NULL CHECK (unit_cost_khr >= 0),
    total_cost_khr INTEGER NOT NULL CHECK (total_cost_khr >= 0),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS vendor_bills (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    vendor_id TEXT NOT NULL REFERENCES vendors(id) ON DELETE RESTRICT,
    bill_type TEXT NOT NULL DEFAULT 'PO_STOCK' CHECK (bill_type IN ('PO_STOCK', 'SERVICE_NO_GRN')),
    po_id TEXT REFERENCES purchase_orders(id) ON DELETE RESTRICT,
    goods_receipt_id TEXT REFERENCES goods_receipts(id) ON DELETE RESTRICT,
    bill_number TEXT NOT NULL UNIQUE,
    vendor_invoice_no TEXT NOT NULL,
    bill_date TEXT NOT NULL,
    due_date TEXT NOT NULL,
    currency_code TEXT NOT NULL DEFAULT 'KHR' REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor INTEGER NOT NULL CHECK (total_minor > 0),
    base_total_khr INTEGER NOT NULL CHECK (base_total_khr > 0),
    paid_khr INTEGER NOT NULL DEFAULT 0 CHECK (paid_khr >= 0 AND paid_khr <= base_total_khr),
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'APPROVED', 'PARTIAL', 'PAID', 'VOID')),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (po_id IS NULL OR bill_type = 'SERVICE_NO_GRN' OR goods_receipt_id IS NOT NULL),
    CHECK (approved_by IS NULL OR approved_by != created_by)
);

CREATE TABLE IF NOT EXISTS vendor_bill_items (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    bill_id TEXT NOT NULL REFERENCES vendor_bills(id) ON DELETE RESTRICT,
    po_item_id TEXT REFERENCES purchase_order_items(id) ON DELETE RESTRICT,
    grn_item_id TEXT REFERENCES goods_receipt_items(id) ON DELETE RESTRICT,
    account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    description TEXT NOT NULL,
    qty_milli INTEGER NOT NULL DEFAULT 1000 CHECK (qty_milli > 0),
    unit_price_minor INTEGER NOT NULL CHECK (unit_price_minor >= 0),
    line_total_minor INTEGER NOT NULL CHECK (line_total_minor >= 0),
    line_total_khr INTEGER NOT NULL CHECK (line_total_khr >= 0)
);

CREATE TABLE IF NOT EXISTS vendor_payments (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    vendor_id TEXT NOT NULL REFERENCES vendors(id) ON DELETE RESTRICT,
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    payment_date TEXT NOT NULL,
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor INTEGER NOT NULL CHECK (amount_minor > 0),
    base_amount_khr INTEGER NOT NULL CHECK (base_amount_khr > 0),
    reference_no TEXT,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    paid_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS vendor_payment_allocations (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    vendor_payment_id TEXT NOT NULL REFERENCES vendor_payments(id) ON DELETE RESTRICT,
    bill_id TEXT NOT NULL REFERENCES vendor_bills(id) ON DELETE RESTRICT,
    allocated_khr INTEGER NOT NULL CHECK (allocated_khr > 0),
    UNIQUE(vendor_payment_id, bill_id)
);


-- ============================================================================
-- 5. ACCOUNTS RECEIVABLE (CUSTOMER DEBT & CREDIT CONTROL)
-- ============================================================================

CREATE TABLE IF NOT EXISTS customer_credit_accounts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    customer_id TEXT NOT NULL UNIQUE REFERENCES customers(id) ON DELETE RESTRICT,
    credit_limit_khr INTEGER NOT NULL DEFAULT 0 CHECK (credit_limit_khr >= 0),
    payment_terms_days INTEGER NOT NULL DEFAULT 30 CHECK (payment_terms_days >= 0),
    is_blocked INTEGER NOT NULL DEFAULT 0 CHECK (is_blocked IN (0, 1)),
    updated_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS ar_invoices (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    customer_id TEXT NOT NULL REFERENCES customers(id) ON DELETE RESTRICT,
    order_id TEXT UNIQUE REFERENCES orders(id) ON DELETE RESTRICT,
    invoice_no TEXT NOT NULL UNIQUE,
    invoice_date TEXT NOT NULL,
    due_date TEXT NOT NULL,
    currency_code TEXT NOT NULL DEFAULT 'KHR' REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    total_minor INTEGER NOT NULL CHECK (total_minor > 0),
    base_total_khr INTEGER NOT NULL CHECK (base_total_khr > 0),
    collected_khr INTEGER NOT NULL DEFAULT 0 CHECK (collected_khr >= 0 AND collected_khr <= base_total_khr),
    status TEXT NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'PARTIAL', 'PAID', 'WRITTEN_OFF', 'VOID')),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS ar_receipts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    customer_id TEXT NOT NULL REFERENCES customers(id) ON DELETE RESTRICT,
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    receipt_date TEXT NOT NULL,
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor INTEGER NOT NULL CHECK (amount_minor > 0),
    base_amount_khr INTEGER NOT NULL CHECK (base_amount_khr > 0),
    reference_no TEXT,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    received_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS ar_receipt_allocations (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    receipt_id TEXT NOT NULL REFERENCES ar_receipts(id) ON DELETE RESTRICT,
    invoice_id TEXT NOT NULL REFERENCES ar_invoices(id) ON DELETE RESTRICT,
    allocated_khr INTEGER NOT NULL CHECK (allocated_khr > 0),
    UNIQUE(receipt_id, invoice_id)
);


-- ============================================================================
-- 6. DYNAMIC PAYROLL, TAX ON SALARY, NSSF & PRIVATE INSURANCE
-- ============================================================================

CREATE TABLE IF NOT EXISTS staff_payroll_profiles (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
    base_currency TEXT NOT NULL DEFAULT 'USD' REFERENCES currencies(code) ON DELETE RESTRICT,
    base_salary_minor INTEGER NOT NULL CHECK (base_salary_minor >= 0),
    is_resident INTEGER NOT NULL DEFAULT 1 CHECK (is_resident IN (0, 1)),
    dependents_count INTEGER NOT NULL DEFAULT 0 CHECK (dependents_count >= 0),
    nssf_member_no TEXT,
    tax_tin TEXT,
    bank_name TEXT,
    bank_account_no TEXT,
    private_insurance_enrolled INTEGER NOT NULL DEFAULT 0 CHECK (private_insurance_enrolled IN (0, 1)),
    effective_from TEXT NOT NULL,
    effective_to TEXT,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS tax_bracket_rules (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    rule_group TEXT NOT NULL CHECK (rule_group IN ('TOS_RESIDENT', 'TOS_NON_RESIDENT', 'FRINGE_BENEFIT')),
    band_order INTEGER NOT NULL CHECK (band_order > 0),
    min_khr INTEGER NOT NULL CHECK (min_khr >= 0),
    max_khr INTEGER, -- NULL = unbounded top band
    rate_bps INTEGER NOT NULL CHECK (rate_bps >= 0 AND rate_bps <= 10000),
    quick_deduction_khr INTEGER NOT NULL DEFAULT 0 CHECK (quick_deduction_khr >= 0),
    dependent_relief_khr INTEGER NOT NULL DEFAULT 150000 CHECK (dependent_relief_khr >= 0),
    effective_from TEXT NOT NULL,
    effective_to TEXT,
    CHECK (max_khr IS NULL OR max_khr >= min_khr),
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS nssf_insurance_rules (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    scheme_code TEXT NOT NULL CHECK (scheme_code IN ('NSSF_RISK', 'NSSF_HEALTH', 'NSSF_PENSION', 'PRIVATE_INSURANCE')),
    scheme_name TEXT NOT NULL,
    calc_mode TEXT NOT NULL DEFAULT 'PERCENT_CAPPED' CHECK (calc_mode IN ('PERCENT_CAPPED', 'FIXED_KHR')),
    wage_floor_khr INTEGER NOT NULL DEFAULT 0 CHECK (wage_floor_khr >= 0),
    wage_ceiling_khr INTEGER CHECK (wage_ceiling_khr IS NULL OR wage_ceiling_khr >= wage_floor_khr),
    employer_rate_bps INTEGER NOT NULL DEFAULT 0 CHECK (employer_rate_bps >= 0 AND employer_rate_bps <= 10000),
    employee_rate_bps INTEGER NOT NULL DEFAULT 0 CHECK (employee_rate_bps >= 0 AND employee_rate_bps <= 10000),
    fixed_employer_khr INTEGER NOT NULL DEFAULT 0 CHECK (fixed_employer_khr >= 0),
    fixed_employee_khr INTEGER NOT NULL DEFAULT 0 CHECK (fixed_employee_khr >= 0),
    is_tax_deductible INTEGER NOT NULL DEFAULT 0 CHECK (is_tax_deductible IN (0, 1)),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    effective_from TEXT NOT NULL,
    effective_to TEXT,
    CHECK (effective_to IS NULL OR effective_to >= effective_from)
);

CREATE TABLE IF NOT EXISTS payroll_component_types (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    comp_code TEXT NOT NULL UNIQUE,
    comp_name TEXT NOT NULL,
    comp_kind TEXT NOT NULL CHECK (comp_kind IN ('EARNING', 'DEDUCTION')),
    is_taxable INTEGER NOT NULL DEFAULT 1 CHECK (is_taxable IN (0, 1)),
    is_nssf_base INTEGER NOT NULL DEFAULT 0 CHECK (is_nssf_base IN (0, 1)),
    account_id TEXT REFERENCES chart_of_accounts(id) ON DELETE RESTRICT
);

CREATE TABLE IF NOT EXISTS payroll_runs (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    period_id TEXT NOT NULL REFERENCES fiscal_periods(id) ON DELETE RESTRICT,
    run_code TEXT NOT NULL UNIQUE, -- e.g. PAY-2026-12-HQ
    pay_date TEXT NOT NULL,
    salary_fx_rate_id TEXT REFERENCES exchange_rates(id) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL CHECK (fx_rate_x100 > 0), -- GDT 15th rate for ToS
    total_gross_khr INTEGER NOT NULL DEFAULT 0 CHECK (total_gross_khr >= 0),
    total_tax_khr INTEGER NOT NULL DEFAULT 0 CHECK (total_tax_khr >= 0),
    total_nssf_emp_khr INTEGER NOT NULL DEFAULT 0 CHECK (total_nssf_emp_khr >= 0),
    total_nssf_co_khr INTEGER NOT NULL DEFAULT 0 CHECK (total_nssf_co_khr >= 0),
    total_insurance_khr INTEGER NOT NULL DEFAULT 0 CHECK (total_insurance_khr >= 0),
    total_net_khr INTEGER NOT NULL DEFAULT 0 CHECK (total_net_khr >= 0),
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'REVIEWED', 'APPROVED', 'PAID', 'CANCELLED')),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    paid_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    approved_at TEXT,
    paid_at TEXT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (approved_by IS NULL OR approved_by != created_by),
    CHECK (paid_by IS NULL OR paid_by != created_by)
);

CREATE TABLE IF NOT EXISTS payroll_run_items (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    payroll_run_id TEXT NOT NULL REFERENCES payroll_runs(id) ON DELETE RESTRICT,
    staff_id TEXT NOT NULL REFERENCES staff(id) ON DELETE RESTRICT,
    profile_id TEXT NOT NULL REFERENCES staff_payroll_profiles(id) ON DELETE RESTRICT,
    base_salary_khr INTEGER NOT NULL CHECK (base_salary_khr >= 0),
    earnings_khr INTEGER NOT NULL DEFAULT 0 CHECK (earnings_khr >= 0),
    gross_pay_khr INTEGER NOT NULL CHECK (gross_pay_khr >= 0),
    taxable_pay_khr INTEGER NOT NULL CHECK (taxable_pay_khr >= 0),
    tax_on_salary_khr INTEGER NOT NULL DEFAULT 0 CHECK (tax_on_salary_khr >= 0),
    nssf_employee_khr INTEGER NOT NULL DEFAULT 0 CHECK (nssf_employee_khr >= 0),
    nssf_employer_khr INTEGER NOT NULL DEFAULT 0 CHECK (nssf_employer_khr >= 0),
    private_ins_emp_khr INTEGER NOT NULL DEFAULT 0 CHECK (private_ins_emp_khr >= 0),
    private_ins_co_khr INTEGER NOT NULL DEFAULT 0 CHECK (private_ins_co_khr >= 0),
    other_deductions_khr INTEGER NOT NULL DEFAULT 0 CHECK (other_deductions_khr >= 0),
    net_pay_khr INTEGER NOT NULL CHECK (net_pay_khr >= 0),
    rule_snapshot_json TEXT NOT NULL, -- Frozen audit JSON of brackets & NSSF rules used
    UNIQUE(payroll_run_id, staff_id)
);

CREATE TABLE IF NOT EXISTS payroll_run_component_lines (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    run_item_id TEXT NOT NULL REFERENCES payroll_run_items(id) ON DELETE RESTRICT,
    component_type_id TEXT NOT NULL REFERENCES payroll_component_types(id) ON DELETE RESTRICT,
    amount_khr INTEGER NOT NULL CHECK (amount_khr > 0),
    note TEXT
);


-- ============================================================================
-- 7. BUDGETS, ADMIN EXPENSE BOARD, FINANCE REQUESTS & FIXED ASSETS
-- ============================================================================

CREATE TABLE IF NOT EXISTS budgets (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    period_id TEXT NOT NULL REFERENCES fiscal_periods(id) ON DELETE RESTRICT,
    cost_center_id TEXT NOT NULL REFERENCES cost_centers(id) ON DELETE RESTRICT,
    account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    cap_khr INTEGER NOT NULL CHECK (cap_khr >= 0),
    enforce_mode TEXT NOT NULL DEFAULT 'WARN' CHECK (enforce_mode IN ('WARN', 'HARD_BLOCK')),
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    UNIQUE(period_id, cost_center_id, account_id)
);

CREATE TABLE IF NOT EXISTS approval_rules (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    domain TEXT NOT NULL CHECK (domain IN ('EXPENSE_REQUEST', 'PURCHASE_ORDER', 'PAYROLL_RUN', 'CAPITAL_DEPLOY')),
    min_khr INTEGER NOT NULL DEFAULT 0 CHECK (min_khr >= 0),
    max_khr INTEGER, -- NULL = no upper cap
    required_role_id TEXT NOT NULL REFERENCES roles(id) ON DELETE RESTRICT,
    step_order INTEGER NOT NULL CHECK (step_order > 0),
    require_separate_payer INTEGER NOT NULL DEFAULT 1 CHECK (require_separate_payer IN (0, 1)),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    CHECK (max_khr IS NULL OR max_khr >= min_khr)
);

CREATE TABLE IF NOT EXISTS expense_requests (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    request_no TEXT NOT NULL UNIQUE,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    cost_center_id TEXT NOT NULL REFERENCES cost_centers(id) ON DELETE RESTRICT,
    account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    budget_id TEXT REFERENCES budgets(id) ON DELETE RESTRICT,
    request_type TEXT NOT NULL CHECK (request_type IN ('ADMIN_BOARD', 'PETTY_CASH', 'OPEX_REIMBURSE', 'FINANCE_EXECUTION', 'REPAIR_FIX', 'CAPEX_ASSET')),
    category_dict_id TEXT REFERENCES dictionaries(id) ON DELETE RESTRICT,
    title TEXT NOT NULL,
    description TEXT NOT NULL,
    currency_code TEXT NOT NULL DEFAULT 'KHR' REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL DEFAULT 100 CHECK (fx_rate_x100 > 0),
    amount_minor INTEGER NOT NULL CHECK (amount_minor > 0),
    base_amount_khr INTEGER NOT NULL CHECK (base_amount_khr > 0),
    receipt_url TEXT,
    status TEXT NOT NULL DEFAULT 'DRAFT' CHECK (status IN ('DRAFT', 'SUBMITTED', 'MANAGER_APPROVED', 'FINANCE_APPROVED', 'EXEC_APPROVED', 'PAID', 'REJECTED', 'CANCELLED')),
    requester_user_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    manager_approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    finance_approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    exec_approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    paid_from_bank_id TEXT REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    paid_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    paid_at TEXT,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    rejection_reason TEXT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    CHECK (manager_approved_by IS NULL OR manager_approved_by != requester_user_id),
    CHECK (finance_approved_by IS NULL OR finance_approved_by != requester_user_id),
    CHECK (exec_approved_by IS NULL OR exec_approved_by != requester_user_id),
    CHECK (paid_by IS NULL OR paid_by != requester_user_id)
);

CREATE TABLE IF NOT EXISTS approval_logs (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    domain TEXT NOT NULL,
    record_id TEXT NOT NULL,
    step_order INTEGER NOT NULL DEFAULT 1,
    action TEXT NOT NULL CHECK (action IN ('SUBMIT', 'APPROVE', 'REJECT', 'PAY', 'LOCK')),
    actor_user_id TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    comment TEXT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS fixed_assets (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    asset_code TEXT NOT NULL UNIQUE,
    asset_name TEXT NOT NULL,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    cost_center_id TEXT NOT NULL REFERENCES cost_centers(id) ON DELETE RESTRICT,
    asset_account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    accum_depr_account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    depr_expense_account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    vendor_bill_id TEXT REFERENCES vendor_bills(id) ON DELETE RESTRICT,
    expense_request_id TEXT REFERENCES expense_requests(id) ON DELETE RESTRICT,
    acquisition_date TEXT NOT NULL,
    purchase_cost_khr INTEGER NOT NULL CHECK (purchase_cost_khr > 0),
    salvage_value_khr INTEGER NOT NULL DEFAULT 0 CHECK (salvage_value_khr >= 0 AND salvage_value_khr < purchase_cost_khr),
    useful_life_months INTEGER NOT NULL CHECK (useful_life_months > 0),
    accumulated_depr_khr INTEGER NOT NULL DEFAULT 0 CHECK (accumulated_depr_khr >= 0),
    status TEXT NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'FULLY_DEPRECIATED', 'DISPOSED')),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS asset_depreciation_runs (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    asset_id TEXT NOT NULL REFERENCES fixed_assets(id) ON DELETE RESTRICT,
    period_id TEXT NOT NULL REFERENCES fiscal_periods(id) ON DELETE RESTRICT,
    depr_amount_khr INTEGER NOT NULL CHECK (depr_amount_khr > 0),
    journal_entry_id TEXT NOT NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    UNIQUE(asset_id, period_id)
);


-- ============================================================================
-- 8. INVESTORS, EQUITY, LOANS & CAPITAL DEPLOYMENT
-- ============================================================================

CREATE TABLE IF NOT EXISTS stakeholders (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    stakeholder_code TEXT NOT NULL UNIQUE,
    full_name TEXT NOT NULL,
    stakeholder_type TEXT NOT NULL CHECK (stakeholder_type IN ('FOUNDER', 'EQUITY_INVESTOR', 'LENDER', 'BANK')),
    phone TEXT,
    email TEXT,
    village_id TEXT REFERENCES villages(id) ON DELETE RESTRICT,
    linked_user_id TEXT REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS equity_investments (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    stakeholder_id TEXT NOT NULL REFERENCES stakeholders(id) ON DELETE RESTRICT,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    round_name TEXT NOT NULL, -- Seed, Series A, Capital Top-Up
    share_class TEXT NOT NULL DEFAULT 'COMMON',
    shares_issued INTEGER NOT NULL DEFAULT 0 CHECK (shares_issued >= 0),
    ownership_bps INTEGER NOT NULL DEFAULT 0 CHECK (ownership_bps >= 0 AND ownership_bps <= 10000),
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL CHECK (fx_rate_x100 > 0),
    amount_minor INTEGER NOT NULL CHECK (amount_minor > 0),
    base_amount_khr INTEGER NOT NULL CHECK (base_amount_khr > 0),
    invested_date TEXT NOT NULL,
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    recorded_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS dividends (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    period_id TEXT NOT NULL REFERENCES fiscal_periods(id) ON DELETE RESTRICT,
    declared_date TEXT NOT NULL,
    total_dividend_khr INTEGER NOT NULL CHECK (total_dividend_khr > 0),
    status TEXT NOT NULL DEFAULT 'DECLARED' CHECK (status IN ('DECLARED', 'APPROVED', 'PAID')),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    declared_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    approved_by TEXT REFERENCES users(id) ON DELETE RESTRICT,
    CHECK (approved_by IS NULL OR approved_by != declared_by)
);

CREATE TABLE IF NOT EXISTS dividend_payouts (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    dividend_id TEXT NOT NULL REFERENCES dividends(id) ON DELETE RESTRICT,
    stakeholder_id TEXT NOT NULL REFERENCES stakeholders(id) ON DELETE RESTRICT,
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    gross_khr INTEGER NOT NULL CHECK (gross_khr > 0),
    wht_khr INTEGER NOT NULL DEFAULT 0 CHECK (wht_khr >= 0),
    net_paid_khr INTEGER NOT NULL CHECK (net_paid_khr > 0),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    paid_at TEXT
);

CREATE TABLE IF NOT EXISTS financing_loans (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    loan_code TEXT NOT NULL UNIQUE,
    stakeholder_id TEXT NOT NULL REFERENCES stakeholders(id) ON DELETE RESTRICT,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    liability_account_id TEXT NOT NULL REFERENCES chart_of_accounts(id) ON DELETE RESTRICT,
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL CHECK (fx_rate_x100 > 0),
    principal_minor INTEGER NOT NULL CHECK (principal_minor > 0),
    principal_khr INTEGER NOT NULL CHECK (principal_khr > 0),
    outstanding_principal_khr INTEGER NOT NULL CHECK (outstanding_principal_khr >= 0),
    annual_interest_bps INTEGER NOT NULL DEFAULT 0 CHECK (annual_interest_bps >= 0),
    disbursed_date TEXT NOT NULL,
    maturity_date TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('ACTIVE', 'PAID_OFF', 'DEFAULTED')),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT
);

CREATE TABLE IF NOT EXISTS loan_schedules (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    loan_id TEXT NOT NULL REFERENCES financing_loans(id) ON DELETE RESTRICT,
    installment_no INTEGER NOT NULL CHECK (installment_no > 0),
    due_date TEXT NOT NULL,
    principal_due_khr INTEGER NOT NULL CHECK (principal_due_khr >= 0),
    interest_due_khr INTEGER NOT NULL CHECK (interest_due_khr >= 0),
    status TEXT NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING', 'PARTIAL', 'PAID')),
    UNIQUE(loan_id, installment_no)
);

CREATE TABLE IF NOT EXISTS loan_payments (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    loan_id TEXT NOT NULL REFERENCES financing_loans(id) ON DELETE RESTRICT,
    schedule_id TEXT REFERENCES loan_schedules(id) ON DELETE RESTRICT,
    bank_account_id TEXT NOT NULL REFERENCES bank_accounts(id) ON DELETE RESTRICT,
    payment_date TEXT NOT NULL,
    currency_code TEXT NOT NULL REFERENCES currencies(code) ON DELETE RESTRICT,
    fx_rate_x100 INTEGER NOT NULL CHECK (fx_rate_x100 > 0),
    principal_paid_khr INTEGER NOT NULL CHECK (principal_paid_khr >= 0),
    interest_paid_khr INTEGER NOT NULL CHECK (interest_paid_khr >= 0),
    wht_khr INTEGER NOT NULL DEFAULT 0 CHECK (wht_khr >= 0),
    journal_entry_id TEXT REFERENCES journal_entries(id) ON DELETE RESTRICT,
    paid_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS capital_deployments (
    id TEXT PRIMARY KEY DEFAULT (lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || substr(lower(hex(randomblob(2))),2) || '-' || substr('89ab', (random() & 3) + 1, 1) || substr(lower(hex(randomblob(2))),2) || '-' || lower(hex(randomblob(6)))),
    project_code TEXT NOT NULL UNIQUE,
    project_name TEXT NOT NULL,
    org_unit_id TEXT NOT NULL REFERENCES org_units(id) ON DELETE RESTRICT,
    cost_center_id TEXT NOT NULL REFERENCES cost_centers(id) ON DELETE RESTRICT,
    allocated_khr INTEGER NOT NULL CHECK (allocated_khr > 0),
    start_date TEXT NOT NULL,
    target_roi_bps INTEGER NOT NULL DEFAULT 0,
    status TEXT NOT NULL DEFAULT 'ACTIVE' CHECK (status IN ('PLANNED', 'ACTIVE', 'COMPLETED', 'CANCELLED')),
    created_by TEXT NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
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

CREATE TRIGGER IF NOT EXISTS trg_je_prevent_insert_posted
BEFORE INSERT ON journal_entries
WHEN NEW.status != 'DRAFT'
BEGIN
    SELECT RAISE(ABORT, 'New journal entries must start in DRAFT status');
END;

CREATE TRIGGER IF NOT EXISTS trg_jl_guard_insert
BEFORE INSERT ON journal_lines
WHEN (SELECT status FROM journal_entries WHERE id = NEW.journal_entry_id) != 'DRAFT'
BEGIN
    SELECT RAISE(ABORT, 'Cannot insert lines into a non-DRAFT journal entry');
END;

CREATE TRIGGER IF NOT EXISTS trg_jl_guard_update
BEFORE UPDATE ON journal_lines
WHEN (SELECT status FROM journal_entries WHERE id = OLD.journal_entry_id) != 'DRAFT'
BEGIN
    SELECT RAISE(ABORT, 'Cannot modify lines of a non-DRAFT journal entry');
END;

CREATE TRIGGER IF NOT EXISTS trg_jl_guard_delete
BEFORE DELETE ON journal_lines
WHEN (SELECT status FROM journal_entries WHERE id = OLD.journal_entry_id) != 'DRAFT'
BEGIN
    SELECT RAISE(ABORT, 'Cannot delete lines of a non-DRAFT journal entry');
END;

CREATE TRIGGER IF NOT EXISTS trg_je_validate_before_post
BEFORE UPDATE OF status ON journal_entries
WHEN OLD.status = 'DRAFT' AND NEW.status = 'POSTED'
BEGIN
    SELECT RAISE(ABORT, 'Cannot post into non-OPEN fiscal period')
    WHERE (SELECT status FROM fiscal_periods WHERE id = NEW.period_id) != 'OPEN';

    SELECT RAISE(ABORT, 'posted_by is required to post journal entry')
    WHERE NEW.posted_by IS NULL;

    SELECT RAISE(ABORT, 'Journal entry requires at least 2 lines')
    WHERE (SELECT COUNT(*) FROM journal_lines WHERE journal_entry_id = NEW.id) < 2;

    SELECT RAISE(ABORT, 'Journal entry contains non-postable or inactive account')
    WHERE EXISTS (
        SELECT 1 FROM journal_lines jl
        JOIN chart_of_accounts coa ON coa.id = jl.account_id
        WHERE jl.journal_entry_id = NEW.id
          AND (coa.is_postable != 1 OR coa.is_active != 1)
    );

    SELECT RAISE(ABORT, 'Journal entry debits and credits must balance and exceed zero')
    WHERE COALESCE((
        SELECT SUM(CASE WHEN entry_type = 'DEBIT' THEN base_amount_khr ELSE 0 END)
        FROM journal_lines WHERE journal_entry_id = NEW.id
    ), 0) <= 0
    OR COALESCE((
        SELECT SUM(CASE WHEN entry_type = 'DEBIT' THEN base_amount_khr ELSE 0 END)
        FROM journal_lines WHERE journal_entry_id = NEW.id
    ), 0) != COALESCE((
        SELECT SUM(CASE WHEN entry_type = 'CREDIT' THEN base_amount_khr ELSE 0 END)
        FROM journal_lines WHERE journal_entry_id = NEW.id
    ), 0);
END;

CREATE TRIGGER IF NOT EXISTS trg_je_immutable_posted
BEFORE UPDATE ON journal_entries
WHEN OLD.status != 'DRAFT'
BEGIN
    SELECT CASE
        WHEN OLD.status = 'POSTED'
         AND NEW.status = 'REVERSED'
         AND NEW.reversed_by_entry_id IS NOT NULL
         AND NEW.entry_no = OLD.entry_no
         AND NEW.org_unit_id = OLD.org_unit_id
         AND NEW.period_id = OLD.period_id
         AND NEW.entry_date = OLD.entry_date
         AND NEW.source_type = OLD.source_type
         AND COALESCE(NEW.source_id, '') = COALESCE(OLD.source_id, '')
         AND NEW.created_by = OLD.created_by
         AND COALESCE(NEW.posted_by, '') = COALESCE(OLD.posted_by, '')
         AND COALESCE(NEW.posted_at, '') = COALESCE(OLD.posted_at, '')
        THEN 1
        ELSE RAISE(ABORT, 'Posted journal entries are immutable; post a reversing entry instead')
    END;
END;

CREATE TRIGGER IF NOT EXISTS trg_je_prevent_delete
BEFORE DELETE ON journal_entries
WHEN OLD.status != 'DRAFT'
BEGIN
    SELECT RAISE(ABORT, 'Cannot delete posted or reversed journal entry');
END;

CREATE TRIGGER IF NOT EXISTS trg_fp_lock_guard
BEFORE UPDATE OF status ON fiscal_periods
WHEN NEW.status = 'LOCKED'
BEGIN
    SELECT RAISE(ABORT, 'locked_by is required to lock fiscal period')
    WHERE NEW.locked_by IS NULL;
    SELECT RAISE(ABORT, 'Cannot lock fiscal period with DRAFT journal entries')
    WHERE EXISTS (
        SELECT 1 FROM journal_entries WHERE period_id = NEW.id AND status = 'DRAFT'
    );
END;

CREATE TRIGGER IF NOT EXISTS trg_pos_shifts_sod
BEFORE UPDATE OF status ON pos_shifts
WHEN NEW.status IN ('APPROVED', 'LOCKED')
BEGIN
    SELECT RAISE(ABORT, 'reviewed_by_staff_id is required to approve or lock shift')
    WHERE NEW.reviewed_by_staff_id IS NULL;
    SELECT RAISE(ABORT, 'SoD violation: cashier cannot approve own shift')
    WHERE NEW.reviewed_by_staff_id = NEW.staff_id;
END;

CREATE TRIGGER IF NOT EXISTS trg_payments_immutable_amount
BEFORE UPDATE ON payments
BEGIN
    SELECT RAISE(ABORT, 'Payment amounts and currency cannot be modified; post a REFUND payment')
    WHERE NEW.order_id != OLD.order_id
       OR NEW.payment_type != OLD.payment_type
       OR NEW.currency_code != OLD.currency_code
       OR NEW.applied_minor != OLD.applied_minor
       OR NEW.base_amount_khr != OLD.base_amount_khr;
END;

CREATE TRIGGER IF NOT EXISTS trg_payments_prevent_delete
BEFORE DELETE ON payments
BEGIN
    SELECT RAISE(ABORT, 'Payments cannot be deleted; post a REFUND payment');
END;

CREATE TRIGGER IF NOT EXISTS trg_stock_ledger_immutable_upd
BEFORE UPDATE ON stock_ledger
BEGIN
    SELECT RAISE(ABORT, 'stock_ledger is append-only');
END;

CREATE TRIGGER IF NOT EXISTS trg_stock_ledger_immutable_del
BEFORE DELETE ON stock_ledger
BEGIN
    SELECT RAISE(ABORT, 'stock_ledger rows cannot be deleted');
END;

CREATE TRIGGER IF NOT EXISTS trg_vendor_payment_requires_approved_bill
BEFORE INSERT ON vendor_payment_allocations
WHEN (SELECT status FROM vendor_bills WHERE id = NEW.bill_id) NOT IN ('APPROVED', 'PARTIAL')
  OR (SELECT approved_by FROM vendor_bills WHERE id = NEW.bill_id) IS NULL
BEGIN
    SELECT RAISE(ABORT, 'Cannot allocate payment to an unapproved vendor bill');
END;


-- ============================================================================
-- 11. REPORTING VIEWS
-- ============================================================================

-- Operational Stock & Income Rollup: Day / Week / Month / Year (Buy-In, Sell-Out, COGS, Shrinkage)
CREATE VIEW IF NOT EXISTS v_finance_stock_flow_daily AS
SELECT
    strftime('%Y-%m-%d', sl.created_at) AS tx_day,
    strftime('%Y-W%W', sl.created_at) AS tx_week,
    strftime('%Y-%m', sl.created_at) AS tx_month,
    strftime('%Y', sl.created_at) AS tx_year,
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
    CAST(julianday('now') - julianday(ar.due_date) AS INTEGER) AS days_overdue,
    CASE
        WHEN julianday('now') <= julianday(ar.due_date) THEN 'CURRENT'
        WHEN julianday('now') - julianday(ar.due_date) <= 30 THEN '1_30_DAYS'
        WHEN julianday('now') - julianday(ar.due_date) <= 60 THEN '31_60_DAYS'
        WHEN julianday('now') - julianday(ar.due_date) <= 90 THEN '61_90_DAYS'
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
    CAST(julianday('now') - julianday(vb.due_date) AS INTEGER) AS days_overdue,
    CASE
        WHEN julianday('now') <= julianday(vb.due_date) THEN 'CURRENT'
        WHEN julianday('now') - julianday(vb.due_date) <= 30 THEN '1_30_DAYS'
        WHEN julianday('now') - julianday(vb.due_date) <= 60 THEN '31_60_DAYS'
        WHEN julianday('now') - julianday(vb.due_date) <= 90 THEN '61_90_DAYS'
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

INSERT OR IGNORE INTO currencies (code, name, symbol, minor_unit_scale, is_base, is_active) VALUES
    ('KHR', 'Cambodian Riel', '៛', 1, 1, 1),
    ('USD', 'US Dollar', '$', 100, 0, 1);

INSERT OR IGNORE INTO dictionaries (id, category, code, label, sort_order) VALUES
    ('FINANCE_STAFF', 'STAFF_TYPE', 'FINANCE', 'ហិរញ្ញវត្ថុ', 5),
    ('OWNER_STAFF', 'STAFF_TYPE', 'OWNER', 'ម្ចាស់អាជីវកម្ម', 6),
    ('EXP_SNACKS', 'EXPENSE_CATEGORY', 'SNACKS_BEVERAGES', 'អាហារសម្រន់ និងភេសជ្ជៈ', 1),
    ('EXP_PARTY', 'EXPENSE_CATEGORY', 'TEAM_PARTY', 'កម្មវិធីជួបជុំបុគ្គលិក', 2),
    ('EXP_SUPPLIES', 'EXPENSE_CATEGORY', 'OFFICE_SUPPLIES', 'សម្ភារៈការិយាល័យ', 3),
    ('EXP_REPAIR', 'EXPENSE_CATEGORY', 'REPAIR_MAINT', 'ជួសជុល និងថែទាំ', 4),
    ('EXP_UTILITIES', 'EXPENSE_CATEGORY', 'UTILITIES', 'ទឹក ភ្លើង និងអ៊ីនធឺណិត', 5),
    ('EXP_CAPEX', 'EXPENSE_CATEGORY', 'CAPEX', 'សម្ភារៈទ្រព្យសកម្ម', 6),
    ('DELIVERY_APP', 'PAYMENT_METHOD', 'DELIVERY_APP', 'កម្មវិធីដឹកជញ្ជូន', 5);

INSERT OR IGNORE INTO roles (id, role_code, role_name, description) VALUES
    ('ROLE_ADMIN', 'ADMIN', 'System Admin', 'Manages users, configs, and master dictionaries'),
    ('ROLE_MANAGER', 'MANAGER', 'Store Manager', 'Approves POS shifts, refunds, and team requests'),
    ('ROLE_FINANCE', 'FINANCE', 'Finance Officer', 'Reconciles banks, pays vendor bills, runs payroll, closes periods'),
    ('ROLE_OWNER', 'OWNER', 'Executive Owner', 'Final approval for high-value CapEx, loans, dividends, and payroll lock');

INSERT OR IGNORE INTO permissions (id, perm_code, perm_name, module_name) VALUES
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

INSERT OR IGNORE INTO chart_of_accounts (id, account_code, account_name, account_type, normal_balance, is_postable, is_system) VALUES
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
INSERT OR IGNORE INTO tax_bracket_rules (id, rule_group, band_order, min_khr, max_khr, rate_bps, quick_deduction_khr, dependent_relief_khr, effective_from) VALUES
    ('TOS_RES_1', 'TOS_RESIDENT', 1, 0, 1500000, 0, 0, 150000, '2023-01-01'),
    ('TOS_RES_2', 'TOS_RESIDENT', 2, 1500001, 2000000, 500, 75000, 150000, '2023-01-01'),
    ('TOS_RES_3', 'TOS_RESIDENT', 3, 2000001, 8500000, 1000, 175000, 150000, '2023-01-01'),
    ('TOS_RES_4', 'TOS_RESIDENT', 4, 8500001, 12500000, 15000, 600000, 150000, '2023-01-01'),
    ('TOS_RES_5', 'TOS_RESIDENT', 5, 12500001, NULL, 2000, 1225000, 150000, '2023-01-01'),
    ('TOS_NONRES_1', 'TOS_NON_RESIDENT', 1, 0, NULL, 2000, 0, 0, '2023-01-01');

-- Cambodia NSSF Rules (Prakas No. 234 effective 2026-11-01: floor 600k, ceiling 1.5M)
INSERT OR IGNORE INTO nssf_insurance_rules (id, scheme_code, scheme_name, calc_mode, wage_floor_khr, wage_ceiling_khr, employer_rate_bps, employee_rate_bps, is_tax_deductible, effective_from) VALUES
    ('NSSF_RISK_2026', 'NSSF_RISK', 'NSSF Occupational Risk', 'PERCENT_CAPPED', 600000, 1500000, 80, 0, 0, '2026-11-01'),
    ('NSSF_HEALTH_2026', 'NSSF_HEALTH', 'NSSF Health Care', 'PERCENT_CAPPED', 600000, 1500000, 260, 0, 0, '2026-11-01'),
    ('NSSF_PENSION_2026', 'NSSF_PENSION', 'NSSF Pension Scheme', 'PERCENT_CAPPED', 600000, 1500000, 200, 200, 0, '2026-11-01');

INSERT OR IGNORE INTO payroll_component_types (id, comp_code, comp_name, comp_kind, is_taxable, is_nssf_base, account_id) VALUES
    ('PC_OT', 'OVERTIME', 'Overtime Pay', 'EARNING', 1, 1, 'COA_6110'),
    ('PC_BONUS', 'BONUS', 'Performance Bonus', 'EARNING', 1, 0, 'COA_6110'),
    ('PC_COMM', 'COMMISSION', 'Sales Commission', 'EARNING', 1, 0, 'COA_6110'),
    ('PC_ALLOW', 'ALLOWANCE', 'Meal and Transport Allowance', 'EARNING', 1, 0, 'COA_6110'),
    ('PC_ADV', 'CASH_ADVANCE', 'Salary Advance Recovery', 'DEDUCTION', 0, 0, 'COA_2110');

-- Tiered Approval Matrix (KHR thresholds)
INSERT OR IGNORE INTO approval_rules (id, domain, min_khr, max_khr, required_role_id, step_order, require_separate_payer) VALUES
    ('AR_EXP_S1', 'EXPENSE_REQUEST', 0, 800000, 'ROLE_MANAGER', 1, 0),
    ('AR_EXP_S2', 'EXPENSE_REQUEST', 0, 8000000, 'ROLE_FINANCE', 2, 1),
    ('AR_EXP_S3', 'EXPENSE_REQUEST', 8000001, NULL, 'ROLE_OWNER', 3, 1),
    ('AR_PAY_S1', 'PAYROLL_RUN', 0, NULL, 'ROLE_OWNER', 1, 1);
```

Seeds in 0010_finance_core.sql include November 2026 Cambodia NSSF wage limits (KHR 600,000 floor, KHR 1,500,000 ceiling; 0.8% occupational risk, 2.6% health care, 2% employer pension, 2% employee pension) and progressive resident ToS brackets (0% to 20%, KHR 150,000 dependent relief)

# 3. Required C Code, Wiki, and Test Updates
C Backend (src/pos/*.c, db.c):
Replace double money/qty structs with int64_t minor units and _milli quantities.
Wrap POS checkout, FIFO stock_cost_lots deduction, stock_lot_allocations insert, and journal_entries posting inside one BEGIN IMMEDIATE transaction.
Enforce RBAC permissions (PERM_*) and SoD checks in request handlers before hitting DB triggers.
Wiki (wiki/dev-log.md): Document 0003 integer migration, pos_shifts rename, financial_ledgers removal, and 0010_finance_core architecture.
Tests: Add automated tests verifying FIFO multi-lot split COGS, trg_je_validate_before_post unbalanced abort, locked-period abort, SoD self-approval block, and USD-to-KHR (usd_cents * rate_x100 + 5000) / 10000 rounding.


# 4. Operations expansion: stock flow, finance population, dashboard (decided 2026-12-11)

Build order: (1) stock write funnel -> (2) role/permission cleanup -> (3) CSV import/export -> (4) report date/period params -> (5) F1 finance workspace -> (6) dashboard -> (7) GRN UI (dev env only). Money stays integer minor units with per-row currency; all three dialects edited in lockstep.

## 4.1 Stock lifecycle: one write funnel
- Every quantity change runs one helper: UPDATE inventory_stocks + INSERT stock_ledger + mutate stock_cost_lots (GRN/OPENING/ADJUST_IN create lots; ORDER/SHRINKAGE consume) + journal when money moves - all inside the caller's BEGIN IMMEDIATE transaction.
- /pos/stocks edit becomes an adjustment (delta + reason + actor), never a raw quantity overwrite; the stock_ledger child tab routes through the same helper, so ledger and quantity can never disagree.
- CSV import: upload -> per-row validation with a line-numbered error report (unknown SKU, bad qty, duplicate) -> applied in one transaction per batch; negative/zero rows are rejected, never silently clamped.
- CSV export: /pos/stocks/export.csv (sku, name, qty, min/max, FIFO value) plus a stock movement export with a date range.
- Error numbers: adjustment refuses a negative result unless SD.STOCK.ADJUST + reason SHRINKAGE; qty <= min_threshold inserts a system_alerts row; the reconciliation report compares SUM(stock_ledger.balance_after) with inventory_stocks.quantity_milli per stock row.
- Periodic reports: stock_flow (day|week|month|year), stock_value, low_stock, stock_reconciliation over v_finance_stock_flow_daily; the report registry gains the date/period parameter this requires.

## 4.2 Finance population: process, people, place
| When | Who | Where | What |
|---|---|---|---|
| Every sale | system | POS + shop (done) | journal auto-posts POS_SALE |
| Every receiving | stock clerk | /pos/receive (dev env) | GRN -> lots -> DR Inventory / CR GRN Clearing |
| Every bill | finance | /pos/finance/bills | 3-way match PO/GRN/bill -> DR GRN Clearing / CR AP |
| Payment | finance | same | clears AP to cash/bank; FX gain/loss when the rate differs |
| Daily close | cashier -> manager | /pos/shifts (SoD done) | blind count into pos_shift_counts -> variance -> approve |
| Monthly | finance | /pos/finance/periods | review trial balance -> lock period (trigger enforces) |
| Errors | finance | manual journal | append-only: fix with reversals, never edit posted rows |

- /pos/finance grows from a read-only header list into a workspace: journal lines drill-down, period list + lock button, statements over the existing 0016 views.
- /reports gains trial_balance, income_statement, balance_sheet, ar_aging, ap_aging, budget_vs_actual, payroll_run - each wraps an already-shipped view.
- Phases: F1 workspace shell (no new tables) -> F2 procure-to-pay minimal (vendors, GRN, bills, payments) -> F3 manual journal + reversal + blind shift count -> F4 payroll/AR/budget/bank rec, picked by need.

## 4.3 Roles and permissions
- New role codes SD-FINANCE and SD-OWNER; permission SD.FINANCE moves off sd-role-manager onto SD-FINANCE. SD-OWNER is the executive approval tier from section 4 (CapEx, high-value payouts, final payroll lock).
- Seeder cleanup: one canonical row per role/permission, INSERT OR IGNORE idempotent, no duplicate role_permissions, distribution derived from the same table the gate reads.
- Permission gating stays dynamic: sidebar nav, auth_gate's route table and page handlers read perm_code from role_permissions at runtime - never a hardcoded role code.

## 4.4 Dashboard: one-click management
- Manager queue: the single attention line becomes a list - low stock, out of stock, unapproved shift, pending deliveries, unread alerts, DRAFT journal entries - each row a deep link to the pre-filtered page (/pos/stocks?below_min=1, /pos/shifts?status=SUBMITTED).
- Every KPI carries an href: no KPI without a destination.
- New Finance/Owner workspace (kind 4): cash position KHR + USD, DRAFT count, debits==credits chip, AP/AR due this week, period open/locked, budget burn bar.
- Stock widgets (manager): FIFO stock value, reorder list, shrinkage this period - links into the 4.1 reports.
- Sidebar gains a Finance group (Receive, Bills, Periods, Statements), permission-gated by SD.FINANCE; cashier/driver nav stays untouched.

## 4.5 Test and verification plan (every increment)
- ./build.sh zero warnings; SKIP_BUILD=1 timeout 900 bash test/run.sh all green; node --check js/ListExpandSwitcher.js.
- Stock funnel: adjust via /pos/stocks writes ledger row AND moves quantity together; manual ledger child row moves quantity; reconciliation report returns 0 drift after a mixed day of sales + adjustments.
- CSV: import rejects unknown SKU / bad qty / duplicate with line numbers and applies the clean rows in one txn; export column set pinned; import of a file that fails mid-batch leaves the DB unchanged.
- Roles: seeded role_permissions has no duplicate (role_id, permission_id); manager page gate no longer accepts SD.FINANCE routes; SD-FINANCE signs in and reaches /pos/finance; SD-OWNER reaches the approval queue; cashier/driver nav unchanged.
- Report params: date range filters rows (counts differ for a 1-day vs all-time window); period selector picks day|week|month|year buckets from v_finance_stock_flow_daily.
- F1 workspace: journal lines drill-down shows the posted lines; lock button flips fiscal_periods status and the trigger blocks later posts; statements render non-zero totals from seeded POS_SALE entries.
- Dashboard: every KPI/queue row href resolves 200 for its role and 403 for the others; DRAFT/low-stock counts match direct SQL.
- GRN dev-only: route registered behind a dev flag, absent from the production nav; receiving creates lots that FIFO then consumes (allocation rows prove the chain).
- Dialects: sqlite is the test surface; mysql chain re-validated on mariadbd (/tmp/opencode/myval/s.sock) after each migration edit; postgres stays spec-only.

## 4.6 Report API, workspace UI, and signed CSV provenance (decided 2026-12-13)

### Report-making API (`src/report/report.h`)
- Report_Column (name/title/align/width/min_width/max_width/kind) is now the single column descriptor for report tables and reports; REPORT_(HEADER|FOOTER)_DEFAULT are the shared chrome defaults every report inherits, and the report elements mask (REPORT_ELEMENT_*) selects which chrome pieces a report prints (A4 sheet rendering only - the API itself never knows about pagination).
- No behaviour change: the three dialect renderers and all seeded report definitions keep their output byte-identical.

### Workspace UI (Part II)
- Persistent statement bar (`display/component/statement_bar.h.tt`): the finance workspace keeps a bar with the statement title, the date-range select, and Download - it survives every tab switch (the URL params `from`/`to` re-hydrate the selects; JS keeps them in sync with the table data), and turns into a compact popover below 900px.
- Back/forward arrows precede the page title after the hamburger: they drive history.back/forward and fade to 40% when there is no sibling page in that direction.
- A4 web preview (`js/ReportSheets.js` + `display/report/doc.h.tt`): a report opened with `?format=a4` is paginated into discrete `.sheet` pages client-side - content that would straddle a page break starts on a fresh page, the letterhead/colophon imprint repeats on every sheet, and a print stylesheet drops the app chrome. Falls back to the scroll layout where JS is unavailable.

### CSV maker/checker + provenance (Part III, migration 0019_import_provenance)
- Import is now a two-person operation: POST /pos/stocks/import stages an import_batches row (payload written once, SHA-256 of the CSV + per-row counts frozen, status=pending, maker = the posting user) and redirects to GET /pos/stocks/import?batch=<id> - the validation preview showing the frozen counts and the maker's reject report.
- The checker (any user holding SD.STOCK.ADJUST except the maker - separation of duties, 403 for the maker's own batch) approves or rejects from the preview: apply runs every row in ONE transaction and only flips the batch to applied when the guarded UPDATE (`status='pending' AND checker_id=<them>`) matches; reject records the report and marks rejected. Either way GET /pos/stocks/import/receipt?batch=<id> prints the signed receipt: maker + checker signature blocks, the outcome summary, the payload SHA-256 and the receipt SHA-256.
- Every CSV export (stocks, movements) now appends a row to export_logs (kind, row count, user, time); GET /pos/stocks/provenance is the audit trail listing both batches and exports. Owner role gains SD.STOCK.ADJUST via sd-rp-o3 so the second pair of hands always exists.
- Receipts and the audit page are English-only (no new Khmer literals), so the Khmer scanner stays clean.

### Verification (2026-12-13)
- build zero warnings; suite 1304 PASS / 0 FAIL (http 127, pos 650, shop 187, role 109, crud 184, mysql 41, https 6); smoke 14/14.
- Import smoke: stage -> maker preview (no buttons) -> maker approve 403 SoD -> owner approve 302 -> qty moved + ADJUST ledger row -> receipt (2 hashes, summary) -> re-apply 400 -> second batch reject -> rejected receipt (qty unchanged) -> re-reject 400 -> maker can read receipt -> provenance lists both.
- MySQL chain re-validated on mariadbd (schema history = 19).
















