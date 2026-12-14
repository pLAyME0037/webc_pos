#!/usr/bin/env python3
"""Phase 14 role workspaces: cashier + driver navigation, page gate (403)
and the role-dispatched /dashboard centers. Extended by wiki/finance.md
4.3 with the SD-FINANCE / SD-OWNER roles.

Spawned by test/run.sh after shop_test.py - it signs the other demo staff
in (sd.staff2/3/9/10 get their passwords from migration 0008) - and before
the CRUD contract suite. Every other suite logs in as sd.staff1 (manager,
all grants except SD.FINANCE, which 4.3 moved to the SD-FINANCE role), so
least-privilege gating stays invisible to them.

Covered:
  - cashier (SD-CASHIER: SELL + DISCOUNT + REPORT.VIEW): counter dashboard
    (my shift / my numbers / my orders), sales nav kept, manager-only nav
    hidden, SELL pages 200 vs finance/users/products/stocks/alerts 403
  - driver (SD-DRIVER: no grants): delivery dashboard (assigned queue +
    run counts), sidebar down to Overview + Demo, /pos and /reports 403
  - finance (SD-FINANCE: REPORT.VIEW + SD.FINANCE): /pos/finance 200,
    nav shows Finance, SELL/stocks/users pages 403
  - owner (SD-OWNER: + SD.AUDIT): /pos/finance + /pos/audit 200,
    SELL pages 403
  - manager: /pos/finance now 403 and the Finance nav entry is gone,
    while stocks/users/nav group counts stay put
  - group headers hide when every row under them is filtered out
  - logout still kills the session (303)
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from testlib import Client, Checker  # noqa: E402

HOST = sys.argv[1]
PORT = int(sys.argv[2])
TMP = sys.argv[3]  # noqa: F841 - shared suite signature

c = Client(HOST, PORT)
t = Checker()

HEADER_CLS = ('class="px-2 py-1 text-xs font-semibold uppercase '
              'tracking-wide cat:text-gray-500 cat:bg-gray-300/60 nav-label"')


def main():
    # ---- cashier (sd.staff2: SELL + DISCOUNT + REPORT.VIEW) --------------
    st, _ = c.login_as("sd.staff2", "posadmin1")
    t.chk("cashier login redirects", st, 303)

    st, body, _ = c.get("/dashboard")
    d = body.decode()
    t.chk("cashier dashboard", st, 200)
    t.chk("cashier = counter workspace", "Counter workspace" in d, True)
    t.chk("cashier KPI = my numbers", "My sales (7d)" in d, True)
    t.chk("cashier sees no manager KPI", "Net sales (7d)" not in d, True)
    t.chk("cashier sees no revenue/spending chart",
          "Revenue vs spending" not in d, True)
    t.chk("cashier shift card", "My shift" in d, True)
    t.chk("cashier owns the seeded open shift", "Open since" in d, True)
    t.chk("cashier role chip (Khmer)", "អ្នកគិតលុយ" in d, True)
    t.chk("cashier quick actions", "New sale" in d, True)
    t.chk("cashier attention line",
          ("products out of stock" in d or "pending in the queue" in d),
          "True")

    # nav: sales pages + reports + demo, nothing manager-only
    t.chk("cashier nav keeps orders", 'href="/pos/orders"' in d, True)
    t.chk("cashier nav keeps reports", 'href="/reports"' in d, True)
    t.chk("cashier nav hides finance", 'href="/pos/finance"' not in d, True)
    t.chk("cashier nav hides users", 'href="/pos/users"' not in d, True)
    t.chk("cashier nav hides stocks", 'href="/pos/stocks"' not in d, True)
    t.chk("cashier nav hides geo settings",
          all(p not in d for p in ('href="/pos/provinces"',
                                   'href="/pos/districts"',
                                   'href="/pos/communes"',
                                   'href="/pos/villages"')), True)
    t.chk("cashier nav groups (Dashboard/Sales/Party/Reports/Demo)",
          d.count(HEADER_CLS), 5)
    t.chk("cashier nav links (11 entries + accounts + logout)",
          d.count('class="nav-link'), 13)

    # page gate: SELL + report pages open, everything else 403
    t.chk("cashier /pos/orders allowed", c.get("/pos/orders")[0], 200)
    t.chk("cashier /pos/shifts allowed", c.get("/pos/shifts")[0], 200)
    t.chk("cashier /pos/customers allowed", c.get("/pos/customers")[0], 200)
    t.chk("cashier /reports allowed", c.get("/reports")[0], 200)

    st, body, _ = c.get("/pos/finance")
    t.chk("cashier /pos/finance gated", st, 403)
    t.chk("cashier 403 body", b"Access restricted" in body, True)
    t.chk("cashier 403 names required perm", b"SD.FINANCE" in body, True)
    t.chk("cashier /pos/finance/periods gated (same prefix)",
          c.get("/pos/finance/periods")[0], 403)
    t.chk("cashier /pos/users gated", c.get("/pos/users")[0], 403)
    t.chk("cashier /pos/products gated", c.get("/pos/products")[0], 403)
    t.chk("cashier /pos/stocks gated", c.get("/pos/stocks")[0], 403)
    t.chk("cashier /pos/alerts gated", c.get("/pos/alerts")[0], 403)
    t.chk("cashier /pos/provinces gated (SD.SETTINGS)",
          c.get("/pos/provinces")[0], 403)

    # 0017 route coverage: the previously-ungated /pos children now carry
    # perm rules. Cashier holds SELL/DISCOUNT/REPORT.VIEW only, so every
    # new family except the SELL children answers 403.
    t.chk("cashier /pos/translations gated (SD.SETTINGS)",
          c.get("/pos/translations")[0], 403)
    t.chk("cashier /pos/geo gated (SD.SETTINGS, matches sidebar)",
          c.get("/pos/geo")[0], 403)
    t.chk("cashier /pos/variants gated (SD.PRODUCT.MGMT)",
          c.get("/pos/variants")[0], 403)
    t.chk("cashier /pos/product_images gated (SD.PRODUCT.MGMT)",
          c.get("/pos/product_images")[0], 403)
    t.chk("cashier /pos/role_members gated (SD.USER.MGMT)",
          c.get("/pos/role_members")[0], 403)
    t.chk("cashier /pos/role_permissions gated (SD.USER.MGMT)",
          c.get("/pos/role_permissions")[0], 403)
    t.chk("cashier /pos/user_roles gated (SD.USER.MGMT)",
          c.get("/pos/user_roles")[0], 403)
    t.chk("cashier /pos/ledger gated (SD.STOCK.ADJUST)",
          c.get("/pos/ledger")[0], 403)
    # these children are POST-only (no GET page), so probe with POST: the
    # gate runs before the handler, so 403 vs 400 separates gate from body
    st, _, _ = c.post_urlencoded("/pos/payments/create", {})
    t.chk("cashier /pos/payments allowed (SD.SELL child)",
          st != 403, True)
    st, _, _ = c.post_urlencoded("/pos/order_items/create", {})
    t.chk("cashier /pos/order_items allowed (SD.SELL child)",
          st != 403, True)
    t.chk("cashier /pos/deliveries stays open (driver by design)",
          c.get("/pos/deliveries")[0], 200)

    st, _, _, _ = c.req_full("POST", "/logout")
    t.chk("cashier logout", st, 303)

    # ---- driver (sd.staff3: no grants at all) ---------------------------
    st, _ = c.login_as("sd.staff3", "posadmin1")
    t.chk("driver login redirects", st, 303)

    st, body, _ = c.get("/dashboard")
    d = body.decode()
    t.chk("driver dashboard", st, 200)
    t.chk("driver = delivery workspace", "Delivery workspace" in d, True)
    t.chk("driver run KPIs", "In transit" in d, True)
    t.chk("driver delivery list", "Assigned deliveries" in d, True)
    t.chk("driver delivery rows (11 seeded, capped at 12)",
          d.count("data-deliv-row") >= 10, True)
    t.chk("driver role chip (Khmer)", "អ្នកដឹកជញ្ជូន" in d, True)
    t.chk("driver attention = pending run", "awaiting pickup" in d, True)
    t.chk("driver sees no manager/cashier content",
          ("Net sales (7d)" not in d and "My sales (7d)" not in d), True)

    t.chk("driver nav = overview + demo only",
          'href="/pos/orders"' not in d, True)
    t.chk("driver nav groups (Dashboard/Demo)", d.count(HEADER_CLS), 2)
    t.chk("driver nav links (6 entries + accounts + logout)",
          d.count('class="nav-link'), 8)

    t.chk("driver /pos/orders gated", c.get("/pos/orders")[0], 403)
    t.chk("driver /pos/shifts gated", c.get("/pos/shifts")[0], 403)
    t.chk("driver /pos/users gated", c.get("/pos/users")[0], 403)
    t.chk("driver /reports gated", c.get("/reports")[0], 403)
    # zero grants + the new 0017 rules: everything gated, deliveries alone
    # stays open (the driver's run list, no perm rule by design)
    t.chk("driver /pos/geo gated (SD.SETTINGS)",
          c.get("/pos/geo")[0], 403)
    t.chk("driver /pos/payments gated (SD.SELL)",
          c.get("/pos/payments")[0], 403)
    t.chk("driver /pos/deliveries open (no rule, by design)",
          c.get("/pos/deliveries")[0], 200)

    st, _, _, _ = c.req_full("GET", "/logout")
    t.chk("driver logout", st, 303)

    # ---- finance (sd.staff9: REPORT.VIEW + SD.FINANCE, wiki/finance.md 4.3)
    st, _ = c.login_as("sd.staff9", "posadmin1")
    t.chk("finance login redirects", st, 303)

    st, body, _ = c.get("/dashboard")
    d = body.decode()
    t.chk("finance dashboard", st, 200)
    t.chk("finance role chip (Khmer)", "អ្នកគ្រប់គ្រងហិរញ្ញវត្ថុ" in d, True)
    t.chk("finance nav shows Finance", 'href="/pos/finance"' in d, True)
    # Stage 6: the finance role gets the kind-4 workspace center and the
    # Finance nav group (Finance + Periods).
    t.chk("finance = finance workspace (kind 4)", "Finance workspace" in d,
          True)
    t.chk("finance sees no manager KPI", "Net sales (7d)" not in d, True)
    t.chk("finance queue carries the DRAFT row",
          "Journal entries in DRAFT" in d, True)
    t.chk("finance nav shows the Finance group + Periods",
          ('href="/pos/finance/periods"' in d and "Needs attention" in d),
          True)
    t.chk("finance period card + budget burn",
          ("Fiscal period" in d and "Budget burn" in d), True)
    t.chk("finance nav hides orders (no SD.SELL)",
          'href="/pos/orders"' not in d, True)
    t.chk("finance nav hides stocks (no SD.STOCK.ADJUST)",
          'href="/pos/stocks"' not in d, True)
    t.chk("finance /pos/finance allowed", c.get("/pos/finance")[0], 200)
    t.chk("finance /pos/finance/periods allowed",
          c.get("/pos/finance/periods")[0], 200)
    t.chk("finance /reports allowed", c.get("/reports")[0], 200)
    t.chk("finance /pos/stocks gated", c.get("/pos/stocks")[0], 403)
    t.chk("finance CSV export gated (same /pos/stocks prefix)",
          c.get("/pos/stocks/export.csv")[0], 403)
    t.chk("finance CSV import gated",
          c.post_multipart("/pos/stocks/import", {},
                           {"csv": ("x.csv", b"sku,quantity_milli\r\n",
                                    "text/csv")})[0], 403)
    t.chk("finance /pos/users gated", c.get("/pos/users")[0], 403)

    st, _, _, _ = c.req_full("POST", "/logout")
    t.chk("finance logout", st, 303)

    # ---- owner (sd.staff10: + SD.AUDIT approval tier) ---------------------
    st, _ = c.login_as("sd.staff10", "posadmin1")
    t.chk("owner login redirects", st, 303)

    st, body, _ = c.get("/dashboard")
    d = body.decode()
    t.chk("owner dashboard", st, 200)
    t.chk("owner role chip (Khmer)", "ម្ចាស់ហាង" in d, True)
    t.chk("owner nav shows Finance", 'href="/pos/finance"' in d, True)
    t.chk("owner nav shows Audit", 'href="/pos/audit"' in d, True)
    t.chk("owner /pos/finance allowed", c.get("/pos/finance")[0], 200)
    t.chk("owner /pos/finance/periods allowed",
          c.get("/pos/finance/periods")[0], 200)
    t.chk("owner /pos/audit allowed (SD.AUDIT)", c.get("/pos/audit")[0], 200)
    t.chk("owner /pos/orders gated (no SD.SELL)", c.get("/pos/orders")[0], 403)

    st, _, _, _ = c.req_full("POST", "/logout")
    t.chk("owner logout", st, 303)

    # ---- manager lost SD.FINANCE (4.3) -----------------------------------
    st, _ = c.login_as("sd.staff1", "posadmin1")
    t.chk("manager re-login", st, 303)

    st, body, _ = c.get("/pos/finance")
    t.chk("manager /pos/finance gated (SD.FINANCE moved to SD-FINANCE)",
          st, 403)
    t.chk("manager /pos/finance/periods gated (same prefix)",
          c.get("/pos/finance/periods")[0], 403)
    t.chk("manager 403 body", b"Access restricted" in body, True)
    # sidebar lives on the signed-in pages: the Finance entry is gone from
    # the manager's nav (guest nav still shows it - see http_test), every
    # other group keeps its items so the header count does not move.
    st, body, _ = c.get("/dashboard")
    d = body.decode()
    t.chk("manager dashboard after the move", st, 200)
    t.chk("manager nav hides Finance",
          'href="/pos/finance"' not in d, True)
    t.chk("manager nav links (29 entries + accounts + logout)",
          d.count('class="nav-link'), 31)
    t.chk("manager nav groups (Sales keeps its items)",
          d.count(HEADER_CLS), 10)
    t.chk("manager keeps the rest (stocks)",
          c.get("/pos/stocks")[0], 200)
    t.chk("manager keeps the rest (users)",
          c.get("/pos/users")[0], 200)
    # 0017 route coverage: manager holds every newly-gated perm family.
    # geo is the only GET page of the set; the rest are POST-only children
    # (no GET route -> 404), so probe them with POST: the gate runs first,
    # so "not 403" proves the perm passed.
    t.chk("manager /pos/geo open (SD.SETTINGS)",
          c.get("/pos/geo")[0], 200)
    for path in ("/pos/variants/create", "/pos/role_members/create",
                 "/pos/translations/create", "/pos/ledger/create",
                 "/pos/payments/create"):
        st, _, _ = c.post_urlencoded(path, {})
        t.chk(f"manager {path} passes gate (SD.*)", st != 403, True)

    st, _, _, _ = c.req_full("POST", "/logout")
    t.chk("manager logout", st, 303)

    ok = t.summary()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
