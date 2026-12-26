#!/usr/bin/env python3
"""POS composite-column suite (Phase 2).

Spawned by test/run.sh against the same throwaway HOME/DB as http_test.py.
Covers the master_child engine's composite (multi-field) columns:
  /pos/provinces - Phase 16 geo master CRUD + trash-tab strip showcase
  /pos/users     - one <td> renders an avatar cell (pic + name + username)
plus CRUD that saves each part, col/th/colspan counts, edit-row prefills,
pagination markup, and that the demo pages did not move.
Rows are located by their own id (http_test.py leaves demo users behind).
"""
import datetime
import os
import re
import sqlite3
import sys
import time
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from testlib import Client, Checker, multipart_body  # noqa: E402

HOST = sys.argv[1]
PORT = int(sys.argv[2])
TMP = sys.argv[3]

DB = os.path.join(TMP, "nested", "deep", "db")
GEO_DB = os.path.join(TMP, "nested", "deep", "geo.db")
PICK = "/resource/image/upload/7155395830974148_1.webp"  # never deleted

c = Client(HOST, PORT)
t = Checker()


def _db_for(sql):
    # Phase 7: geo tables live in the isolated geo database.
    return GEO_DB if re.search(
        r"\b(provinces|districts|communes|villages|v_geo_hierarchy)\b", sql
    ) else DB


def db_row(sql, args=()):
    conn = sqlite3.connect(_db_for(sql), timeout=10)
    try:
        conn.execute("PRAGMA busy_timeout=5000")
        return conn.execute(sql, args).fetchone()
    finally:
        conn.close()


def db_exec(sql, args=()):
    conn = sqlite3.connect(_db_for(sql), timeout=10)
    try:
        conn.execute("PRAGMA busy_timeout=5000")
        conn.execute(sql, args)
        conn.commit()
    finally:
        conn.close()


def row_and_edit(html, rid):
    """(display-row inner html, edit-row inner html) for row `rid`.

    The inline edit row immediately follows its display row in the template.
    """
    m = re.search(
        r'data-row-id="%s">(.*?)</tr>\s*'
        r'<tr class="md-master-edit-row hidden">(.*?)</tr>'
        % re.escape(rid),
        html,
        re.S,
    )
    return (m.group(1), m.group(2)) if m else ("", "")


def edit_inputs(edit_html):
    return dict(
        re.findall(r'<input[^>]*name="([^"]+)"[^>]*value="([^"]*)"', edit_html)
    )


def th_count(html):
    m = re.search(r"<thead[^>]*>(.*?)</thead>", html, re.S)
    return m.group(1).count("<th") if m else -1


def master_row_count(html):
    """Display rows only: child rows also carry data-row-id, but only the
    master rows use the `hover:` class."""
    return len(re.findall(r'<tr class="(?:cat:)?hover:', html))


def child_thead(html, table):
    """<th> count of `table`'s child-tab header.

    Tab buttons carry data-tab too and all precede the panel contents, so
    anchoring on data-tab alone lands on the wrong thead. Anchor on the
    tbody id instead (the thead sits directly before it), then take the
    nearest preceding <thead> -- a plain non-greedy regex would backtrack
    across </thead> and swallow earlier headers.
    """
    anchor = re.search(r'</thead>\s*<tbody id="mc-tbody-%s-' % table, html)
    if not anchor:
        return -1
    start = html.rfind("<thead", 0, anchor.start())
    if start == -1:
        return -1
    content = html.find(">", start) + 1   # skip "<thead ..."; it holds "<th" too
    end = html.find("</thead>", start)
    return html[content:end].count("<th")

def test_composite_subcolumns_and_type_gender(checker, host, port, tmp):
    c = checker.client(host, port)
    c.login_as("sd.staff1", "posadmin1")

    # 1. Verify /pos/users renders Type & Gender column and resolves dictionary FK
    status, body, _ = c.get("/pos/users")
    body = body.decode()
    checker.equal(status, 200, "pos/users loads successfully")

    has_header = False
    if "Type &amp; Gender" in body or "Type & Gender" in body:
        has_header = True
    checker.is_true(has_header, "users table has Type & Gender header")

    # Verify dictionary label is resolved in display instead of raw uuid
    has_resolved_fk = False
    if "អ្នកគ្រប់គ្រង" in body or "ADMIN" in body or "CUSTOMER" in body:
        has_resolved_fk = True
    checker.is_true(has_resolved_fk, "FK in composite cell resolved to label")

    # 2. Verify Create Form renders inputs for each sub-column
    has_gender_input = False
    if 'name="gender"' in body:
        has_gender_input = True
    checker.is_true(has_gender_input, "create form has gender select")

    has_gender_option = False
    if '<option value="MALE"' in body:
        has_gender_option = True
    checker.is_true(has_gender_option, "gender select has MALE option")

    has_type_input = False
    if 'name="user_type_dict_id"' in body:
        has_type_input = True
    checker.is_true(has_type_input, "create form has user_type_dict_id select")

    has_raw_sql = True
    if "category = 'USER_TYPE'" not in body:
        has_raw_sql = False
    checker.is_false(has_raw_sql, "raw sql where clause not leaked into html")

    # 3. Verify Filter across all sub-columns
    status_q, body_q, _ = c.get("/pos/users?q=ADMIN")
    body_q = body_q.decode()
    checker.equal(status_q, 200, "search across sub-columns returns 200")

    found_admin = False
    if "sd.staff1" in body_q:
        found_admin = True
    checker.is_true(found_admin, "search finds row matching composite sub-column FK label")

    status_g, body_g, _ = c.get("/pos/users?q=MALE")
    body_g = body_g.decode()
    checker.equal(status_g, 200, "search gender returns 200")

    found_gender = False
    if "sd.staff1" in body_g:
        found_gender = True
    checker.is_true(found_gender, "search finds row matching composite sub-column choice value")

def main():
    c.wait_ready()

    # ---- Phase 11: /pos requires staff login -----------------------------
    st, hdr, _, _ = c.req_full("GET", "/pos/provinces")
    t.chk("guest /pos redirects to login", st, 303)
    t.chk("guest /pos next= carries the path",
          "next=/pos/provinces" in hdr.get("Location", ""), True)

    st, body, _ = c.post_urlencoded(
        "/login", {"username": "sd.staff1", "password": "wrong"}
    )
    t.chk("bad login stays on the form", st, 200)
    t.chk("bad login error marker", b"data-login-error" in body, True)

    st, hdr = c.login_as("sd.staff1", "posadmin1")
    t.chk("staff login redirects", st, 303)
    t.chk("login sets webc_sid cookie",
          "webc_sid" in hdr.get("Set-Cookie", ""), True)
    t.chk("staff /pos after login", c.get("/pos/provinces")[0], 200)
    t.chk("staff /dashboard after login", c.get("/dashboard")[0], 200)

    # composite sub-columns: create-form parts + filter across every cell
    # of the stack (legacy ?q all-columns path)
    test_composite_subcolumns_and_type_gender(t, HOST, PORT, TMP)

    # ---- stack (multi-cell) query boxes: live key + both-side wildcard ----
    # MD_STACK/AVATAR boxes carry no .name, so box_key = the label; the
    # browser form-encodes "q_Type & Gender" to q_Type+%26+Gender and
    # form_find must decode the wire key to find the pair.
    st, body, _ = c.get("/pos/users?q_Type+%26+Gender=ZZZZ")
    hq = body.decode()
    t.chk("Type & Gender box is live (nonsense empties the list)",
          hq.count('id="md-m-users-'), 0)
    t.chk("stack box echoes its typed value", 'value="ZZZZ"' in hq, True)
    lbl = db_row(
        "SELECT d.label FROM users u JOIN dictionaries d "
        "ON d.id = u.user_type_dict_id WHERE u.username = 'sd.staff1'")[0]
    st, body, _ = c.get(
        "/pos/users?q_Type+%26+Gender=" + urllib.parse.quote(lbl))
    hq = body.decode()
    want_n = db_row(
        "SELECT count(*) FROM users u JOIN dictionaries d "
        "ON d.id = u.user_type_dict_id WHERE d.label = ? "
        "AND d.deleted_at IS NULL AND u.deleted_at IS NULL", (lbl,))[0]
    t.chk("stack box matches its 2nd cell (FK label) exactly",
          hq.count('id="md-m-users-'), want_n)
    st, body, _ = c.get("/pos/users?q_Contact=1000001")
    hq = body.decode()
    t.chk("both-side wildcard: mid-phone match keeps staff1, drops staff2",
          ("0121000001" in hq, "0121000002" in hq), (True, False))

    # ---- multi-word query: tokens AND across the box's cells ----
    # "first last" typed into ONE box must find the stack row: each
    # token matches some cell of the column (AND across tokens, OR
    # across cells), in either order.
    kh_first, kh_last = "សុខ", "ដារា"
    want_n = db_row(
        "SELECT count(*) FROM users WHERE first_name = ? "
        "AND last_name = ? AND deleted_at IS NULL",
        (kh_first, kh_last))[0]
    for order, q in (("forward", kh_first + " " + kh_last),
                     ("reversed", kh_last + " " + kh_first)):
        st, body, _ = c.get("/pos/users?q_User=" + urllib.parse.quote(q))
        hq = body.decode()
        t.chk(f"multiword {order}: combined name finds exactly its row",
              (hq.count('id="md-m-users-'), "sd.staff1" in hq),
              (want_n, True))
    # Phase 13: the sidebar card is the signed-in session user, not the
    # first users-table row - provinces never lists users, so the staff
    # name can only come from the sidebar identity.
    st, body, _ = c.get("/pos/provinces")
    t.chk("sidebar card = signed-in staff (Khmer name + user-card)",
          ("សុខ ដារា" in body.decode() and 'user-card' in body.decode()),
          True)

    # ---- Phase 14: manager role center (enterprise dashboard) -----------
    st, body, _ = c.get("/dashboard")
    dash = body.decode()
    t.chk("dashboard = manager workspace", "Manager workspace" in dash, True)
    t.chk("dashboard KPI strip",
          all(s in dash for s in ("Net sales (7d)", "Transactions (7d)",
                                  "Low stock", "Open shifts")), True)
    # Stage 6 replaced the manager's single attention line with the
    # deep-linked queue (one row per risk; the DRAFT row needs SD.FINANCE).
    t.chk("dashboard manager queue = 5 deep-linked rows",
          dash.count('class="flex items-center justify-between gap-2 '
                     'border-l-2'), 5)
    t.chk("manager queue has no DRAFT row (no SD.FINANCE)",
          "/pos/finance?status=DRAFT" in dash, False)
    t.chk("dashboard 7-day bars", dash.count('style="height:') >= 7, True)
    # revenue vs spending component replaced the plain net-sales bars
    t.chk("dashboard revenue/spending chart",
          "Revenue vs spending" in dash, True)
    t.chk("chart has 7 day groups",
          dash.count("data-chart-day"), 7)
    t.chk("chart carries the growth sparkline",
          "<polyline" in dash, True)
    t.chk("dashboard recent orders rows",
          dash.count("data-order-row") >= 1, True)
    t.chk("dashboard quick actions", "New sale" in dash, True)
    t.chk("dashboard role chip (Khmer)", "អ្នកគ្រប់គ្រងហាង" in dash, True)
    t.chk("cashier content absent for manager",
          "My sales (7d)" not in dash, True)
    # locale-proof "Wed 07 Oct 2026" built the way the C strftime does it
    _now = time.localtime()
    _want_date = "%s %02d %s %04d" % (
        ("Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun")[_now.tm_wday],
        _now.tm_mday,
        ("Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
         "Oct", "Nov", "Dec")[_now.tm_mon - 1],
        _now.tm_year)
    t.chk("dashboard header date = local wall clock",
          _want_date in dash, True)

    # ---- /pos/provinces: Phase 16 geo master + CRUD ----------------------
    st, body, _ = c.get("/pos/provinces")
    html = body.decode()
    t.chk("provinces page", st, 200)
    t.chk("provinces th = code + kh + en + created + actions",
          th_count(html), 6)
    t.chk("provinces seed rows fill page 1 (44 rows, 20/page)",
          len(re.findall(r'<tr class="(?:cat:)?hover:', html)), 20)
    t.chk("provinces pager nav", 'data-pg-container="mc-tbody"' in html, "True")
    t.chk("provinces ?page=1", c.get("/pos/provinces?page=1")[0], 200)

    loc1 = {
        "prov_id": "T16-PROV",
        "name_kh": "ខេត្តសាកល្បង",
        "name_en": "Svay Pak",
    }
    st, _, _ = c.post_urlencoded(
        "/pos/provinces/create?redirect=/pos/provinces", loc1
    )
    t.chk("province create", st, 302)
    rid = db_row("SELECT id FROM provinces WHERE prov_id = ?",
                 ("T16-PROV",))[0]
    created0 = db_row("SELECT created_at FROM provinces WHERE id = ?",
                      (rid,))[0]

    st, body, _ = c.get("/pos/provinces")
    html = body.decode()
    row, edit = row_and_edit(html, rid)
    t.chk("province row found by id", bool(row), "True")
    t.chk("province row = No+4 columns + actions", row.count("<td"), 6)
    ei = edit_inputs(edit)
    t.chk("edit row prefills every part",
          [ei.get(k) for k in loc1], list(loc1.values()))
    t.chk("edit + detail rows keep colspan 6", html.count('colspan="6"') >= 2,
          "True")

    loc2 = {
        "prov_id": "T16-PROV",
        "name_kh": "ខេត្តផ្សេង",
        "name_en": "Prampi Makara",
    }
    st, _, _ = c.post_urlencoded(
        f"/pos/provinces/{rid}/update?redirect=/pos/provinces", loc2
    )
    t.chk("province update", st, 302)
    st, body, _ = c.get("/pos/provinces")
    html = body.decode()
    row, _ = row_and_edit(html, rid)
    t.chk("update reflects in row (old value gone)",
          ("Prampi Makara" in row and "Svay Pak" not in row), "True")
    t.chk("update saved each column in db",
          db_row(
              "SELECT prov_id, name_kh, name_en "
              "FROM provinces WHERE id = ?", (rid,)
          ),
          tuple(loc2.values()))
    t.chk("created_at untouched by update",
          db_row("SELECT created_at FROM provinces WHERE id = ?", (rid,)),
          (created0,))

    # ---- /pos/users: avatar cell -----------------------------------------
    st, body, _ = c.get("/pos/users")
    html = body.decode()
    t.chk("pos users page", st, 200)
    # Phase 13: User + type&gender + contact + branch + village +
    # activity, plus No + actions. customer is not a master column (it
    # moved out in 8fef864) - the link rides users.customer_id and is
    # browsed from /pos/customers' Users child.
    t.chk("users th = user+type&gender+contact+branch+village+"
          "activity+actions", th_count(html), 8)

    usr = {"first_name": "Sok Dara", "last_name": "",
           "username": "pos_avatar_1",
           "email": "dara@pos.kh", "phone": "0990000121",
           "profile_pic": PICK}
    st, _, _ = c.post_urlencoded("/pos/users/create?redirect=/pos/users", usr)
    t.chk("user create (phone required)", st, 302)
    uid = db_row("SELECT id FROM users WHERE username = ?",
                 ("pos_avatar_1",))[0]

    st, body, _ = c.get("/pos/users")
    html = body.decode()
    row, edit = row_and_edit(html, uid)
    t.chk("user row found by id", bool(row), "True")
    t.chk("user column = No+6 columns + actions (8 tds)", row.count("<td"), 8)
    first_td = row.split("</td>")[1]
    t.chk("avatar cell image + primary + secondary",
          (f'<img src="{PICK}"' in first_td
           and "Sok Dara" in first_td
           and "pos_avatar_1" in first_td), "True")
    ei = edit_inputs(edit)
    # profile_pic is a file input now (COL_TYPE_IMG): browsers forbid
    # prefilling input[value] on file inputs, so the current pic rides the
    # preview <img src> instead of the input.
    t.chk("avatar edit row prefills parts + contact",
          [ei.get(k) for k in ("first_name", "last_name", "username",
                               "email", "phone")]
          + [f'src="{PICK}"' in edit],
          ["Sok Dara", "", "pos_avatar_1", "dara@pos.kh", "0990000121",
           True])
    t.chk("status select in avatar edit row",
          'name="status"' in edit, "True")
    t.chk("avatar status line + ring (ACTIVE = blue)",
          ("ACTIVE" in first_td and "ring-2 cat:ring-blue" in first_td), "True")
    t.chk("activity cell (human joined, no DELETED yet)",
          ("Joined" in row and "DELETED" not in row), "True")

    # Child relation id lives on the tab button itself: shown only next to
    # the active tab, hidden on the others (ListExpandSwitcher toggles it).
    seed_row, _ = row_and_edit(html, "sd-user-8")
    t.chk("master row no longer carries relation markup",
          "md-child-rel" not in seed_row, True)
    panel_top = re.search(
        r'<tr class="detail-panel-row"[^>]*data-master-id="sd-user-8"'
        r'[^>]*>(.*?)</tr>', html, re.S)
    t.chk("child tab button carries relation id",
          bool(panel_top) and "Roles: sd-user-8" in panel_top.group(1), True)
    rel_spans = re.findall(r'<span class="md-child-rel[^>]*>',
                           panel_top.group(1)) if panel_top else []
    t.chk("relation id visible on active tab only",
          len(rel_spans) == 2
          and "hidden" not in rel_spans[0]
          and "hidden" in rel_spans[1], True)
    t.chk("id span inherits tab typography (no font override)",
          bool(rel_spans) and "font-mono" not in rel_spans[0]
          and "text-xs" not in rel_spans[0], True)
    t.chk("village cell implodes geo chain",
          all(lbl in html for lbl in
              ("Village", "Commune", "District", "Province")), True)
    t.chk("separate master detail grid removed",
          "md-detail-field" not in html, True)

    # empty picture -> placeholder box; empty update keeps stored picture
    st, _, _ = c.post_urlencoded(
        "/pos/users/create?redirect=/pos/users",
        {"first_name": "No Pic", "last_name": "",
         "username": "pos_avatar_2",
         "email": "np@pos.kh", "phone": "0990000122",
         "profile_pic": ""},
    )
    t.chk("user create without picture", st, 302)
    uid2 = db_row("SELECT id FROM users WHERE username = ?",
                  ("pos_avatar_2",))[0]
    st, body, _ = c.get("/pos/users")
    html = body.decode()
    row2, _ = row_and_edit(html, uid2)
    t.chk("avatar placeholder = initials circle (surface1 + initial)",
          ('cat:bg-gray-400' in row2
           and bool(re.search(r'cat:bg-gray-400[^>]*>\s*\w\s*</span>', row2))),
          "True")
    st, _, _ = c.post_urlencoded(
        f"/pos/users/{uid}/update?redirect=/pos/users",
        {"first_name": "Sok Dara Renamed", "last_name": "",
         "username": "pos_avatar_1",
         "email": "dara@pos.kh", "phone": "0990000121",
         "profile_pic": ""},
    )
    t.chk("user update", st, 302)
    t.chk("empty pic keeps stored pic (COALESCE)",
          db_row("SELECT profile_pic FROM users WHERE id = ?", (uid,)),
          (PICK,))
    t.chk("update saved name",
          db_row("SELECT name FROM users WHERE id = ?", (uid,)),
          ("Sok Dara Renamed",))

    # ---- soft delete + restore (Phase 4) + trash tabs (Phase 16) ---------
    st, _, _ = c.post_urlencoded(
        f"/pos/provinces/{rid}/delete?redirect=/pos/provinces", {}
    )
    t.chk("province soft delete", st, 302)
    t.chk("province deleted_at stamped",
          db_row("SELECT deleted_at FROM provinces WHERE id = ?", (rid,))
          [0] is not None, True)
    st, body, _ = c.get("/pos/provinces")
    html = body.decode()
    t.chk("live view hides deleted province",
          (st, f'data-row-id="{rid}"' not in html), (200, True))
    # Phase 22: every response is Cache-Control: no-store. The old
    # Last-Modified: WEBC_BUILD_TIME stamp made browsers heuristically
    # cache pages (10% of the binary's age), so the CRUD fetch's
    # POST -> 302 -> GET chain got a stale cache hit and swapped an
    # OLD table into #mc-root (updates/deletes only appeared after a
    # manual reload or route change).
    st, hdr, _, _ = c.req_full("GET", "/pos/provinces")
    t.chk("list page: no-store and no Last-Modified",
          (st, hdr.get("Cache-Control"), "Last-Modified" in hdr),
          (200, "no-store", False))
    # Phase 16 task 1 + the Phase 20 filter row: the view strip is Live +
    # Trash, and the per-column filter row (one input per column + an
    # all-columns box, ?q_<col>/?q per filled box) sits in the table's
    # first <thead> row on every master page; Trash holds the same count
    # the database has.
    n_del = db_row(
        "SELECT COUNT(*) FROM provinces WHERE deleted_at IS NOT NULL")[0]
    # The tab pins allow whitespace between the closing quote and the
    # label: the <c></c> conversion (84b74d95) reflowed "Live"/"Trash"
    # onto their own source lines, and HTML collapses that whitespace.
    # (Whitespace inside an *attribute URL* stays a hard error - see the
    # child add-form pin below.)
    t.chk("tab strip Live+Trash + filter row + Trash count = db",
          (bool(re.search(r'cat:bg-blue cat:text-gray-50">\s*Live', html))
           and "Data query" not in html
           and 'data-md-qbox' in html
           and f"data-trash-total>{n_del}<" in html
           and "?deleted=1" in html), True)
    st, body, _ = c.get("/pos/provinces?live=1")
    live_html = body.decode()
    t.chk("?live=1 is the plain list (Live active, filter row stays)",
          (st, bool(re.search(r'cat:bg-blue cat:text-gray-50">\s*Live', live_html)),
           'data-md-qbox' in live_html), (200, True, True))
    # Phase 20: per-column filter boxes -- each filled box is its own
    # ANDed ?q_<col> term; the legacy ?q + ?qcol pair fills the matching
    # column's box (an unknown/empty scope fills the all-columns box).
    st, body, _ = c.get("/pos/provinces?q_name_en=Takeo")
    fhtml = body.decode()
    t.chk("filter row: column box queries its column, keeps its value",
          (master_row_count(fhtml) == 1
           and 'name="q_name_en"' in fhtml
           and 'value="Takeo"' in fhtml
           and "Clear the search" in fhtml), True)
    kh = urllib.parse.quote(
        db_row("SELECT name_kh FROM provinces WHERE name_en = 'Takeo'")[0])
    st, body, _ = c.get("/pos/provinces?q_name_en=Takeo&q_name_kh=" + kh)
    t.chk("filter row: two boxes AND (matching pair keeps the row)",
          master_row_count(body.decode()) == 1, True)
    st, body, _ = c.get("/pos/provinces?q_name_en=Takeo&q_name_kh="
                        + urllib.parse.quote("NO-SUCH-KHMER-ZZZ"))
    t.chk("filter row: two boxes AND (conflict empties the list)",
          'No Provinces yet.' in body.decode(), True)
    st, body, _ = c.get("/pos/provinces?q=Takeo&qcol=name_en")
    t.chk("legacy ?q+?qcol fills that column's filter box",
          (master_row_count(body.decode()) == 1
           and 'value="Takeo"' in body.decode()), True)
    st, body, _ = c.get("/pos/provinces?deleted=1")
    html = body.decode()
    row, _ = row_and_edit(html, rid)
    t.chk("trash view shows deleted province", bool(row), True)
    t.chk("trash view keeps the filter row", 'data-md-qbox' in html, True)
    t.chk("trash rows tinted", "hover:bg-red-100" in html, True)
    t.chk("trash row has restore button", 'data-md-op="restore"' in row, True)
    t.chk("trash tab active on the trash view",
          bool(re.search(r'cat:bg-red cat:text-gray-50">\s*Trash', html)), True)
    t.chk("trash banner + no add form",
          ("Deleted rows" in html, 'data-md-op="create"' not in html),
          (True, True))
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/provinces/{rid}/restore?redirect=/pos/provinces?deleted=1"
    )
    t.chk("province restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/provinces?deleted=1"))
    t.chk("restore cleared deleted_at",
          db_row("SELECT deleted_at FROM provinces WHERE id = ?", (rid,)),
          (None,))
    st, body, _ = c.get("/pos/provinces")
    t.chk("restored row visible in live view",
          (st, "Prampi Makara" in body.decode()), (200, True))

    # ---- Phase 16: the other three geo masters ---------------------------
    st, body, _ = c.get("/pos/districts")
    html = body.decode()
    t.chk("districts page + province FK select",
          (st, 'name="province_id"' in html), (200, True))
    t.chk("districts seed rows fill page 1 (227 rows, 20/page)",
          len(re.findall(r'<tr class="(?:cat:)?hover:', html)), 20)
    st, body, _ = c.get("/pos/communes")
    html = body.decode()
    t.chk("communes page + district FK select",
          (st, 'name="district_id"' in html), (200, True))
    t.chk("communes seed rows fill page 1 (1712 rows, 20/page)",
          len(re.findall(r'<tr class="(?:cat:)?hover:', html)), 20)
    st, body, _ = c.get("/pos/villages")
    html = body.decode()
    t.chk("villages page (read_only: no create/edit/delete, no trash)",
          (st, 'data-md-op="create"' in html, 'master-edit-btn' in html,
           'data-md-op="delete"' in html, 'data-trash-total' in html),
          (200, False, False, False, False))
    t.chk("villages still get the filter row",
          'data-md-qbox' in html, True)
    t.chk("villages seed rows + pager",
          (len(re.findall(r'<tr class="(?:cat:)?hover:', html)),
           'data-pg-container="mc-tbody"' in html), (20, True))
    st, _, _ = c.post_urlencoded(
        "/pos/villages/create?redirect=/pos/villages",
        {"vill_id": "T16-V", "name_kh": "x", "name_en": "y",
         "commune_id": "1"})
    t.chk("villages create route not registered (GET only)", st, 404)

    # ---- users: soft delete + cascade trigger ----------------------------
    # user_roles row exercises trg_soft_del_users / trg_restore_users.
    db_exec("INSERT OR IGNORE INTO roles (id, role_code, role_name) "
            "VALUES (?, ?, ?)", ("pos-test-role-1", "POS_TEST_ROLE", "POS Test"))
    db_exec("INSERT OR IGNORE INTO user_roles (user_id, role_id) VALUES (?, ?)",
            (uid, "pos-test-role-1"))
    st, _, _ = c.post_urlencoded(
        f"/pos/users/{uid}/delete?redirect=/pos/users", {}
    )
    t.chk("staff soft delete", st, 302)
    t.chk("staff deleted_at stamped",
          db_row("SELECT deleted_at FROM users WHERE id = ?", (uid,))
          [0] is not None, True)
    t.chk("cascade: user_roles stamped by trigger",
          db_row("SELECT deleted_at FROM user_roles WHERE user_id = ? "
                 "AND role_id = ?", (uid, "pos-test-role-1"))
          [0] is not None, True)
    st, body, _ = c.get("/pos/users")
    t.chk("live view hides deleted staff",
          (st, "pos_avatar_1" not in body.decode()), (200, True))
    st, body, _ = c.get("/pos/users?deleted=1")
    html = body.decode()
    t.chk("trash shows deleted staff (activity = DELETED stamp)",
          ("pos_avatar_1" in html and "DELETED" in html), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/users/{uid}/restore?redirect=/pos/users?deleted=1"
    )
    t.chk("staff restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/users?deleted=1"))
    t.chk("cascade: user_roles restored by trigger",
          db_row("SELECT deleted_at FROM user_roles WHERE user_id = ? "
                 "AND role_id = ?", (uid, "pos-test-role-1")),
          (None,))

    # final cleanup: both showcase users soft-deleted, live views empty
    st, _, _ = c.post_urlencoded(
        f"/pos/users/{uid}/delete?redirect=/pos/users", {}
    )
    t.chk("staff re-delete", st, 302)
    st, _, _ = c.post_urlencoded(
        f"/pos/users/{uid2}/delete?redirect=/pos/users", {}
    )
    t.chk("staff delete (no-pic)", st, 302)
    st, _, _ = c.post_urlencoded(
        f"/pos/provinces/{rid}/delete?redirect=/pos/provinces", {}
    )
    t.chk("province re-delete", st, 302)
    t.chk("showcase rows soft-deleted in db",
          (db_row("SELECT deleted_at FROM provinces WHERE id = ?", (rid,))
           [0] is not None,
           db_row("SELECT deleted_at FROM users WHERE id IN (?, ?)",
                  (uid, uid2))[0] is not None),
          (True, True))
    st, body, _ = c.get("/pos/provinces")
    t.chk("provinces after delete: test row gone, 44 seeds intact",
          (st, f'data-row-id="{rid}"' not in body.decode(),
           db_row("SELECT COUNT(*) FROM provinces "
                  "WHERE deleted_at IS NULL")[0]),
          (200, True, 44))
    st, body, _ = c.get("/pos/users")
    t.chk("pos users page after deletes (showcase rows gone)",
          (st, "pos_avatar_1" not in body.decode()
           and "pos_avatar_2" not in body.decode()), (200, True))

    # ---- create-only page (/pos/dictionaries) ----------------------------
    st, body, _ = c.get("/pos/dictionaries")
    html = body.decode()
    t.chk("dictionaries page (create-only)", st, 200)
    t.chk("dictionaries th = 4 columns + actions", th_count(html), 6)
    t.chk("dictionaries lists seed rows", html.count('data-row-id="') >= 1, True)
    t.chk("create-only: add form present", 'data-md-op="create"' in html, True)
    t.chk("create-only: no edit buttons", "master-edit-btn" not in html, True)
    t.chk("create-only: no delete forms", 'data-md-op="delete"' not in html, True)
    t.chk("create-only: no restore forms", 'data-md-op="restore"' not in html, True)
    t.chk("create-only: no add-child buttons", "add-child-btn" not in html, True)

    # create: sort_order empty -> column default 0; the row shows up
    st, _, _ = c.post_urlencoded(
        "/pos/dictionaries/create?redirect=/pos/dictionaries",
        {"category": "POS_TEST_DICT", "code": "PTD-1", "label": "Plan Check",
         "sort_order": ""})
    t.chk("dictionary create", st, 302)
    t.chk("dictionary row stored (sort empty -> 0)",
          db_row("SELECT sort_order FROM dictionaries WHERE category = ? "
                 "AND code = ?", ("POS_TEST_DICT", "PTD-1")),
          (0,))
    st, body, _ = c.get("/pos/dictionaries")
    t.chk("dictionary row visible after create",
          "Plan Check" in body.decode(), True)

    # duplicate UNIQUE(category, code) -> 409 with the reason (Phase 23)
    st, body, _ = c.post_urlencoded(
        "/pos/dictionaries/create?redirect=/pos/dictionaries",
        {"category": "POS_TEST_DICT", "code": "PTD-1", "label": "Dup",
         "sort_order": "1"})
    t.chk("duplicate dictionary -> 409 + reason",
          (st, b"already exists" in body), (409, True))

    # create-only contract: no update/delete/restore routes exist
    did = db_row("SELECT id FROM dictionaries WHERE category = ? AND code = ?",
                 ("POS_TEST_DICT", "PTD-1"))[0]
    for op in ("update", "delete", "restore"):
        st, _, _ = c.post_urlencoded(
            f"/pos/dictionaries/{did}/{op}?redirect=/pos/dictionaries",
            {"category": "POS_TEST_DICT", "code": "PTD-1",
             "label": "X", "sort_order": "1"})
        t.chk(f"create-only: /{op} route not registered", st, 404)

    # ---- Phase 5a: CATALOG (/pos/categories, /pos/products) --------------
    st, body, _ = c.get("/pos/categories")
    html = body.decode()
    t.chk("categories page", st, 200)
    t.chk("categories th = code+name+parent+created+actions", th_count(html), 6)
    t.chk("categories seeded rows (0004 seed)",
          html.count('data-row-id="sd-cat-') >= 1, True)

    st, _, _ = c.post_urlencoded(
        "/pos/categories/create?redirect=/pos/categories",
        {"cat_code": "POS-CAT-ROOT", "name": "Root Category", "parent_id": ""})
    t.chk("category create", st, 302)
    cid = db_row("SELECT id FROM categories WHERE cat_code = ?",
                 ("POS-CAT-ROOT",))[0]
    t.chk("parent None -> NULL",
          db_row("SELECT parent_id FROM categories WHERE id = ?", (cid,)),
          (None,))

    st, _, _ = c.post_urlencoded(
        "/pos/categories/create?redirect=/pos/categories",
        {"cat_code": "POS-CAT-KID", "name": "Kid Category", "parent_id": cid})
    t.chk("child category create", st, 302)
    kid = db_row("SELECT id FROM categories WHERE cat_code = ?",
                 ("POS-CAT-KID",))[0]
    t.chk("self-FK parent_id stored",
          db_row("SELECT parent_id FROM categories WHERE id = ?", (kid,)),
          (cid,))

    # Phase 23: a duplicate unique value is a 409 whose plain-text body
    # names the row -- the JS banner shows that text instead of a generic
    # "HTTP 500" (the old behavior for every UNIQUE rejection).
    st, body, _ = c.post_urlencoded(
        "/pos/categories/create?redirect=/pos/categories",
        {"cat_code": "POS-CAT-ROOT", "name": "Dup Root", "parent_id": ""})
    t.chk("duplicate cat_code -> 409 + reason in body",
          (st, b"already exists" in body), (409, True))

    st, body, _ = c.get("/pos/categories")
    html = body.decode()
    row, edit = row_and_edit(html, kid)
    t.chk("kid category row found", bool(row), True)
    t.chk("categories child tab (products)", 'data-tab="products"' in html, True)
    t.chk("parent cell shows FK label + raw id",
          ("Root Category" in row and cid in row), True)
    t.chk("edit row preselects parent",
          bool(re.search(r'<option value="%s"\s+selected' % re.escape(cid),
                         edit)), True)

    st, _, _ = c.post_urlencoded(
        f"/pos/categories/{kid}/update?redirect=/pos/categories",
        {"cat_code": "POS-CAT-KID", "name": "Kid Renamed", "parent_id": cid})
    t.chk("category update", st, 302)
    t.chk("category update saved",
          db_row("SELECT name FROM categories WHERE id = ?", (kid,)),
          ("Kid Renamed",))

    # ---- /pos/products master -------------------------------------------
    st, body, _ = c.get("/pos/products")
    html = body.decode()
    t.chk("products page", st, 200)
    t.chk("products th = product+codes+prices+category+type+actions",
          th_count(html), 7)
    t.chk("products seeded rows fill page 1 (0004 seed)",
          html.count('data-row-id="sd-prod-'), 20)

    st, _, _ = c.post_urlencoded(
        "/pos/products/create?redirect=/pos/products",
        {"name": "Test Product", "sku": "POS-SKU-1", "barcode": "",
         "base_price_minor": "1250", "cost_price_minor": "700",
         "tax_rate_bps": "1000",
         "category_id": kid, "product_type_dict_id": ""})
    t.chk("product create", st, 302)
    pid = db_row("SELECT id FROM products WHERE sku = ?",
                 ("POS-SKU-1",))[0]
    t.chk("product prices + category in db",
          db_row("SELECT base_price_minor, cost_price_minor, tax_rate_bps, "
                 "category_id FROM products WHERE id = ?", (pid,)),
          (1250, 700, 1000, kid))
    t.chk("barcode empty + type None -> NULL",
          (db_row("SELECT barcode FROM products WHERE id = ?", (pid,)),
           db_row("SELECT product_type_dict_id FROM products WHERE id = ?",
                  (pid,))),
          ((None,), (None,)))
    # 0015 blame protocol: the create handler wrote an audit row inside the
    # same transaction, with the actor, role, client IP, request path and
    # source filled from the request.
    aud = db_row(
        "SELECT user_id, actor_role, ip, request_path, severity, source "
        "FROM audit_logs WHERE table_name = 'products' AND record_id = ? "
        "AND action = 'INSERT' ORDER BY created_at DESC, id DESC LIMIT 1",
        (pid,))
    t.chk("create audited (actor/role/ip/path/severity/source)",
          (aud is not None and aud[0] is not None and aud[1] not in (None, "")
           and aud[2] not in (None, "") and aud[3] == "/pos/products/create"
           and aud[4] == "INFO" and aud[5] == "POS"), True)

    st, body, _ = c.get("/pos/products")
    html = body.decode()
    row, edit = row_and_edit(html, pid)
    t.chk("product row found", bool(row), True)
    t.chk("products child tabs",
          ('data-tab="product_variants"' in html
           and 'data-tab="inventory_stocks"' in html), True)
    t.chk("product row = No+5 columns + actions", row.count("<td"), 7)
    t.chk("category cell shows FK label + raw id",
          ("Kid Renamed" in row and kid in row), True)
    t.chk("prices cell = 3 stacked parts",
          len(re.findall(r'<span class="text-xs', row.split("</td>")[3])), 3)
    ei = edit_inputs(edit)
    t.chk("edit prefills prices",
          [int(ei.get(k) or 0) for k in
           ("base_price_minor", "cost_price_minor", "tax_rate_bps")],
          [1250, 700, 1000])

    # Phase 21: lookup columns filter via dropdowns (the label is the
    # query value), composite cells query their main part (the
    # placeholder names it), and the Actions cell carries no box.
    st, body, _ = c.get("/pos/products")
    fhtml = body.decode()
    t.chk("filter row: FK columns are dropdowns, actions cell has no box",
          ('<select name="q_category_id"' in fhtml
           and '<select name="q_product_type_dict_id"' in fhtml
           and '<input type="search" name="q"' not in fhtml), True)
    t.chk("filter row: composite cells name the main part in the placeholder",
          ('placeholder="SKU"' in fhtml
           and 'placeholder="Base Price"' in fhtml),
          True)
    st, body, _ = c.get("/pos/products?q_category_id="
                        + urllib.parse.quote("Kid Renamed"))
    fhtml = body.decode()
    t.chk("filter row: dropdown value filters and stays selected",
          (fhtml.count('id="md-m-products-') == 1
           and bool(re.search(r'<option value="Kid Renamed"\s*selected\s*>',
                              fhtml))), True)

    # ---- COL_TYPE_INPUT_SELECT: search box with server <datalist> ----
    # The name box is an input whose suggestions are the column's own
    # distinct values (one datalist, referenced by query + create +
    # edit inputs); the posted text filters like any LIKE term. The
    # value splits on spaces, so the expected count mirrors the server:
    # every token must LIKE-match the (single-cell) name column.
    pname = db_row("SELECT name FROM products WHERE deleted_at IS NULL "
                   "ORDER BY length(name) DESC LIMIT 1")[0]
    st, body, _ = c.get("/pos/products")
    fhtml = body.decode()
    t.chk("product name box = input + datalist of product names",
          ('name="q_name"' in fhtml
           and 'list="qdl_name"' in fhtml
           and '<datalist id="qdl_name">' in fhtml
           and 'value="' + pname + '"' in fhtml), True)
    t.chk("create + edit inputs reference the one datalist",
          fhtml.count('list="qdl_name"') >= 2, True)
    st, body, _ = c.get("/pos/products?q_name=" + urllib.parse.quote(pname))
    want_n = db_row(
        "SELECT count(*) FROM products WHERE deleted_at IS NULL"
        + "".join(" AND name LIKE ?" for _ in pname.split()),
        tuple("%" + tok + "%" for tok in pname.split()))[0]
    t.chk("datalist value narrows to exactly its products",
          (body.decode().count('id="md-m-products-'), want_n),
          (want_n, want_n))

    st, _, _ = c.post_urlencoded(
        f"/pos/products/{pid}/update?redirect=/pos/products",
        {"name": "Test Product XL", "sku": "POS-SKU-1", "barcode": "4444",
         "base_price_minor": "1500", "cost_price_minor": "800",
         "tax_rate_bps": "1000",
         "category_id": kid, "product_type_dict_id": ""})
    t.chk("product update", st, 302)
    t.chk("product update saved",
          db_row("SELECT name, barcode, base_price_minor FROM products "
                 "WHERE id = ?", (pid,)),
          ("Test Product XL", "4444", 1500))
    t.chk("empty type stays NULL (COALESCE keeps)",
          db_row("SELECT product_type_dict_id FROM products WHERE id = ?",
                 (pid,)),
          (None,))

    dict_id = db_row("SELECT id FROM dictionaries LIMIT 1")[0]
    st, _, _ = c.post_urlencoded(
        f"/pos/products/{pid}/update?redirect=/pos/products",
        {"name": "Test Product XL", "sku": "POS-SKU-1", "barcode": "4444",
         "base_price_minor": "1500", "cost_price_minor": "800",
         "tax_rate_bps": "1000",
         "category_id": kid, "product_type_dict_id": dict_id})
    t.chk("nullable FK set via edit",
          db_row("SELECT product_type_dict_id FROM products WHERE id = ?",
                 (pid,)),
          (dict_id,))

    # ---- child tabs: variants + stock ------------------------------------
    st, _, _ = c.post_urlencoded(
        f"/pos/variants/create?product_id={pid}&redirect=/pos/products",
        {"variant_name": "Large", "sku": "POS-SKU-1-L",
         "price_delta_minor": "250", "attributes": '{"size":"L"}'})
    t.chk("variant create (child, fk via query)", st, 302)
    vid = db_row("SELECT id FROM product_variants WHERE sku = ?",
                 ("POS-SKU-1-L",))[0]
    t.chk("variant saved with product_id + delta",
          db_row("SELECT product_id, price_delta_minor FROM product_variants "
                 "WHERE id = ?", (vid,)),
          (pid, 250))

    st, body, _ = c.get("/pos/products")
    html = body.decode()
    t.chk("variant row in child tab", "Large" in html, True)
    vm = re.search(r'data-tab="product_variants".*?<thead[^>]*>(.*?)</thead>',
                   html, re.S)
    t.chk("variants child thead = 4 cols + actions",
          vm.group(1).count("<th") if vm else -1, 5)

    db_exec("INSERT OR IGNORE INTO org_units (id, ou_code, ou_name) "
            "VALUES (?, ?, ?)", ("pos-ou-1", "POS-OU-1", "Main Depot"))
    st, _, _ = c.post_urlencoded(
        f"/pos/stocks/create?product_id={pid}&redirect=/pos/products",
        {"org_unit_id": "pos-ou-1", "variant_id": vid, "quantity_milli": "5000"})
    t.chk("stock create (child, thresholds default 0)", st, 302)
    sid = db_row("SELECT id FROM inventory_stocks WHERE product_id = ?",
                 (pid,))[0]
    t.chk("stock row db (quantity + defaulted thresholds)",
          db_row("SELECT quantity_milli, min_threshold_milli, "
                 "max_threshold_milli FROM inventory_stocks "
                 "WHERE id = ?", (sid,)),
          (5000, 0, 0))
    st, body, _ = c.get("/pos/products")
    t.chk("stock row in child tab (FK label)",
          "Main Depot" in body.decode(), True)

    # ---- Pictures child tab (product_images) ------------------------------
    st, body, _ = c.get("/pos/products")
    html = body.decode()
    t.chk("pictures child tab present",
          'data-tab="product_images"' in html, True)
    t.chk("seed picture row in tab",
          'data-row-id="sd-pic-001"' in html, True)
    kind_m = re.search(r'<select[^>]*name="kind"[^>]*>(.*?)</select>',
                       html, re.S)
    kind_opts = re.findall(r'<option value="([^"]+)"',
                           kind_m.group(1)) if kind_m else []
    t.chk("kind select offers the fixed enum",
          kind_opts, ["MAIN", "GALLERY", "DETAIL", "PACKAGE"])

    project = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    upload_dir = os.path.join(project, "resource", "image", "upload")
    with open(os.path.join(project, "resource", "image", "user1.png"),
              "rb") as f:
        png = f.read()

    # create with a file -> row + stored upload
    st, _, _ = c.post_multipart(
        "/pos/product_images/create?product_id=" + pid
        + "&redirect=/pos/products",
        {"kind": "GALLERY", "name": "Suite picture"},
        {"image": ("suite.png", png, "image/png")})
    t.chk("picture create (multipart + file)", st, 302)
    pic_id = db_row("SELECT id FROM product_images "
                    "WHERE name = 'Suite picture'")[0]
    pic_img = db_row("SELECT image FROM product_images WHERE id = ?",
                     (pic_id,))[0]
    t.chk("picture saved with product + kind",
          db_row("SELECT product_id, kind FROM product_images "
                 "WHERE id = ?", (pic_id,)), (pid, "GALLERY"))
    t.chk("uploaded image URL stored",
          pic_img.startswith("/resource/image/upload/"), True)
    with open(os.path.join(TMP, "uploads.txt"), "a") as f:
        f.write(pic_img + "\n")

    # create without a file / with a garbage kind -> 400, no row
    st, _, _ = c.post_multipart(
        "/pos/product_images/create?product_id=" + pid
        + "&redirect=/pos/products",
        {"kind": "MAIN", "name": "no file picture"})
    t.chk("picture create without file 400", st, 400)
    t.chk("no-file create stored nothing",
          db_row("SELECT COUNT(*) FROM product_images "
                 "WHERE name = 'no file picture'")[0], 0)

    before_files = set(os.listdir(upload_dir))
    st, _, _ = c.post_multipart(
        "/pos/product_images/create?product_id=" + pid
        + "&redirect=/pos/products",
        {"kind": "WEIRD", "name": "bad kind picture"},
        {"image": ("bad.png", png, "image/png")})
    t.chk("picture create with unknown kind 400", st, 400)
    t.chk("bad-kind create stored nothing",
          db_row("SELECT COUNT(*) FROM product_images "
                 "WHERE name = 'bad kind picture'")[0], 0)
    # the shared extractor saves the file before validation runs (server-wide
    # SERVE_EXTRACT behavior) - record the orphan so run.sh cleans it up
    for orphan in sorted(set(os.listdir(upload_dir)) - before_files):
        with open(os.path.join(TMP, "uploads.txt"), "a") as f:
            f.write("/resource/image/upload/" + orphan + "\n")

    # edit without a new file keeps the stored image
    st, _, _ = c.post_multipart(
        f"/pos/product_images/{pic_id}/update?redirect=/pos/products",
        {"kind": "DETAIL", "image": "", "name": "Suite picture renamed",
         "sort_order": "3"})
    t.chk("picture edit without file", st, 302)
    t.chk("picture edit keeps kind/name/order",
          db_row("SELECT kind, name, sort_order FROM product_images "
                 "WHERE id = ?", (pic_id,)),
          ("DETAIL", "Suite picture renamed", 3))
    t.chk("picture edit keeps stored image",
          db_row("SELECT image FROM product_images WHERE id = ?",
                 (pic_id,)), (pic_img,))

    # soft-delete hides it from the tab, restore brings it back
    st, _, _ = c.post_urlencoded(
        f"/pos/product_images/{pic_id}/delete?redirect=/pos/products", {})
    t.chk("picture soft delete", st, 302)
    t.chk("picture deleted_at stamped",
          db_row("SELECT deleted_at FROM product_images WHERE id = ?",
                 (pic_id,))[0] is not None, True)
    st, body, _ = c.get("/pos/products")
    t.chk("deleted picture gone from tab",
          f'data-row-id="{pic_id}"' in body.decode(), False)
    st, _, _ = c.post_urlencoded(
        f"/pos/product_images/{pic_id}/restore?redirect=/pos/products", {})
    t.chk("picture restore", st, 302)
    t.chk("picture restored",
          db_row("SELECT deleted_at FROM product_images WHERE id = ?",
                 (pic_id,))[0] is None, True)

    # standalone child soft-delete hides the row; the restore route brings
    # it back (trash UI for children follows the parent ?deleted=1 view).
    st, _, _ = c.post_urlencoded(
        f"/pos/variants/{vid}/delete?redirect=/pos/products", {})
    t.chk("variant soft delete", st, 302)
    t.chk("variant deleted_at stamped",
          db_row("SELECT deleted_at FROM product_variants WHERE id = ?",
                 (vid,))[0] is not None, True)
    st, body, _ = c.get("/pos/products")
    t.chk("variant hidden from live child tab",
          f'data-row-id="{vid}"' not in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/variants/{vid}/restore?redirect=/pos/products")
    t.chk("variant restore route", st, 302)
    t.chk("variant restored (deleted_at NULL)",
          db_row("SELECT deleted_at FROM product_variants WHERE id = ?",
                 (vid,)),
          (None,))

    # ---- pagination window with volume -----------------------------------
    for i in range(25):
        db_exec("INSERT INTO products (name, sku, category_id, "
                "base_price_minor) VALUES (?, ?, ?, ?)",
                (f"Bulk {i}", f"BULK-{i}", kid, 100))
    st, b1html, _ = c.get("/pos/products")
    st, body, _ = c.get("/pos/products?page=2")
    html = body.decode()
    t.chk("products ?page=2", st, 200)
    # 50 seeded + 26 test-created = 76 -> page 2 = rows 21..40 (full 20).
    t.chk("page 2 window = 20 of 76 rows", len(re.findall(r'<tr class="(?:cat:)?hover:', html)), 20)
    t.chk("products pager present",
          'data-pg-container="mc-tbody"' in html, True)
    # Phase 10: seeded volume -> windows must be disjoint, clamped
    ids1 = set(re.findall(r'<tr class="hover:[^>]*data-row-id="([^"]+)"',
                          b1html.decode()))
    ids2 = set(re.findall(r'<tr class="hover:[^>]*data-row-id="([^"]+)"',
                          html))
    t.chk("page 1/2 rows disjoint", sorted(ids1 & ids2), [])
    st, b999, _ = c.get("/pos/products?page=999")
    n999 = len(re.findall(r'<tr class="hover:',
                          b999.decode()))
    t.chk("page=999 clamps (200, <= per_page rows)", (st, n999 <= 20),
          (200, True))
    t.chk("seeded products >= 50 (pagination volume)",
          db_row("SELECT COUNT(*) FROM products")[0] >= 50, True)

    st, body, _ = c.get("/pos/categories")
    html = body.decode()
    t.chk("category child pager totals 26", "26 record(s)" in html, True)
    t.chk("category child pager container",
          f'data-pg-container="mc-tbody-products-{kid}"' in html, True)

    # ---- cascade: product delete/restore stamps children -----------------
    st, _, _ = c.post_urlencoded(
        f"/pos/products/{pid}/delete?redirect=/pos/products", {})
    t.chk("product soft delete", st, 302)
    t.chk("cascade: variant + stock stamped",
          (db_row("SELECT deleted_at FROM product_variants WHERE id = ?",
                  (vid,))[0] is not None,
           db_row("SELECT deleted_at FROM inventory_stocks WHERE id = ?",
                  (sid,))[0] is not None),
          (True, True))
    st, body, _ = c.get("/pos/products?deleted=1")
    html = body.decode()
    t.chk("trash view shows deleted product",
          "Test Product XL" in html, True)
    t.chk("trash child rows tinted + restorable",
          ('md-row hover:bg-red-100' in html
           and 'data-md-op="restore"' in html), True)
    st, hdrs, _, _ = c.req_full(
        "POST",
        f"/pos/products/{pid}/restore?redirect=/pos/products?deleted=1")
    t.chk("product restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/products?deleted=1"))
    t.chk("cascade: variant + stock restored",
          (db_row("SELECT deleted_at FROM product_variants WHERE id = ?",
                  (vid,)),
           db_row("SELECT deleted_at FROM inventory_stocks WHERE id = ?",
                  (sid,))),
          ((None,), (None,)))

    # ---- Phase 5b: INVENTORY (/pos/stocks + stock_ledger) ----------------
    st, body, _ = c.get("/pos/stocks")
    html = body.decode()
    t.chk("stocks page", st, 200)
    t.chk("stocks th = product+org+variant+qty+range+actions", th_count(html), 7)
    t.chk("stocks shows 5a stock row",
          f'data-row-id="{sid}"' in html, True)

    # master create: variant None -> NULL (keeps 5a's variant stock row)
    st, _, _ = c.post_urlencoded(
        "/pos/stocks/create?redirect=/pos/stocks",
        {"product_id": pid, "org_unit_id": "pos-ou-1", "variant_id": "",
         "quantity_milli": "9000", "min_threshold_milli": "2000",
         "max_threshold_milli": "50000"})
    t.chk("stock create (master form)", st, 302)
    sid2 = db_row("SELECT id FROM inventory_stocks "
                  "WHERE product_id = ? AND variant_id IS NULL", (pid,))[0]
    t.chk("stock row db (master body values)",
          db_row("SELECT quantity_milli, min_threshold_milli, "
                 "max_threshold_milli FROM inventory_stocks "
                 "WHERE id = ?", (sid2,)),
          (9000, 2000, 50000))

    st, body, _ = c.get("/pos/stocks")
    html = body.decode()
    row, edit = row_and_edit(html, sid2)
    t.chk("stock row found", bool(row), True)
    t.chk("stock row FK labels",
          ("Test Product XL" in row and "Main Depot" in row), True)
    t.chk("edit prefills qty", int(edit_inputs(edit).get("quantity_milli")
                              or 0), 9000)
    t.chk("stock child tab (ledger)", 'data-tab="stock_ledger"' in html, True)
    # Append-only ledger: only the master (inventory_stocks) rows may offer
    # a delete form - the child carries no /delete route (no deleted_at).
    t.chk("stocks: ledger child renders no delete form",
          bool(re.search(r'data-md-scope="stock_ledger"[^>]*'
                         r'data-md-op="delete"', html, re.S)), False)

    st, _, _ = c.post_urlencoded(
        f"/pos/stocks/{sid2}/update?redirect=/pos/stocks",
        {"product_id": pid, "org_unit_id": "pos-ou-1", "variant_id": "",
         "quantity_milli": "7000", "min_threshold_milli": "2000",
         "max_threshold_milli": "50000"})
    t.chk("stock update", st, 302)
    t.chk("stock update saved",
          db_row("SELECT quantity_milli FROM inventory_stocks WHERE id = ?",
                 (sid2,)),
          (7000,))

    # ledger via child form (stock_id in the query string). qty_change is a
    # delta through the stock_move() funnel: balance_after is computed from
    # the live row (7000 + 5000), never taken from the form.
    st, _, _ = c.post_urlencoded(
        f"/pos/ledger/create?stock_id={sid2}&redirect=/pos/stocks",
        {"reference_type": "ADJUST", "reference_id": "",
         "qty_change_milli": "5000", "balance_after_milli": "5000"})
    t.chk("ledger create (child, fk via query)", st, 302)
    lid = db_row("SELECT id FROM stock_ledger "
                 "WHERE stock_id = ? AND reference_type = 'ADJUST' "
                 "AND qty_change_milli = 5000",
                 (sid2,))[0]
    t.chk("ledger row db (change/balance, note default)",
          db_row("SELECT qty_change_milli, balance_after_milli, note "
                 "FROM stock_ledger WHERE id = ?", (lid,)),
          (5000, 12000, None))
    t.chk("ledger move took the quantity with it",
          db_row("SELECT quantity_milli FROM inventory_stocks WHERE id = ?",
                 (sid2,)),
          (12000,))

    st, body, _ = c.get("/pos/stocks")
    html = body.decode()
    t.chk("ledger row in child tab", "ADJUST" in html, True)
    t.chk("ledger child thead = 4 cols + actions",
          child_thead(html, "stock_ledger"), 5)
    t.chk("ledger pager container",
          f'data-pg-container="mc-tbody-stock_ledger-{sid2}"' in html, True)

    # stock soft delete + restore (master-level trash view)
    st, _, _ = c.post_urlencoded(
        f"/pos/stocks/{sid2}/delete?redirect=/pos/stocks", {})
    t.chk("stock soft delete", st, 302)
    t.chk("stock deleted_at stamped",
          db_row("SELECT deleted_at FROM inventory_stocks WHERE id = ?",
                 (sid2,))[0] is not None, True)
    st, body, _ = c.get("/pos/stocks")
    t.chk("stock hidden from live list",
          f'data-row-id="{sid2}"' not in body.decode(), True)
    st, body, _ = c.get("/pos/stocks?deleted=1")
    t.chk("stock in trash view",
          f'data-row-id="{sid2}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/stocks/{sid2}/restore?redirect=/pos/stocks?deleted=1")
    t.chk("stock restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/stocks?deleted=1"))
    t.chk("stock restored",
          db_row("SELECT deleted_at FROM inventory_stocks WHERE id = ?",
                 (sid2,)),
          (None,))

    # ---- stock pagination window with volume -----------------------------
    for _ in range(25):
        db_exec("INSERT INTO inventory_stocks (org_unit_id, product_id, "
                "quantity_milli) VALUES (?, ?, ?)",
                ("pos-ou-1", pid, 1000))
    st, body, _ = c.get("/pos/stocks?page=2")
    html = body.decode()
    t.chk("stocks ?page=2", st, 200)
    # 50 seeded + 27 test-created = 77 -> page 2 = rows 21..40 (full 20).
    t.chk("stocks page 2 = 20 of 77 rows",
          len(re.findall(r'<tr class="(?:cat:)?hover:', html)), 20)
    t.chk("stocks pager present",
          'data-pg-container="mc-tbody"' in html, True)

    # ---- Phase 5c: SALES (/pos/orders, /pos/shifts, /pos/finance) --------
    # fixtures: a village + a staff member (orders.staff_id NOT NULL).
    # The geo hierarchy is seeded by 0009, so this points at a real
    # villages row (id 7426, Phnom Penh) instead of inventing a location.
    loc_id = db_row("SELECT id FROM villages WHERE id = '7426'")[0]
    user_id = db_row("SELECT id FROM users "
                     "WHERE id NOT IN (SELECT user_id FROM staff) "
                     "LIMIT 1")[0]
    db_exec("INSERT INTO staff (id, user_id, org_unit_id, staff_code) "
            "VALUES (?, ?, ?, ?)",
            ("pos-stf-1", user_id, "pos-ou-1", "POS-STF-1"))

    st, body, _ = c.get("/pos/orders")
    html = body.decode()
    t.chk("orders page", st, 200)
    t.chk("orders th = order+org+staff+customer+status+amounts+actions",
          th_count(html), 8)
    t.chk("orders seeded rows (0004 seed)",
          html.count('data-row-id="sd-ord-') >= 1, True)
    sm = re.search(r'name="order_status_dict_id"[^>]*>(.*?)</select>',
                   html, re.S)
    t.chk("status options scoped to ORDER_STATUS (fk_where)",
          sm.group(1).count("<option") if sm else -1, 7)

    st, _, _ = c.post_urlencoded(
        "/pos/orders/create?redirect=/pos/orders",
        {"order_number": "ORD-POS-1", "org_unit_id": "pos-ou-1",
         "staff_id": "pos-stf-1", "customer_id": "",
         "order_status_dict_id": "PAID", "subtotal_minor": "100",
         "discount_minor": "10", "tax_minor": "9",
         "total_amount_minor": "99"})
    t.chk("order create", st, 302)
    oid = db_row("SELECT id FROM orders WHERE order_number = ?",
                 ("ORD-POS-1",))[0]
    t.chk("order row db (incl. delivery_fee/shift defaults)",
          db_row("SELECT org_unit_id, staff_id, customer_id, subtotal_minor, "
                 "total_amount_minor, delivery_fee_minor, shift_id "
                 "FROM orders WHERE id = ?", (oid,)),
          ("pos-ou-1", "pos-stf-1", None, 100, 99, 0, None))

    st, body, _ = c.get("/pos/orders")
    html = body.decode()
    row, edit = row_and_edit(html, oid)
    t.chk("order row found", bool(row), True)
    t.chk("order row FK labels (org/staff code)",
          ("Main Depot" in row and "POS-STF-1" in row), True)
    status_label = db_row("SELECT label FROM dictionaries WHERE id = 'PAID'")[0]
    t.chk("status cell shows dict label + raw id",
          (status_label in row and "PAID" in row), True)
    t.chk("amounts cell = 5 stacked parts (incl total_amount)",
          len(re.findall(r'<span class="text-xs',
                         row.split("</td>")[6])), 5)

    st, _, _ = c.post_urlencoded(
        f"/pos/orders/{oid}/update?redirect=/pos/orders",
        {"order_number": "ORD-POS-1", "org_unit_id": "pos-ou-1",
         "staff_id": "pos-stf-1", "customer_id": "",
         "order_status_dict_id": "DELIVERED", "subtotal_minor": "100",
         "discount_minor": "10", "tax_minor": "9",
         "total_amount_minor": "105"})
    t.chk("order update", st, 302)
    t.chk("order update saved",
          db_row("SELECT order_status_dict_id, total_amount_minor FROM orders "
                 "WHERE id = ?", (oid,)),
          ("DELIVERED", 105))

    # ---- table search: ?q all columns / ?q_<col> dropdown + scoped -----
    dl_label = db_row("SELECT label FROM dictionaries "
                      "WHERE id = 'DELIVERED'")[0]
    st, body, _ = c.get("/pos/orders?q=" + urllib.parse.quote(dl_label))
    html = body.decode()
    n_dl = db_row("SELECT COUNT(*) FROM orders "
                  "WHERE order_status_dict_id = 'DELIVERED' "
                  "AND deleted_at IS NULL")[0]
    t.chk("search: FK label query (no scope) finds only DELIVERED orders",
          (html.count('id="md-m-orders-') == n_dl and n_dl >= 1), True)
    t.chk("search: status dropdown offers the DELIVERED label",
          (bool(re.search(r'<option value="' + re.escape(dl_label)
                          + r'"\s*>', html))), True)
    st, body, _ = c.get("/pos/orders?q_order_status_dict_id="
                        + urllib.parse.quote(dl_label))
    html = body.decode()
    t.chk("search: dropdown value filters and stays selected",
          (html.count('id="md-m-orders-') == n_dl
           and bool(re.search(r'<option value="' + re.escape(dl_label)
                              + r'"\s*selected\s*>', html))), True)
    st, body, _ = c.get("/pos/orders?live=1")
    live_html = body.decode()
    t.chk("orders has no Live tab; ?live=1 is the plain list + filter row",
          (st, "Plain list of live rows" not in live_html,
           "Data query" not in live_html,
           'data-md-qbox' in live_html),
          (200, True, True, True))
    st, body, _ = c.get("/pos/orders")
    html = body.decode()
    t.chk("orders: plain default, filter row, no add form, trash tab intact",
          ('data-trash-total' in html
           and 'data-md-qbox' in html
           and "Add Orders" not in html
           and "?deleted=1" in html), True)
    st, body, _ = c.get("/pos/products?q=SD-P-00")
    html = body.decode()
    n_sku = db_row("SELECT COUNT(*) FROM products "
                   "WHERE deleted_at IS NULL AND sku LIKE 'SD-P-00%'")[0]
    t.chk("data query: keyword narrows the products list",
          (html.count('id="md-m-products-') == n_sku and n_sku >= 1), True)
    st, body, _ = c.get("/pos/products?q=SD-P-0")
    html = body.decode()
    n_all = db_row("SELECT COUNT(*) FROM products "
                   "WHERE deleted_at IS NULL AND sku LIKE 'SD-P-0%'")[0]
    t.chk("data query: pager links keep the query",
          (html.count('id="md-m-products-') == 20 and n_all > 20
           and "q=SD-P-0" in html), True)
    st, body, _ = c.get("/pos/products?q=no-such-thing-zzz&qcol=name")
    t.chk("data query: scoped no-match shows the empty list",
          'No Products yet.' in body.decode(), True)
    st, body, _ = c.get("/pos/products?q=no-such-thing-zzz&qcol=not_a_col")
    t.chk("data query: unknown scope falls back to all columns",
          'No Products yet.' in body.decode(), True)

    # ---- order children: items, payments, deliveries ---------------------
    st, _, _ = c.post_urlencoded(
        f"/pos/order_items/create?order_id={oid}&redirect=/pos/orders",
        {"product_id": pid, "variant_id": "", "unit_price_minor": "1500",
         "qty_milli": "2000", "total_line_minor": "3000"})
    t.chk("order item create (child, fk via query)", st, 302)
    iid = db_row("SELECT id FROM order_items WHERE order_id = ?", (oid,))[0]
    t.chk("order item db (price/qty/total + computed defaults)",
          db_row("SELECT unit_price_minor, qty_milli, discount_minor, "
                 "tax_minor, total_line_minor, cogs_khr "
                 "FROM order_items WHERE id = ?", (iid,)),
          (1500, 2000, 0, 0, 3000, 0))

    st, _, _ = c.post_urlencoded(
        f"/pos/payments/create?order_id={oid}&redirect=/pos/orders",
        {"applied_minor": "99", "payment_status": "", "transaction_ref": "TX-1",
         "payment_method_dict_id": "CASH"})
    t.chk("payment create (blank status -> COMPLETED)", st, 302)
    pay_id = db_row("SELECT id FROM payments WHERE order_id = ?", (oid,))[0]
    t.chk("payment db",
          db_row("SELECT payment_status, payment_method_dict_id, applied_minor, "
                 "received_by_staff_id FROM payments WHERE id = ?",
                 (pay_id,)),
          ("COMPLETED", "CASH", 99, "pos-stf-1"))

    st, _, _ = c.post_urlencoded(
        f"/pos/deliveries/create?order_id={oid}&redirect=/pos/orders",
        {"recipient_name": "Chana", "recipient_phone": "012345678",
         "delivery_address": "St 123", "delivery_status": "delivered",
         "delivery_cost_khr": "3", "driver_staff_id": ""})
    t.chk("delivery create (UNIQUE one per order)", st, 302)
    did = db_row("SELECT id FROM deliveries WHERE order_id = ?", (oid,))[0]
    t.chk("delivery db (driver NULL, status, cost)",
          db_row("SELECT driver_staff_id, delivery_status, delivery_cost_khr, "
                 "dispatched_at FROM deliveries WHERE id = ?", (did,)),
          (None, "delivered", 3, None))
    st, _, _ = c.post_urlencoded(
        f"/pos/deliveries/create?order_id={oid}&redirect=/pos/orders",
        {"recipient_name": "Dup", "recipient_phone": "099",
         "delivery_address": "St 1", "delivery_status": "pending",
         "delivery_cost_khr": "0", "driver_staff_id": ""})
    t.chk("second delivery for same order rejected (UNIQUE, 409)", st, 409)

    st, body, _ = c.get("/pos/orders")
    html = body.decode()
    t.chk("order child tabs",
          ('data-tab="order_items"' in html
           and 'data-tab="payments"' in html
           and 'data-tab="deliveries"' in html), True)
    t.chk("child rows rendered",
          (f'data-row-id="{iid}"' in html and f'data-row-id="{pay_id}"' in html
           and f'data-row-id="{did}"' in html), True)
    for tab, want in (("order_items", 4), ("payments", 4), ("deliveries", 4)):
        t.chk(f"{tab} child thead = 3 cols + actions",
              child_thead(html, tab), want)

    # ---- order delete stamps only the order (Phase 1: the soft-delete
    # cascades to items/deliveries/payments were removed so financial
    # history is never hidden; payments has no deleted_at at all) ------
    st, _, _ = c.post_urlencoded(
        f"/pos/orders/{oid}/delete?redirect=/pos/orders", {})
    t.chk("order soft delete", st, 302)
    t.chk("order delete does not stamp children (cascade triggers gone)",
          (db_row("SELECT deleted_at FROM order_items WHERE id = ?",
                  (iid,))[0],
           db_row("SELECT deleted_at FROM deliveries WHERE id = ?",
                  (did,))[0],
           db_row("SELECT COUNT(*) FROM payments WHERE id = ?",
                  (pay_id,))[0]),
          (None, None, 1))
    st, body, _ = c.get("/pos/orders?deleted=1")
    html = body.decode()
    t.chk("trash shows the order",
          f'data-row-id="{oid}"' in html, True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/orders/{oid}/restore?redirect=/pos/orders?deleted=1")
    t.chk("order restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/orders?deleted=1"))
    t.chk("children untouched by order delete/restore",
          (db_row("SELECT deleted_at FROM order_items WHERE id = ?", (iid,)),
           db_row("SELECT deleted_at FROM deliveries WHERE id = ?", (did,)),
           db_row("SELECT COUNT(*) FROM payments WHERE id = ?", (pay_id,))[0]),
          ((None,), (None,), 1))

    # ---- /pos/shifts (master-only) ---------------------------------------
    st, body, _ = c.get("/pos/shifts")
    html = body.decode()
    t.chk("shifts page", st, 200)
    t.chk("shifts th = org+staff+status+cash+notes+actions", th_count(html), 7)
    t.chk("shifts seeded rows (0004 seed)",
          html.count('data-row-id="sd-shift-') >= 1, True)

    st, _, _ = c.post_urlencoded(
        "/pos/shifts/create?redirect=/pos/shifts",
        {"org_unit_id": "pos-ou-1", "staff_id": "pos-stf-1", "status": "",
         "opening_khr": "500", "opening_usd_cents": "",
         "notes": "morning"})
    t.chk("shift create (blank status -> OPEN)", st, 302)
    shid = db_row("SELECT id FROM pos_shifts WHERE notes = 'morning'")[0]
    t.chk("shift db (status default, opening float, opened_at default)",
          (db_row("SELECT status, opening_khr FROM pos_shifts "
                  "WHERE id = ?", (shid,)),
           db_row("SELECT opened_at FROM pos_shifts WHERE id = ?",
                  (shid,))[0] is not None),
          (("OPEN", 500), True))

    st, body, _ = c.get("/pos/shifts")
    row, edit = row_and_edit(body.decode(), shid)
    t.chk("shift row found", bool(row), True)
    t.chk("shift row contents (org/staff code/status)",
          ("Main Depot" in row and "POS-STF-1" in row
           and "OPEN" in row), True)
    t.chk("shift cash cell = 2 parts (opening khr + usd cents)",
          len(re.findall(r'<span class="text-xs',
                         row.split("</td>")[4])), 2)

    st, _, _ = c.post_urlencoded(
        f"/pos/shifts/{shid}/update?redirect=/pos/shifts",
        {"org_unit_id": "pos-ou-1", "staff_id": "pos-stf-1",
         "status": "SUBMITTED",
         "opening_khr": "500", "opening_usd_cents": "100",
         "notes": "morning"})
    t.chk("shift submit update", st, 302)
    t.chk("shift submit saved",
          db_row("SELECT status, opening_khr, opening_usd_cents "
                 "FROM pos_shifts WHERE id = ?", (shid,)),
          ("SUBMITTED", 500, 100))

    # Financial history: pos_shifts has no delete route (no deleted_at),
    # so the page must render no delete form to POST into a 404.
    st, body, _ = c.get("/pos/shifts")
    t.chk("shifts: no delete/restore forms (no soft-delete route)",
          (b'data-md-op="delete"' not in body
           and b'data-md-op="restore"' not in body), True)

    # ---- /pos/finance (read_only) ----------------------------------------
    # wiki/finance.md 4.3: SD.FINANCE moved off the manager onto the
    # SD-FINANCE role, so the manager session is now gated out and the
    # page is read from sd.staff9's finance session instead.
    st, body, _ = c.get("/pos/finance")
    t.chk("manager /pos/finance gated (SD.FINANCE moved off manager)",
          st, 403)
    t.chk("manager 403 names required perm", b"SD.FINANCE" in body, True)

    st, _ = c.login_as("sd.staff9", "posadmin1")
    t.chk("finance staff login redirects", st, 303)
    st, body, _ = c.get("/pos/finance")
    html = body.decode()
    t.chk("finance page (read_only)", st, 200)
    t.chk("finance th = org+entry+source+date+description+actions",
          th_count(html), 7)
    t.chk("finance seeded rows (0016 seed)",
          html.count('data-row-id="sd-je-') >= 1, True)
    t.chk("finance read_only: no write UI",
          ('data-md-op="create"' not in html
           and "master-edit-btn" not in html
           and 'data-md-op="delete"' not in html
           and 'data-md-op="restore"' not in html), True)
    t.chk("finance: write route not registered",
          c.req("POST", "/pos/finance/create",
                b"a=b", {"Content-Type": "application/x-www-form-urlencoded"})[0],
          404)
    t.chk("finance nav shows the Finance link",
          'href="/pos/finance"' in html, True)
    t.chk("finance staff cannot sell (no SD.SELL)",
          c.get("/pos/sale")[0], 403)

    # ---- Stage 5: finance workspace (wiki/finance.md 4.2) ---------------
    # Lines child tab: sd-je-sale's two posted lines render with their
    # account codes (md_fk_display resolves account_id -> account_code).
    t.chk("finance Lines child tab",
          ('data-tab="journal_lines"' in html and "Lines" in html), True)
    t.chk("finance Lines header (6 cols + actions)",
          child_thead(html, "journal_lines"), 7)
    m = re.search(r'id="mc-tbody-journal_lines-sd-je-sale"[^>]*>'
                  r"(.*?)</tbody>", html, re.S)
    lines_html = m.group(1) if m else ""
    t.chk("sd-je-sale drill-down = 2 line rows",
          lines_html.count('class="md-edit-row'), 2)
    t.chk("line rows show both accounts (1010 / 4010)",
          ("1010" in lines_html and "4010" in lines_html), True)
    t.chk("read_only: Lines tab has no add button",
          html.count('class="add-child-btn') == 0, True)
    t.chk("finance toolbar = 7 statements + periods",
          all(x in html for x in (
              'href="/reports/trial_balance.html"',
              'href="/reports/income_statement.html"',
              'href="/reports/balance_sheet.html"',
              'href="/reports/ar_aging.html"',
              'href="/reports/ap_aging.html"',
              'href="/reports/budget_vs_actual.html"',
              'href="/reports/payroll_run.html"',
              'href="/pos/finance/periods"')), True)

    # Fiscal period list + lock (Stage 5).
    st, body, _ = c.get("/pos/finance/periods")
    ph = body.decode()
    t.chk("periods page", st, 200)
    t.chk("periods header (6 cols)", th_count(ph), 6)
    t.chk("periods show the seeded months with lock forms",
          ph.count('action="/pos/finance/periods/FP-2026-') >= 10, True)
    t.chk("periods lock button (Khmer)", "ចាក់សោ" in ph, True)
    t.chk("periods link back to Finance", 'href="/pos/finance"' in ph, True)

    # A period holding a DRAFT entry cannot lock: friendly 400 page
    # (trg_fp_lock_guard would abort the UPDATE itself - see below).
    st, hdr, body, _ = c.req_full(
        "POST", "/pos/finance/periods/FP-2026-12/lock", b"",
        {"Content-Type": "application/x-www-form-urlencoded"})
    t.chk("lock FP-2026-12 (DRAFT sd-je-draft) -> 400", st, 400)
    t.chk("400 explains the DRAFT reason", b"DRAFT" in body, True)
    t.chk("failed lock did not change FP-2026-12",
          db_row("SELECT status FROM fiscal_periods "
                 "WHERE id='FP-2026-12'")[0], "OPEN")

    # FP-2026-06 has only POSTED entries -> locks for real.
    st, hdr, body, _ = c.req_full(
        "POST", "/pos/finance/periods/FP-2026-06/lock", b"",
        {"Content-Type": "application/x-www-form-urlencoded"})
    t.chk("lock FP-2026-06 -> 303 back to the list",
          (st, hdr.get("Location")), (303, "/pos/finance/periods"))
    t.chk("lock stamped locked_by/locked_at (sd.staff9)",
          db_row("SELECT status, locked_by FROM fiscal_periods "
                 "WHERE id='FP-2026-06'"), ("LOCKED", "sd-user-9"))
    st, body, _ = c.get("/pos/finance/periods")
    ph = body.decode()
    t.chk("locked period shows ចាក់សោ + locker",
          ("ចាក់សោ" in ph and "sd-user-9" in ph), True)
    t.chk("locked period has no lock button (status column only)",
          'action="/pos/finance/periods/FP-2026-06/lock"' not in ph, True)
    # re-lock is idempotent, not an error
    st, hdr, _, _ = c.req_full(
        "POST", "/pos/finance/periods/FP-2026-06/lock", b"",
        {"Content-Type": "application/x-www-form-urlencoded"})
    t.chk("re-lock of a locked period -> 303", st, 303)

    # journal_post (C): posting into a locked fiscal period aborts
    # (trg_je_validate_before_post moved to C in Phase 5). The finance
    # session has no sell rights, so switch to the manager and post a real
    # sale dated today; FP-2026-12 is the period covering it.
    st, _ = c.login_as("sd.staff1", "posadmin1")
    t.chk("manager login for the locked-period posting", st, 303)
    db_exec("INSERT INTO products (id, category_id, sku, name, "
            "base_currency, base_price_minor, cost_price_minor) "
            "VALUES ('t-prod-lock', (SELECT id FROM categories "
            "WHERE deleted_at IS NULL LIMIT 1), 'T-LOCK-001', "
            "'Lock test product', 'KHR', 1000, 0)")
    db_exec("INSERT INTO inventory_stocks (id, org_unit_id, product_id, "
            "quantity_milli) VALUES ('t-stock-lock', 'sd-ou-phm', "
            "'t-prod-lock', 5000)")
    db_exec("UPDATE fiscal_periods SET status = 'LOCKED', "
            "locked_by = 'sd-user-1' WHERE id = 'FP-2026-12'")
    try:
        st, sale_body, _ = c.post_urlencoded(
            "/pos/sale", {"line0_item": "t-prod-lock", "line0_qty": "1"})
        t.chk("locked period rejected the posting",
              (st, b"non-OPEN" in sale_body), (200, True))
        t.chk("locked-period sale rolled back (no order row)",
              db_row("SELECT COUNT(*) FROM order_items WHERE product_id = "
                     "'t-prod-lock'")[0], 0)
    finally:
        db_exec("UPDATE fiscal_periods SET status='OPEN', locked_by=NULL, "
                "locked_at=NULL WHERE id='FP-2026-12'")
        db_exec("DELETE FROM inventory_stocks WHERE id = 't-stock-lock'")
        db_exec("DELETE FROM products WHERE id = 't-prod-lock'")
        # unlock is deliberately unguarded (no unlock route): the test
        # restores OPEN with direct SQL, like the plan's 4.5 prescribes.
        db_exec("UPDATE fiscal_periods SET status='OPEN', locked_by=NULL, "
                "locked_at=NULL WHERE id='FP-2026-06'")
    t.chk("FP-2026-06 restored to OPEN",
          db_row("SELECT status, locked_by FROM fiscal_periods "
                 "WHERE id='FP-2026-06'"), ("OPEN", None))
    # back to the manager session for everything below (sales, shifts, ...)
    st, _ = c.login_as("sd.staff1", "posadmin1")
    t.chk("manager re-login for the rest of the suite", st, 303)

    # Seeder hygiene (wiki/finance.md 4.3): the seeded distribution is the
    # table the gate reads (auth_gate/sidebar/page handlers all join
    # role_permissions at runtime), so it must be duplicate-free and every
    # seeded SD.* code must be reachable by at least one live role.
    t.chk("role_permissions: no duplicate (role_id, permission_id)",
          db_row("SELECT COUNT(*) FROM (SELECT role_id, permission_id "
                 "FROM role_permissions WHERE deleted_at IS NULL "
                 "GROUP BY role_id, permission_id "
                 "HAVING COUNT(*) > 1)")[0], 0)
    t.chk("every seeded SD.* perm held by >=1 live role",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM permissions p "
                 "JOIN role_permissions rp ON rp.permission_id = p.id "
                 "JOIN roles r ON r.id = rp.role_id "
                 "WHERE p.perm_code LIKE 'SD.%' AND p.deleted_at IS NULL "
                 "AND r.deleted_at IS NULL AND rp.deleted_at IS NULL "
                 "AND p.id LIKE 'sd-perm-%'")[0], 10)
    # 0017_role_perm_cleanup: one role family (SD-* codes only) and every
    # seeded permission - SD.* and enterprise alike - reachable by at least
    # one live role. Before 0017 the 12 FIN_*/PAYROLL_*/EXP_* codes were
    # granted to nobody and a duplicate ROLE_* family sat in roles.
    t.chk("no orphan ROLE_* family rows remain (0017)",
          db_row("SELECT COUNT(*) FROM roles WHERE id LIKE 'ROLE_%'")[0], 0)
    t.chk("approval_rules point at sd-role-* family (0017)",
          db_row("SELECT COUNT(*) FROM approval_rules "
                 "WHERE required_role_id LIKE 'ROLE_%'")[0], 0)
    t.chk("every seeded permission held by >=1 live role (0017)",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM permissions p "
                 "JOIN role_permissions rp ON rp.permission_id = p.id "
                 "JOIN roles r ON r.id = rp.role_id "
                 "WHERE p.deleted_at IS NULL "
                 "AND r.deleted_at IS NULL AND rp.deleted_at IS NULL")[0],
          db_row("SELECT COUNT(*) FROM permissions "
                 "WHERE deleted_at IS NULL")[0])
    t.chk("manager holds shift-approve + expense-manager (0017)",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM role_permissions rp "
                 "JOIN roles r ON r.id = rp.role_id "
                 "JOIN permissions p ON p.id = rp.permission_id "
                 "WHERE r.role_code = 'SD-MANAGER' "
                 "AND p.perm_code IN ('POS_SHIFT_APPROVE', "
                 "'EXP_APPROVE_MANAGER')")[0], 2)
    t.chk("finance holds its 6 enterprise grants (0017)",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM role_permissions rp "
                 "JOIN roles r ON r.id = rp.role_id "
                 "JOIN permissions p ON p.id = rp.permission_id "
                 "WHERE r.role_code = 'SD-FINANCE' AND p.perm_code IN "
                 "('FIN_GL_POST', 'FIN_PERIOD_LOCK', 'FIN_BANK_RECON', "
                 "'FIN_BILL_PAY', 'PAYROLL_CREATE', "
                 "'EXP_APPROVE_FINANCE')")[0], 6)
    t.chk("owner holds its 4 approval grants (0017)",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM role_permissions rp "
                 "JOIN roles r ON r.id = rp.role_id "
                 "JOIN permissions p ON p.id = rp.permission_id "
                 "WHERE r.role_code = 'SD-OWNER' AND p.perm_code IN "
                 "('FIN_BILL_APPROVE', 'PAYROLL_APPROVE', "
                 "'EXP_APPROVE_EXEC', 'FIN_INVESTOR_MANAGE')")[0], 4)

    # ---- Stage 3: sidebar <-> route rule <-> permissions table agree -----
    # The nav's prem strings and auth.c's perm_rules are two hardcoded
    # copies of the same contract; when they drift (a nav prem with no
    # rule, a rule naming a permission nobody seeded) the gate and the
    # sidebar disagree - a visible dead link or an invisible open route.
    project = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    with open(os.path.join(project, "display", "component", "sidebar.h.tt"),
              encoding="utf-8") as f:
        nav_src = f.read()
    with open(os.path.join(project, "src", "auth", "auth.c"),
              encoding="utf-8") as f:
        auth_src = f.read()
    nav_items = re.findall(
        r'nav_items_add\(&new_navs,\s*[^,]+,\s*"([^"]+)",\s*"[^"]+",\s*'
        r'("[^"]*"|NULL)', nav_src)
    nav_prem_paths = [(p, q[1:-1]) for p, q in
                      ((m.group(1), m.group(2)) for m in re.finditer(
                          r'nav_items_add\(&new_navs,\s*[^,]+,\s*"([^"]+)",'
                          r'\s*"[^"]+",\s*("[^"]*"|NULL)', nav_src))
                      if q != "NULL"]
    rule_pairs = re.findall(r'\{\s*"(/[^"]+)",\s*"([^"]+)"\s*\}', auth_src)
    t.chk("sidebar has nav items to check", len(nav_items) >= 30, True)
    t.chk("perm_rules table parsed", len(rule_pairs) >= 25, True)

    def rule_for(path):
        for pre, perm in rule_pairs:
            if path == pre or path.startswith(pre + "/"):
                return perm
        return None

    # every /pos nav prem must be backed by a rule with the SAME code
    mismatched = [f"{p}:{q}" for p, q in nav_prem_paths
                  if p.startswith("/pos/") and rule_for(p) != q]
    t.chk("every /pos nav prem matches its route rule", mismatched, [])
    # every prem named anywhere (nav or rules) exists in permissions
    named = {q for _, q in nav_prem_paths} | {p for _, p in rule_pairs}
    missing = sorted(code for code in named
                     if not db_row("SELECT COUNT(*) FROM permissions "
                                   "WHERE perm_code = ? AND deleted_at IS NULL",
                                   (code,))[0])
    t.chk("every named permission is seeded", missing, [])
    t.chk("manager no longer holds SD.FINANCE",
          db_row("SELECT COUNT(*) FROM role_permissions rp "
                 "JOIN roles r ON r.id = rp.role_id "
                 "JOIN permissions p ON p.id = rp.permission_id "
                 "WHERE r.role_code = 'SD-MANAGER' "
                 "AND p.perm_code = 'SD.FINANCE'")[0], 0)
    t.chk("SD-FINANCE role holds FINANCE + REPORT.VIEW",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM role_permissions rp "
                 "JOIN roles r ON r.id = rp.role_id "
                 "JOIN permissions p ON p.id = rp.permission_id "
                 "WHERE r.role_code = 'SD-FINANCE' "
                 "AND p.perm_code IN ('SD.FINANCE', 'SD.REPORT.VIEW')")[0],
          2)
    t.chk("SD-OWNER role holds FINANCE + REPORT + AUDIT",
          db_row("SELECT COUNT(DISTINCT p.perm_code) FROM role_permissions rp "
                 "JOIN roles r ON r.id = rp.role_id "
                 "JOIN permissions p ON p.id = rp.permission_id "
                 "WHERE r.role_code = 'SD-OWNER' "
                 "AND p.perm_code IN ('SD.FINANCE', 'SD.REPORT.VIEW', "
                 "'SD.AUDIT')")[0], 3)

    # ---- Stage 6: dashboard queue + deep links + kind 4 (wiki/finance.md 4.4)
    # Manager center: the single attention line became a queue of rows,
    # each a deep link into a pre-filtered MD page (flag mechanism in
    # master_child.c), each count matching direct SQL.
    st, body, _ = c.get("/dashboard")
    dash = body.decode()
    t.chk("manager dashboard = queue center", st, 200)
    qrows = re.findall(
        r'href="(/(?:pos|reports)[^"]+)"\s+class="flex items-center '
        r'justify-between gap-2 border-l-2', dash)
    t.chk("manager queue = 5 deep-linked rows (DRAFT gated out)",
          len(qrows), 5)
    t.chk("manager queue hrefs = the five flag pages", sorted(qrows),
          sorted(["/pos/stocks?below_min=1", "/pos/stocks?out=1",
                  "/pos/shifts?status=SUBMITTED",
                  "/pos/deliveries?status=pending",
                  "/pos/alerts?unread=1"]))
    t.chk("manager queue rows all answer 200",
          all(c.get(h)[0] == 200 for h in qrows), True)

    def qcount(label):
        m = re.search(re.escape(label) + r".*?(\d+)\s*&rarr;", dash, re.S)
        return int(m.group(1)) if m else None

    def md_rows(path):
        st2, b2, _ = c.get(path)
        if st2 != 200:
            return (st2, None)
        # master rows only: child rows (journal_lines, stock_ledger) carry
        # data-row-id too and render whenever their table has rows.
        return (st2, len(re.findall(
            r'<tr class="cat:hover:bg-gray-300"\s+'
            r'data-row-id="', b2.decode())))

    t.chk("queue low count == SQL",
          qcount("Products at/below minimum"),
          db_row("SELECT COUNT(*) FROM inventory_stocks WHERE "
                 "deleted_at IS NULL AND "
                 "quantity_milli <= min_threshold_milli")[0])
    t.chk("queue out count == SQL",
          qcount("Products out of stock"),
          db_row("SELECT COUNT(*) FROM inventory_stocks WHERE "
                 "deleted_at IS NULL AND quantity_milli <= 0")[0])
    t.chk("queue submitted-shift count == SQL",
          qcount("Shifts awaiting approval"),
          db_row("SELECT COUNT(*) FROM pos_shifts "
                 "WHERE status = 'SUBMITTED'")[0])
    t.chk("queue pending-delivery count == SQL",
          qcount("Deliveries pending"),
          db_row("SELECT COUNT(*) FROM deliveries WHERE "
                 "deleted_at IS NULL AND delivery_status = 'pending'")[0])
    t.chk("queue unseen-alert count == SQL",
          qcount("Alerts unseen"),
          db_row("SELECT COUNT(*) FROM system_alerts WHERE "
                 "deleted_at IS NULL AND is_seen = 0")[0])

    t.chk("manager stock widgets (links into 4.1 reports)",
          all(x in dash for x in
              ("FIFO stock value", "Reorder list", "Shrinkage (this month)")),
          True)
    t.chk("manager KPI hrefs", all(x in dash for x in (
          'href="/reports/sales_summary.html"',
          'href="/reports/daily_orders.html"',
          'href="/pos/stocks?below_min=1"', 'href="/pos/shifts"')), True)

    # The flag filters actually filter: row counts vs the same SQL the
    # queue used (pages paginate at 20, hence the min()).
    n_low = db_row("SELECT COUNT(*) FROM inventory_stocks WHERE "
                   "deleted_at IS NULL AND "
                   "quantity_milli <= min_threshold_milli")[0]
    t.chk("?below_min=1 filters the stock list",
          md_rows("/pos/stocks?below_min=1"), (200, min(n_low, 20)))
    n_out = db_row("SELECT COUNT(*) FROM inventory_stocks WHERE "
                   "deleted_at IS NULL AND quantity_milli <= 0")[0]
    t.chk("?out=1 filters the stock list",
          md_rows("/pos/stocks?out=1"), (200, min(n_out, 20)))
    n_sub = db_row("SELECT COUNT(*) FROM pos_shifts "
                   "WHERE status = 'SUBMITTED'")[0]
    t.chk("?status=SUBMITTED filters the shift list",
          md_rows("/pos/shifts?status=SUBMITTED"), (200, min(n_sub, 20)))
    n_pend = db_row("SELECT COUNT(*) FROM deliveries WHERE "
                    "deleted_at IS NULL AND delivery_status = 'pending'")[0]
    t.chk("?status=pending filters the delivery list",
          md_rows("/pos/deliveries?status=pending"), (200, min(n_pend, 20)))
    n_unr = db_row("SELECT COUNT(*) FROM system_alerts WHERE "
                   "deleted_at IS NULL AND is_seen = 0")[0]
    t.chk("?unread=1 filters the alert list",
          md_rows("/pos/alerts?unread=1"), (200, min(n_unr, 20)))
    # A hostile {v} value fails the charset check: the filter is dropped,
    # never interpolated - the page still renders (200).
    t.chk("hostile flag value never reaches SQL",
          c.get("/pos/shifts?status=SUBMITTED'%20OR%201%3D1--")[0], 200)
    t.chk("manager DRAFT deep link gated (no SD.FINANCE)",
          c.get("/pos/finance?status=DRAFT")[0], 403)

    # Finance/Owner workspace (kind 4): cash in both drawer currencies,
    # the DRAFT backlog, AP/AR due this week, the balance chip, the
    # current period + budget burn - every KPI a working link.
    st, _ = c.login_as("sd.staff9", "posadmin1")
    t.chk("finance re-login for kind 4", st, 303)
    st, body, _ = c.get("/dashboard")
    fin = body.decode()
    t.chk("finance kind-4 dashboard", st, 200)
    t.chk("finance workspace center", "Finance workspace" in fin, True)
    t.chk("finance KPI strip", all(x in fin for x in (
          "Cash (KHR)", "Cash (USD)", "DRAFT entries", "AR due (7d)",
          "AP due (7d)", "Trial balance")), True)
    t.chk("finance queue has the DRAFT row",
          "Journal entries in DRAFT" in fin, True)
    t.chk("finance queue drops stock rows (no SD.STOCK.ADJUST)",
          "Products at/below minimum" not in fin, True)
    t.chk("finance sees revenue/spending chart",
          "Revenue vs spending" in fin, True)
    t.chk("finance period card + budget burn",
          ("Fiscal period" in fin and "Budget burn" in fin), True)
    fin_hrefs = sorted(set(re.findall(
        r'href="(/(?:pos|reports)[^"]+)"', fin)))
    t.chk("every finance dashboard href answers 200",
          all(c.get(h)[0] == 200 for h in fin_hrefs), True)
    # KPI values come from live SQL, not decoration.
    cash_khr = db_row("SELECT COALESCE(SUM(CASE WHEN l.entry_type='DEBIT' "
                      "THEN l.amount_minor ELSE -l.amount_minor END),0) "
                      "FROM journal_lines l JOIN journal_entries e "
                      "ON e.id = l.journal_entry_id "
                      "WHERE e.status='POSTED' "
                      "AND l.account_id='COA_1010'")[0]
    m = re.search(r"Cash \(KHR\).*?>([\d,]+) KHR<", fin, re.S)
    t.chk("cash KPI == ledger SQL",
          bool(m) and int(m.group(1).replace(",", "")) == cash_khr, True)
    drafts = db_row("SELECT COUNT(*) FROM journal_entries "
                    "WHERE status='DRAFT'")[0]
    m = re.search(r"DRAFT entries.*?>(\d+)<", fin, re.S)
    t.chk("DRAFT KPI == SQL", bool(m) and int(m.group(1)) == drafts, True)
    t.chk("finance DRAFT deep link filters the journal list",
          md_rows("/pos/finance?status=DRAFT"), (200, min(drafts, 20)))

    st, _ = c.login_as("sd.staff10", "posadmin1")
    t.chk("owner re-login for kind 4", st, 303)
    st, body, _ = c.get("/dashboard")
    own = body.decode()
    t.chk("owner = owner workspace", "Owner workspace" in own, True)
    # 0019 grants the owner role SD.STOCK.ADJUST (the second pair of
    # hands for maker/checker CSV imports), so - unlike the finance role
    # above - the owner dashboard now carries the stock cards too.
    t.chk("owner queue = DRAFT + alerts + stock (0019 SD.STOCK.ADJUST)",
          ("Journal entries in DRAFT" in own and "Alerts unseen" in own
           and "Products out of stock" in own), True)

    # back to the manager session for everything below (sales, shifts, ...)
    st, _ = c.login_as("sd.staff1", "posadmin1")
    t.chk("manager re-login after Stage 6", st, 303)

    # ---- Stage 7: GRN receive page ships dev-env only (wiki/finance.md 4.2)
    # The suite server runs WITHOUT WEBC_DEV: neither route may exist and
    # the nav entry must not render - the production shape. The dev-on
    # behaviour (receiving -> GRN -> FIFO lot -> consolidated journal) is
    # covered by the standalone Stage 7 smoke in the dev log.
    t.chk("GET /pos/receive 404 without WEBC_DEV",
          c.get("/pos/receive")[0], 404)
    t.chk("POST /pos/receive/<id>/confirm 404 without WEBC_DEV",
          c.req_full("POST", "/pos/receive/PO-NOPE/confirm", b"",
                     {"Content-Type": "application/x-www-form-urlencoded"})
          [0], 404)
    st, body, _ = c.get("/dashboard")
    t.chk("manager nav has no Receive entry (dev flag off)",
          'href="/pos/receive"' not in body.decode(), True)

    # ---- Phase 2 Stage C: FIFO lots + journal posting + SoD (0016) -------
    # Two dedicated products (ids sort after sd-*, so the shop's product
    # picker never takes them) with their own stock rows.
    cat = db_row("SELECT id FROM categories WHERE deleted_at IS NULL "
                 "ORDER BY id LIMIT 1")[0]
    db_exec("INSERT INTO products (id, category_id, sku, name, "
            "base_currency, base_price_minor, cost_price_minor) "
            "VALUES (?, ?, 'T-FIFO-001', 'FIFO test product', "
            "'KHR', 5000, 1000)", ("t-prod-fifo", cat))
    db_exec("INSERT INTO inventory_stocks (id, org_unit_id, product_id, "
            "quantity_milli) VALUES ('t-stock-fifo', 'sd-ou-phm', "
            "'t-prod-fifo', 20000)")
    # Two cost lots: 3 units @ 1000 KHR, then 3 units @ 2000 KHR.
    db_exec("INSERT INTO stock_cost_lots (id, org_unit_id, product_id, "
            "source_type, qty_received_milli, qty_remaining_milli, "
            "unit_cost_khr) VALUES ('t-lot-a', 'sd-ou-phm', 't-prod-fifo', "
            "'OPENING', 3000, 3000, 1000)")
    db_exec("INSERT INTO stock_cost_lots (id, org_unit_id, product_id, "
            "source_type, qty_received_milli, qty_remaining_milli, "
            "unit_cost_khr) VALUES ('t-lot-b', 'sd-ou-phm', 't-prod-fifo', "
            "'OPENING', 3000, 3000, 2000)")

    # Selling 5 units spans both lots: 3 @ 1000 + 2 @ 2000 = 7000 KHR.
    st, _, _ = c.post_urlencoded("/pos/sale",
                                 {"line0_item": "t-prod-fifo",
                                  "line0_qty": "5"})
    t.chk("FIFO sale accepted", st, 303)
    frow = db_row("SELECT o.id, o.total_amount_minor, oi.cogs_khr "
                  "FROM order_items oi JOIN orders o ON o.id = oi.order_id "
                  "WHERE oi.product_id = 't-prod-fifo' "
                  "ORDER BY oi.id DESC LIMIT 1")
    fifo_oid, fifo_total, line_cogs = frow
    t.chk("FIFO line cogs = 3x1000 + 2x2000", line_cogs, 7000)
    t.chk("FIFO lots split 3000/2000 across two allocations",
          db_row("SELECT COUNT(*), COALESCE(SUM(a.qty_milli), 0), "
                 "COALESCE(SUM(a.total_cost_khr), 0) "
                 "FROM stock_lot_allocations a "
                 "JOIN stock_ledger l ON l.id = a.stock_ledger_id "
                 "WHERE l.reference_id = ?", (fifo_oid,)),
          (2, 5000, 7000))
    t.chk("lot A fully consumed",
          db_row("SELECT qty_remaining_milli FROM stock_cost_lots "
                 "WHERE id = 't-lot-a'")[0], 0)
    t.chk("lot B keeps 1 unit",
          db_row("SELECT qty_remaining_milli FROM stock_cost_lots "
                 "WHERE id = 't-lot-b'")[0], 1000)
    t.chk("stock row down by 5 units",
          db_row("SELECT quantity_milli FROM inventory_stocks "
                 "WHERE id = 't-stock-fifo'")[0], 15000)
    t.chk("ledger COGS total -7000",
          db_row("SELECT COALESCE(SUM(total_cost_khr), 0) "
                 "FROM stock_ledger WHERE reference_id = ? "
                 "AND reference_type = 'ORDER'", (fifo_oid,))[0], -7000)

    # The sale posts one balanced POS_SALE journal entry in the same txn.
    je = db_row("SELECT id, status, period_id, entry_no "
                "FROM journal_entries WHERE source_id = ?", (fifo_oid,))
    t.chk("sale journal entry exists", je is not None, True)
    t.chk("sale journal POSTED", je[1], "POSTED")
    t.chk("sale journal in OPEN period FP-2026-12", je[2], "FP-2026-12")
    t.chk("entry_no JE-YYYY-NNNN", bool(re.match(r"JE-2026-\d{4}$", je[3])),
          True)
    jsum = db_row("SELECT "
                  "COALESCE(SUM(CASE WHEN entry_type = 'DEBIT' "
                  "THEN base_amount_khr ELSE 0 END), 0), "
                  "COALESCE(SUM(CASE WHEN entry_type = 'CREDIT' "
                  "THEN base_amount_khr ELSE 0 END), 0), COUNT(*) "
                  "FROM journal_lines WHERE journal_entry_id = ?", (je[0],))
    t.chk("journal debits == credits > 0",
          (jsum[0] == jsum[1] and jsum[0] > 0), True)
    t.chk("journal has 4 lines (cash, revenue, COGS, inventory)",
          jsum[2], 4)
    t.chk("journal cash debit = order total",
          db_row("SELECT base_amount_khr FROM journal_lines "
                 "WHERE journal_entry_id = ? AND account_id = 'COA_1010' "
                 "AND entry_type = 'DEBIT'", (je[0],))[0], fifo_total)
    t.chk("journal FIFO COGS debit = 7000",
          db_row("SELECT base_amount_khr FROM journal_lines "
                 "WHERE journal_entry_id = ? AND account_id = 'COA_5010'",
                 (je[0],))[0], 7000)
    t.chk("journal inventory credit = 7000",
          db_row("SELECT base_amount_khr FROM journal_lines "
                 "WHERE journal_entry_id = ? AND account_id = 'COA_1200' "
                 "AND entry_type = 'CREDIT'", (je[0],))[0], 7000)

    # USD->KHR rounding: 3 cents x 400000 + 5000, / 10000 = 120 KHR.
    db_exec("INSERT INTO products (id, category_id, sku, name, "
            "base_currency, base_price_minor, cost_price_minor) "
            "VALUES (?, ?, 'T-USD-001', 'USD test product', "
            "'USD', 3, 0)", ("t-prod-usd", cat))
    db_exec("INSERT INTO inventory_stocks (id, org_unit_id, product_id, "
            "quantity_milli) VALUES ('t-stock-usd', 'sd-ou-phm', "
            "'t-prod-usd', 5000)")
    st, _, _ = c.post_urlencoded("/pos/sale",
                                 {"line0_item": "t-prod-usd",
                                  "line0_qty": "1"})
    t.chk("USD sale accepted", st, 303)
    urow = db_row("SELECT o.id, o.base_total_khr, o.fx_rate_x100 "
                  "FROM order_items oi JOIN orders o ON o.id = oi.order_id "
                  "WHERE oi.product_id = 't-prod-usd' "
                  "ORDER BY oi.id DESC LIMIT 1")
    t.chk("USD base_total_khr = (3*400000+5000)/10000 = 120",
          urow[1], 120)
    t.chk("USD order fx_rate_x100 = 400000", urow[2], 400000)
    t.chk("USD payment base_amount_khr = 120",
          db_row("SELECT base_amount_khr FROM payments WHERE order_id = ?",
                 (urow[0],))[0], 120)
    uje = db_row("SELECT status FROM journal_entries WHERE source_id = ?",
                 (urow[0],))
    t.chk("USD sale journal POSTED", uje[0] if uje else None, "POSTED")

    # SoD (trg_pos_shifts_sod + the C mirror): the reviewer cannot be the
    # shift's own cashier.
    st, _, _ = c.post_urlencoded(
        "/pos/shifts/sd-shift-1/update?redirect=/pos/shifts",
        {"org_unit_id": "sd-ou-phm", "status": "APPROVED"})
    t.chk("SoD: self-approval rejected", st, 500)
    t.chk("SoD: own shift untouched",
          db_row("SELECT status, reviewed_by_staff_id "
                 "FROM pos_shifts WHERE id = 'sd-shift-1'"),
          ("LOCKED", None))
    st, _, _ = c.post_urlencoded(
        "/pos/shifts/sd-shift-2/update?redirect=/pos/shifts",
        {"org_unit_id": "sd-ou-phm", "status": "APPROVED"})
    t.chk("SoD: approving another cashier's shift passes", st, 302)
    t.chk("SoD: reviewer stamped on approval",
          db_row("SELECT status, reviewed_by_staff_id "
                 "FROM pos_shifts WHERE id = 'sd-shift-2'"),
          ("APPROVED", "sd-stf-1"))
    db_exec("UPDATE pos_shifts SET status = 'OPEN', "
            "reviewed_by_staff_id = NULL WHERE id = 'sd-shift-2'")

    # journal_post (C) rejects an entry whose debits do not balance and
    # exceed zero (trg_je_validate_before_post moved to C in Phase 5). A
    # zero-priced product makes the sale's journal lines 0, so the C check
    # aborts the whole posting and the sale rolls back.
    db_exec("INSERT INTO products (id, category_id, sku, name, "
            "base_currency, base_price_minor, cost_price_minor) "
            "VALUES ('t-prod-zero', ?, 'T-ZERO-001', 'Zero price product', "
            "'KHR', 0, 0)", (cat,))
    db_exec("INSERT INTO inventory_stocks (id, org_unit_id, product_id, "
            "quantity_milli) VALUES ('t-stock-zero', 'sd-ou-phm', "
            "'t-prod-zero', 5000)")
    st, sale_body, _ = c.post_urlencoded(
        "/pos/sale", {"line0_item": "t-prod-zero", "line0_qty": "1"})
    t.chk("unbalanced journal post aborts",
          (st, b"balance" in sale_body), (200, True))
    t.chk("zero-price sale rolled back (no order row)",
          db_row("SELECT COUNT(*) FROM order_items WHERE product_id = "
                 "'t-prod-zero'")[0], 0)
    db_exec("DELETE FROM inventory_stocks WHERE id = 't-stock-zero'")
    db_exec("DELETE FROM products WHERE id = 't-prod-zero'")

    # Locked fiscal period: journal_post (C) aborts a posting dated inside
    # a locked period (trg_je_validate_before_post moved to C in Phase 5).
    # The sale posts with today's date, so lock FP-2026-12 (the period
    # covering it) and try to sell into it.
    db_exec("UPDATE fiscal_periods SET status = 'LOCKED', "
            "locked_by = 'sd-user-1' WHERE id = 'FP-2026-12'")
    try:
        n_before = db_row("SELECT COUNT(*) FROM journal_entries")[0]
        st, sale_body, _ = c.post_urlencoded(
            "/pos/sale", {"line0_item": "t-prod-usd", "line0_qty": "1"})
        t.chk("locked-period journal post aborts",
              (st, b"non-OPEN" in sale_body), (200, True))
        t.chk("locked-period sale wrote no journal row",
              db_row("SELECT COUNT(*) FROM journal_entries")[0], n_before)
    finally:
        db_exec("UPDATE fiscal_periods SET status = 'OPEN', locked_by = NULL "
                "WHERE id = 'FP-2026-12'")

    # ---- Phase 5d: PARTY (/pos/customers, /pos/users+, /pos/staff, /pos/org)
    st, body, _ = c.get("/pos/customers")
    html = body.decode()
    t.chk("customers page", st, 200)
    t.chk("customers th = tier+points+since+actions", th_count(html), 5)
    t.chk("customers seeded rows (0004 seed)",
          html.count('data-row-id="sd-cus-') >= 1, True)
    cm = re.search(r'name="customer_type_dict_id"[^>]*>(.*?)</select>',
                   html, re.S)
    t.chk("tier options scoped to CUSTOMER_TYPE (fk_where)",
          cm.group(1).count("<option") if cm else -1, 4)

    st, _, _ = c.post_urlencoded(
        "/pos/customers/create?redirect=/pos/customers",
        {"customer_type_dict_id": "TIER_2", "loyalty_points": "250"})
    t.chk("customer create", st, 302)
    cid = db_row("SELECT id FROM customers WHERE loyalty_points = 250")[0]
    t.chk("customer row db (tier/points)",
          db_row("SELECT customer_type_dict_id, loyalty_points "
                 "FROM customers WHERE id = ?", (cid,)),
          ("TIER_2", 250))

    st, body, _ = c.get("/pos/customers")
    html = body.decode()
    row, edit = row_and_edit(html, cid)
    tier_label = db_row("SELECT label FROM dictionaries WHERE id = 'TIER_2'")[0]
    t.chk("customer row shows tier label + points",
          (bool(row) and tier_label in row and "250" in row), True)
    t.chk("customer child tabs (users/activity)",
          ('data-tab="users"' in html
           and 'data-tab="customer_interactions"' in html), True)

    # user child under the customer (fk via query)
    st, _, _ = c.post_urlencoded(
        f"/pos/users/create?customer_id={cid}&redirect=/pos/customers",
        {"first_name": "Chanthou", "last_name": "",
         "username": "chanthou1",
         "email": "chanthou1@example.com", "phone": "0990000123",
         "profile_pic": "", "created_at": ""})
    t.chk("user child create under customer", st, 302)
    uid5d = db_row("SELECT id FROM users WHERE username = 'chanthou1'")[0]
    t.chk("user child db (customer from query, phone from body, org null)",
          db_row("SELECT customer_id, phone, org_unit_id FROM users "
                 "WHERE id = ?", (uid5d,)),
          (cid, "0990000123", None))
    st, body, _ = c.get("/pos/customers")
    html = body.decode()
    t.chk("user child row under customer",
          f'data-row-id="{uid5d}"' in html, True)

    # interaction child under the customer (0014: typed kind + flags +
    # customer_interaction_kinds edge row)
    st, _, _ = c.post_urlencoded(
        f"/pos/customer_interactions/create?customer_id={cid}"
        "&redirect=/pos/customers",
        {"user_id": uid5d, "kind": "0",
         "raw_payload": '{"score":5}'})
    t.chk("interaction create (child)", st, 302)
    itc5d = db_row("SELECT id FROM customer_interactions "
                   "WHERE customer_id = ? AND kind = 0",
                   (cid,))[0]
    t.chk("interaction db (user, kind, flags, payload)",
          db_row("SELECT user_id, kind, flags, raw_payload "
                 "FROM customer_interactions WHERE id = ?", (itc5d,)),
          (uid5d, 0, 0, '{"score":5}'))
    t.chk("interaction edge row (kind 0)",
          db_row("SELECT kind FROM customer_interaction_kinds "
                 "WHERE interaction_id = ?", (itc5d,)), (0,))
    st, body, _ = c.get("/pos/customers")
    html = body.decode()
    t.chk("interaction row under customer",
          f'data-row-id="{itc5d}"' in html, True)
    t.chk("interaction child thead = user+event+blame cells + actions",
          child_thead(html, "customer_interactions"), 6)

    # ---- /pos/users: Roles + Activity children (staff is master-only) --
    st, body, _ = c.get("/pos/users")
    html = body.decode()
    t.chk("users page children (Roles + Activity - staff is a master table)",
          ('data-tab="user_roles"' in html and
           'data-tab="customer_interactions"' in html and
           'data-tab="staff"' not in html),
          True)

    db_exec("INSERT INTO roles (id, org_unit_id, role_code, role_name) "
            "VALUES (?, ?, ?, ?)",
            ("pos-role-5d", "pos-ou-1", "POS-ROLE-5D", "Cashier 5D"))
    st, _, _ = c.post_urlencoded(
        f"/pos/user_roles/create?user_id={uid5d}&redirect=/pos/users",
        {"role_id": "pos-role-5d", "created_at": ""})
    t.chk("user_role child create (fk via query)", st, 302)
    url5d = db_row("SELECT id FROM user_roles "
                   "WHERE user_id = ? AND role_id = ?",
                   (uid5d, "pos-role-5d"))[0]
    t.chk("user_role link row (live)",
          db_row("SELECT deleted_at FROM user_roles WHERE id = ?", (url5d,)),
          (None,))
    st, body, _ = c.get("/pos/users")
    html = body.decode()
    t.chk("role link row under user",
          (f'data-row-id="{url5d}"' in html and "Cashier 5D" in html), True)
    t.chk("user_roles child thead = role+linked + actions",
          child_thead(html, "user_roles"), 3)

    # staff no longer appears as a child of a user (master-only Phase 13);
    # the create still works as a standalone /pos/staff POST with user in
    # the query - the row shows on /pos/staff only.
    st, _, _ = c.post_urlencoded(
        f"/pos/staff/create?user_id={uid5d}&redirect=/pos/staff",
        {"staff_code": "POS-STF-5D", "org_unit_id": "pos-ou-1",
         "created_at": ""})
    t.chk("staff create with user fk via query", st, 302)
    stf5d = db_row("SELECT id FROM staff WHERE staff_code = 'POS-STF-5D'")[0]
    t.chk("staff db (user/org, type/hire/salary null)",
          db_row("SELECT user_id, org_unit_id, "
                 "staff_type_dict_id, hire_date, salary FROM staff "
                 "WHERE id = ?", (stf5d,)),
          (uid5d, "pos-ou-1", None, None, None))
    st, body, _ = c.get("/pos/users")
    t.chk("staff NOT a child row of the user (master-only)",
          (f'data-row-id="{stf5d}"' not in body.decode()
           and 'data-tab="staff"' not in body.decode()), True)

    # ---- /pos/staff master + cash child ----------------------------
    st, body, _ = c.get("/pos/staff")
    html = body.decode()
    t.chk("staff page", st, 200)
    # staff shape after the schema fix: code + computed name (users join)
    # + user + org + role + hired + salary + actions.
    t.chk("staff th = code+name+user+org+role+hired+salary+actions",
          th_count(html), 9)
    row, edit = row_and_edit(html, stf5d)
    t.chk("staff row found", bool(row), True)
    t.chk("staff row labels (name cell from user / org)",
          ("Chanthou" in row and "Main Depot" in row), True)
    t.chk("staff name cell = 1 part (single computed name)",
          len(re.findall(r'<span class="text-xs', row.split("</td>")[2])), 1)
    sei = edit_inputs(edit)
    t.chk("staff edit row carries salary + hire date",
          ("salary" in sei and 'name="hire_date"' in edit), True)
    t.chk("staff edit row has STAFF_TYPE select",
          'name="staff_type_dict_id"' in edit, True)
    t.chk("staff child tab (shifts)", 'data-tab="pos_shifts"' in html, True)

    # ---- fk-backed COL_TYPE_INPUT_SELECT: Org query box ----
    # The query box is a search input whose <datalist> holds the org
    # labels (posting the label hits md_append_col_search's label
    # EXISTS); the create/edit forms keep the id <select>.
    st, body, _ = c.get("/pos/staff")
    sh = body.decode()
    org = db_row("SELECT ou_name FROM org_units "
                 "WHERE ou_name = 'Main Depot'")[0]
    t.chk("staff Org box = input + org datalist, form keeps select",
          ('name="q_org_unit_id"' in sh
           and 'list="qdl_org_unit_id"' in sh
           and '<datalist id="qdl_org_unit_id">' in sh
           and 'value="' + org + '"' in sh
           and '<select name="q_org_unit_id"' not in sh
           and '<select name="org_unit_id"' in sh), True)
    st, body, _ = c.get("/pos/staff?q_org_unit_id="
                        + urllib.parse.quote(org))
    want_n = db_row(
        "SELECT count(*) FROM staff s "
        "JOIN org_units o ON o.id = s.org_unit_id "
        "WHERE s.deleted_at IS NULL AND o.deleted_at IS NULL "
        "AND o.ou_name LIKE ?", ("%" + org + "%",))[0]
    t.chk("org datalist value narrows staff to its members",
          (body.decode().count('id="md-m-staff-'), want_n),
          (want_n, want_n))

    # shift child under the staff member (staff_id via query)
    st, _, _ = c.post_urlencoded(
        f"/pos/shifts/create?staff_id={stf5d}&redirect=/pos/staff",
        {"org_unit_id": "pos-ou-1", "status": "", "opening_khr": "300",
         "opening_usd_cents": "", "notes": "eve"})
    t.chk("shift child create under staff", st, 302)
    shid5d = db_row("SELECT id FROM pos_shifts WHERE notes = 'eve'")[0]
    t.chk("shift child db (staff from query, status default OPEN)",
          db_row("SELECT staff_id, status, opening_khr FROM pos_shifts "
                 "WHERE id = ?", (shid5d,)),
          (stf5d, "OPEN", 300))

    # ---- /pos/org ---------------------------------------------------------
    st, body, _ = c.get("/pos/org")
    html = body.decode()
    t.chk("org page", st, 200)
    t.chk("org th = code+name+type+parent+actions", th_count(html), 6)
    t.chk("org shows fixture root", 'data-row-id="pos-ou-1"' in html, True)
    om = re.search(r'name="ou_type_dict_id"[^>]*>(.*?)</select>', html, re.S)
    t.chk("org type options scoped to ORG_TYPE (fk_where)",
          om.group(1).count("<option") if om else -1, 4)

    st, _, _ = c.post_urlencoded(
        "/pos/org/create?redirect=/pos/org",
        {"ou_code": "POS-OU-2", "ou_name": "Branch East",
         "ou_type_dict_id": "BRANCH", "parent_id": "pos-ou-1"})
    t.chk("org create", st, 302)
    ou2 = db_row("SELECT id FROM org_units WHERE ou_code = 'POS-OU-2'")[0]
    t.chk("org row db (parent/type, metadata default)",
          db_row("SELECT parent_id, ou_type_dict_id, metadata "
                 "FROM org_units WHERE id = ?", (ou2,)),
          ("pos-ou-1", "BRANCH", None))
    st, body, _ = c.get("/pos/org")
    html = body.decode()
    row, edit = row_and_edit(html, ou2)
    org_type_label = db_row("SELECT label FROM dictionaries "
                            "WHERE id = 'BRANCH'")[0]
    t.chk("org row labels (parent name + type label)",
          (bool(row) and "Main Depot" in row and org_type_label in row), True)
    t.chk("org child tabs (users only - staff is master, Phase 13)",
          ('data-tab="users"' in html and 'data-tab="staff"' not in html),
          True)

    # org soft delete + restore (branch has no children -> cascade no-op)
    st, _, _ = c.post_urlencoded(
        f"/pos/org/{ou2}/delete?redirect=/pos/org", {})
    t.chk("org soft delete", st, 302)
    st, body, _ = c.get("/pos/org?deleted=1")
    t.chk("org in trash view", f'data-row-id="{ou2}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/org/{ou2}/restore?redirect=/pos/org?deleted=1")
    t.chk("org restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/org?deleted=1"))

    # customer soft delete + restore (no customers cascade in schema)
    st, _, _ = c.post_urlencoded(
        f"/pos/customers/{cid}/delete?redirect=/pos/customers", {})
    t.chk("customer soft delete", st, 302)
    st, body, _ = c.get("/pos/customers?deleted=1")
    t.chk("customer in trash view",
          f'data-row-id="{cid}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/customers/{cid}/restore"
        f"?redirect=/pos/customers?deleted=1")
    t.chk("customer restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/customers?deleted=1"))

    # ---- Phase 5e: ACCESS (/pos/roles, /pos/permissions) ------------------
    st, body, _ = c.get("/pos/permissions")
    html = body.decode()
    t.chk("permissions page", st, 200)
    t.chk("permissions th = code+name+module+since+actions", th_count(html), 6)
    t.chk("permissions seeded rows (0004 seed)",
          html.count('data-row-id="sd-perm-') >= 1, True)

    st, _, _ = c.post_urlencoded(
        "/pos/permissions/create?redirect=/pos/permissions",
        {"perm_code": "POS-SELL", "perm_name": "Sell", "module_name": "pos"})
    t.chk("permission create", st, 302)
    permid = db_row("SELECT id FROM permissions WHERE perm_code = 'POS-SELL'")[0]
    st, body, _ = c.get("/pos/permissions")
    row, edit = row_and_edit(body.decode(), permid)
    t.chk("permission row rendered (code + module value)",
          (bool(row) and "POS-SELL" in row and "pos" in row), True)
    st, _, _ = c.post_urlencoded(
        f"/pos/permissions/{permid}/update?redirect=/pos/permissions",
        {"perm_code": "POS-SELL", "perm_name": "Sell renamed",
         "module_name": "pos", "created_at": ""})
    t.chk("permission update saved",
          db_row("SELECT perm_name FROM permissions WHERE id = ?", (permid,)),
          ("Sell renamed",))

    st, body, _ = c.get("/pos/roles")
    html = body.decode()
    t.chk("roles page", st, 200)
    t.chk("roles th = code+name+org+description+actions", th_count(html), 6)
    t.chk("roles lists 5d fixture role",
          'data-row-id="pos-role-5d"' in html, True)
    t.chk("role child tabs (permissions/members)",
          ('data-tab="role_permissions"' in html
           and 'data-tab="user_roles"' in html), True)

    st, _, _ = c.post_urlencoded(
        "/pos/roles/create?redirect=/pos/roles",
        {"role_code": "POS-ROLE-5E", "role_name": "Manager 5E",
         "org_unit_id": "pos-ou-1", "description": "phase5e"})
    t.chk("role create", st, 302)
    rid = db_row("SELECT id FROM roles WHERE role_code = 'POS-ROLE-5E'")[0]
    t.chk("role row db (org/description)",
          db_row("SELECT org_unit_id, description FROM roles WHERE id = ?",
                 (rid,)),
          ("pos-ou-1", "phase5e"))

    st, body, _ = c.get("/pos/roles")
    html = body.decode()
    row, edit = row_and_edit(html, rid)
    t.chk("role row labels (name/org/desc)",
          (bool(row) and "Manager 5E" in row and "Main Depot" in row
           and "phase5e" in row), True)
    t.chk("role_permissions child thead = perm+granted + actions",
          child_thead(html, "role_permissions"), 3)
    t.chk("user_roles child thead (under role) = user+linked + actions",
          child_thead(html, "user_roles"), 3)

    # permission grant child (role_id via query)
    st, _, _ = c.post_urlencoded(
        f"/pos/role_permissions/create?role_id={rid}&redirect=/pos/roles",
        {"permission_id": permid, "created_at": ""})
    t.chk("role_permission child create", st, 302)
    rpid = db_row("SELECT id FROM role_permissions "
                  "WHERE role_id = ? AND permission_id = ?", (rid, permid))[0]
    st, body, _ = c.get("/pos/roles")
    html = body.decode()
    t.chk("grant row under role (permission label)",
          (f'data-row-id="{rpid}"' in html and "Sell renamed" in html), True)
    # Phase 25: child add-form actions must be single-line URLs. The
    # multiline action attribute (since 84b74d95) put indentation spaces
    # between crud_path and /create; browsers keep those spaces
    # (percent-encoding them), so the POST hit /pos/x%20.../create and
    # 404'd ("Request failed (HTTP 404)"). Tests POST to hand-built
    # URLs, so only an HTML-level pin catches this.
    t.chk("child add-form actions carry no whitespace",
          [a for a in re.findall(r'action="([^"]*)"', html)
           if re.search(r"\s", a)], [])
    st, _, _ = c.post_urlencoded(
        f"/pos/role_permissions/create?role_id={rid}&redirect=/pos/roles",
        {"permission_id": permid, "created_at": ""})
    t.chk("duplicate grant rejected (UNIQUE pair, 409)", st, 409)

    # member link under the role (user_id from body, role_id from query)
    st, _, _ = c.post_urlencoded(
        f"/pos/role_members/create?role_id={rid}&redirect=/pos/roles",
        {"user_id": uid5d, "created_at": ""})
    t.chk("user_role under role create", st, 302)
    t.chk("user_role link db (user via body, role via query)",
          db_row("SELECT id FROM user_roles "
                 "WHERE user_id = ? AND role_id = ?", (uid5d, rid))[0] != "",
          True)

    st, _, _ = c.post_urlencoded(
        f"/pos/roles/{rid}/update?redirect=/pos/roles",
        {"role_code": "POS-ROLE-5E", "role_name": "Manager Renamed",
         "org_unit_id": "pos-ou-1", "description": "phase5e"})
    t.chk("role update saved",
          db_row("SELECT role_name FROM roles WHERE id = ?", (rid,)),
          ("Manager Renamed",))

    # roles cascade now (0003 trg_soft_del_roles): deleting the role stamps
    # its permission grants and member links, restore puts both back.
    st, _, _ = c.post_urlencoded(
        f"/pos/roles/{rid}/delete?redirect=/pos/roles", {})
    t.chk("role soft delete", st, 302)
    t.chk("links cascaded (role_permissions + user_roles)",
          (db_row("SELECT deleted_at FROM role_permissions WHERE id = ?",
                  (rpid,))[0] is not None,
           db_row("SELECT deleted_at FROM user_roles "
                  "WHERE user_id = ? AND role_id = ?", (uid5d, rid))[0]
           is not None),
          (True, True))
    st, body, _ = c.get("/pos/roles")
    t.chk("role hidden from live list",
          f'data-row-id="{rid}"' not in body.decode(), True)
    st, body, _ = c.get("/pos/roles?deleted=1")
    t.chk("role in trash view",
          f'data-row-id="{rid}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/roles/{rid}/restore?redirect=/pos/roles?deleted=1")
    t.chk("role restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/roles?deleted=1"))
    t.chk("links restored with the role",
          (db_row("SELECT deleted_at FROM role_permissions WHERE id = ?",
                  (rpid,))[0],
           db_row("SELECT deleted_at FROM user_roles "
                  "WHERE user_id = ? AND role_id = ?", (uid5d, rid))[0]),
          (None, None))

    # ---- Phase 5f: CONFIG (/pos/i18n, /pos/config) ------------------------
    st, body, _ = c.get("/pos/i18n")
    html = body.decode()
    t.chk("i18n page", st, 200)
    t.chk("i18n th = code+name+default+active+actions", th_count(html), 6)
    t.chk("i18n lists seeded languages",
          ('data-row-id="lang_km"' in html and 'data-row-id="lang_en"' in html),
          True)
    t.chk("i18n child tab (translations)", 'data-tab="translations"' in html,
          True)
    t.chk("translations child thead = key+value + actions",
          child_thead(html, "translations"), 3)

    st, _, _ = c.post_urlencoded(
        "/pos/i18n/create?redirect=/pos/i18n",
        {"code": "ar", "name": "Arabic", "is_default": "0",
         "is_active": "1"})
    t.chk("language create", st, 302)
    lang5f = db_row("SELECT id FROM languages WHERE code = 'ar'")[0]
    t.chk("language row db (flags numeric)",
          db_row("SELECT is_default, is_active FROM languages WHERE id = ?",
                 (lang5f,)),
          (0, 1))
    st, _, _ = c.post_urlencoded(
        f"/pos/i18n/{lang5f}/update?redirect=/pos/i18n",
        {"code": "ar", "name": "Arabic Renamed", "is_default": "0",
         "is_active": "0"})
    t.chk("language update saved",
          db_row("SELECT name, is_active FROM languages WHERE id = ?",
                 (lang5f,)),
          ("Arabic Renamed", 0))

    # translation child (language_id via query; UNIQUE key per language)
    st, _, _ = c.post_urlencoded(
        f"/pos/translations/create?language_id={lang5f}&redirect=/pos/i18n",
        {"trans_key": "greeting", "trans_value": "សួស្តី"})
    t.chk("translation child create", st, 302)
    trn5f = db_row("SELECT id FROM translations "
                   "WHERE language_id = ? AND trans_key = 'greeting'",
                   (lang5f,))[0]
    t.chk("translation row db",
          db_row("SELECT trans_value FROM translations WHERE id = ?", (trn5f,)),
          ("សួស្តី",))
    st, body, _ = c.get("/pos/i18n")
    html = body.decode()
    t.chk("translation row under language",
          (f'data-row-id="{trn5f}"' in html and "greeting" in html), True)
    st, _, _ = c.post_urlencoded(
        f"/pos/translations/create?language_id={lang5f}&redirect=/pos/i18n",
        {"trans_key": "greeting", "trans_value": "dup"})
    t.chk("duplicate translation key rejected (UNIQUE pair, 409)", st, 409)

    st, _, _ = c.post_urlencoded(
        f"/pos/i18n/{lang5f}/delete?redirect=/pos/i18n", {})
    t.chk("language soft delete", st, 302)
    st, body, _ = c.get("/pos/i18n?deleted=1")
    t.chk("language in trash view",
          f'data-row-id="{lang5f}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/i18n/{lang5f}/restore?redirect=/pos/i18n?deleted=1")
    t.chk("language restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/i18n?deleted=1"))

    st, body, _ = c.get("/pos/config")
    html = body.decode()
    t.chk("config page", st, 200)
    t.chk("config th = key+value+json+encrypted+since+actions",
          th_count(html), 7)
    # 0011_seed_config ships pos.shop_name, so /pos/config is never empty on
    # a fresh DB: the seeded row is listed instead of the empty state.
    t.chk("config empty state", "No Configs yet." in html, False)
    t.chk("config seeded default listed",
          ("pos.shop_name" in html and "sd-cfg-shop-name" in html), True)
    # Contract, not a literal: the seed value is a product decision the
    # operator edits, so pin the wiring instead - live row, non-empty,
    # not encrypted, and the storefront chrome must render that exact
    # string (shop_name() reads this row before its C fallback).
    shop_name_seed = db_row(
        "SELECT config_value FROM system_configs "
        "WHERE id = ? AND deleted_at IS NULL", ("sd-cfg-shop-name",))[0]
    t.chk("config seeded default row db",
          (bool(shop_name_seed),
           db_row("SELECT is_encrypted FROM system_configs WHERE id = ?",
                  ("sd-cfg-shop-name",))[0]),
          (True, 0))
    st, body, _ = c.get("/")
    t.chk("seeded shop name reaches the storefront",
          shop_name_seed in body.decode(), True)

    st, _, _ = c.post_urlencoded(
        "/pos/config/create?redirect=/pos/config",
        {"config_key": "pos.theme", "config_value": "dark",
         "json_payload": "{}", "is_encrypted": "0"})
    t.chk("config create", st, 302)
    cfg5f = db_row("SELECT id FROM system_configs WHERE config_key = ?",
                   ("pos.theme",))[0]
    t.chk("config row db",
          db_row("SELECT config_value, json_payload, is_encrypted "
                 "FROM system_configs WHERE id = ?", (cfg5f,)),
          ("dark", "{}", 0))
    st, _, _ = c.post_urlencoded(
        f"/pos/config/{cfg5f}/update?redirect=/pos/config",
        {"config_key": "pos.theme", "config_value": "light",
         "json_payload": "{}", "is_encrypted": "0"})
    t.chk("config update saved",
          db_row("SELECT config_value FROM system_configs WHERE id = ?",
                 (cfg5f,)),
          ("light",))
    st, _, _ = c.post_urlencoded(
        f"/pos/config/{cfg5f}/delete?redirect=/pos/config", {})
    t.chk("config soft delete", st, 302)
    st, body, _ = c.get("/pos/config?deleted=1")
    t.chk("config in trash view",
          f'data-row-id="{cfg5f}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/config/{cfg5f}/restore?redirect=/pos/config?deleted=1")
    t.chk("config restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/config?deleted=1"))

    # ---- Phase 5g: MONITOR (/pos/alerts, /pos/audit) ----------------------
    st, body, _ = c.get("/pos/alerts")
    html = body.decode()
    t.chk("alerts page", st, 200)
    t.chk("alerts th = user+order+type+flags+payload+actions",
          th_count(html), 7)
    t.chk("alerts seeded rows (0004 seed)",
          html.count('data-row-id="sd-alert-') >= 1, True)

    st, _, _ = c.post_urlencoded(
        "/pos/alerts/create?redirect=/pos/alerts",
        {"user_id": uid5d, "order_id": oid, "alert_type": "POPUP",
         "raw_payload": '{"m":1}', "is_seen": "1", "is_sent": "0"})
    t.chk("alert create", st, 302)
    al5g = db_row("SELECT id FROM system_alerts "
                  "WHERE raw_payload = ?", ('{"m":1}',))[0]
    t.chk("alert row db (user/order/type/payload/flags)",
          db_row("SELECT user_id, order_id, raw_payload, is_seen, is_sent "
                 "FROM system_alerts WHERE id = ?", (al5g,)),
          (uid5d, oid, '{"m":1}', 1, 0))

    st, body, _ = c.get("/pos/alerts")
    row, edit = row_and_edit(body.decode(), al5g)
    t.chk("alert row labels (user name + order number)",
          (bool(row) and "Chanthou" in row and "ORD-POS-1" in row), True)
    t.chk("alert flags cell = 2 parts",
          len(re.findall(r'<span class="text-xs', row.split("</td>")[4])), 2)
    # 0017 Stage 5: TEXTAREA cells render through md_cell_textarea - a JSON
    # payload collapses to one line behind an entry-count badge with the
    # full value in a title tooltip, never a bare dump that opens the row.
    pay = row.split("</td>")[5] if len(row.split("</td>")) > 5 else ""
    t.chk("alert payload cell carries full-value title tooltip",
          'title="' in pay, True)
    t.chk("alert payload JSON badge = {…} 1 entry",
          "{&hellip;} 1" in pay, True)
    t.chk("alert payload value is single-line mono (no raw dump)",
          'class="truncate font-mono text-[11px]"' in pay, True)

    st, _, _ = c.post_urlencoded(
        f"/pos/alerts/{al5g}/update?redirect=/pos/alerts",
        {"user_id": uid5d, "order_id": oid, "alert_type": "POPUP",
         "raw_payload": '{"m":1}', "is_seen": "1", "is_sent": "1"})
    t.chk("alert update saved",
          db_row("SELECT is_sent FROM system_alerts WHERE id = ?", (al5g,)),
          (1,))
    st, _, _ = c.post_urlencoded(
        f"/pos/alerts/{al5g}/delete?redirect=/pos/alerts", {})
    t.chk("alert soft delete", st, 302)
    st, body, _ = c.get("/pos/alerts?deleted=1")
    t.chk("alert in trash view",
          f'data-row-id="{al5g}"' in body.decode(), True)
    st, hdrs, _, _ = c.req_full(
        "POST", f"/pos/alerts/{al5g}/restore?redirect=/pos/alerts?deleted=1")
    t.chk("alert restore redirects to trash view",
          (st, hdrs.get("Location")), (302, "/pos/alerts?deleted=1"))

    # ---- /pos/audit (read_only) ------------------------------------------
    st, body, _ = c.get("/pos/audit")
    html = body.decode()
    t.chk("audit page (read_only)", st, 200)
    t.chk("audit th = no+user+role+action+table+record+severity+source+ip+path+reason+diff+when+actions",
          th_count(html), 14)
    # Admin mutations now append an audit row each, so the 0004 seed rows sit
    # on a later page; filter by a record id only the seed carries.
    st, body, _ = c.get("/pos/audit?q_record_id=sd-prod-001")
    t.chk("audit seeded rows (0004 seed)",
          b'data-row-id="sd-aud-1"' in body, True)
    t.chk("audit read_only: no write UI",
          ('data-md-op="create"' not in html
           and "master-edit-btn" not in html
           and 'data-md-op="delete"' not in html
           and 'data-md-op="restore"' not in html), True)
    t.chk("audit: write route not registered",
          c.req("POST", "/pos/audit/create",
                b"a=b", {"Content-Type": "application/x-www-form-urlencoded"})[0],
          404)

    # audit fixtures: one live entry, one already soft-deleted
    db_exec("INSERT INTO audit_logs "
            "(id, user_id, table_name, record_id, action, new_values) "
            "VALUES (?, ?, ?, ?, ?, ?)",
            ("aud-live-1", uid5d, "products", pid, "UPDATE", '{"name":"x"}'))
    db_exec("INSERT INTO audit_logs "
            "(id, user_id, table_name, record_id, action, deleted_at) "
            "VALUES (?, ?, ?, ?, ?, ?)",
            ("aud-dead-1", uid5d, "orders", oid, "SOFT_DELETE",
             "2026-01-01T00:00:00.000Z"))
    st, body, _ = c.get("/pos/audit")
    html = body.decode()
    t.chk("audit live row rendered (FK label + action)",
          ('data-row-id="aud-live-1"' in html and "Chanthou" in html
           and "UPDATE" in html), True)
    am = re.search(r'data-row-id="aud-live-1">(.*?)</tr>', html, re.S)
    arow = am.group(1) if am else ""
    t.chk("audit row = No+12 columns + actions", arow.count("<td"), 14)
    t.chk("audit row shows severity badge + source",
          ("INFO" in arow and "POS" in arow), True)
    t.chk("audit row diff renders before/after",
          ("(none)" in arow and "name" in arow), True)
    st, body, _ = c.get("/pos/audit?deleted=1")
    html = body.decode()
    t.chk("audit trash shows deleted entry",
          'data-row-id="aud-dead-1"' in html, True)
    t.chk("read_only+trash: restore button still gated out",
          'data-md-op="restore"' not in html, True)

    # ---- Phase 8: reports (Khmer A4, LibreOffice) ------------------------
    st, body, _ = c.get("/reports")
    html = body.decode()
    t.chk("reports index", st, 200)
    t.chk("reports index Khmer titles",
          ("របាយការណ៍លក់និងដឹកជញ្ជូន" in html
           and "ចំណាត់ថ្នាក់កំពូលផលិតផល" in html
           and "របាយការណ៍ស្តុកទាប" in html), True)
    t.chk("reports index view+pdf+docx links (14 reports)",
          html.count('href="/reports/'), 42)
    t.chk("reports sidebar group present (10 color-step headers)",
          html.count('cat:bg-gray-300/60 nav-label'), 10)
    t.chk("sales report view has seeded orders",
          db_row("SELECT COUNT(*) FROM v_pos_sales_delivery_report")[0] >= 40,
          True)
    t.chk("low-stock report has rows",
          db_row("SELECT COUNT(*) FROM inventory_stocks "
                 "WHERE quantity_milli <= min_threshold_milli")[0] >= 1,
          True)

    # PDF: one-step html->Writer/Web honors @page A4
    st, hdr, body, ctype = c.req_full("GET", "/reports/daily_orders.pdf")
    t.chk("report pdf (status, type)", (st, ctype), (200, "application/pdf"))
    t.chk("report pdf %PDF magic", body[:4], b"%PDF")
    t.chk("report pdf attachment header",
          'attachment; filename="daily_orders.pdf"'
          in hdr.get("Content-Disposition", ""), True)
    t.chk("report pdf embeds Khmer fonts (size)", len(body) > 8000, True)

    # DOCX: html->fodt->(A4 patch)->docx (Writer/Web has no docx filter)
    st, hdr, body, ctype = c.req_full("GET", "/reports/sales_summary.docx")
    t.chk("report docx (status, type)",
          (st, ctype.split(";")[0]),
          (200,
           "application/vnd.openxmlformats-officedocument"
           ".wordprocessingml.document"))
    t.chk("report docx PK magic", body[:2], b"PK")
    t.chk("report docx attachment header",
          'attachment; filename="sales_summary.docx"'
          in hdr.get("Content-Disposition", ""), True)

    # ---- Stage 4: date/period params (wiki/finance.md 4.4) --------------
    st, body, _ = c.get("/reports/sales_summary.html")
    html = body.decode()
    t.chk("report view page (status + date picker)",
          (st, 'name="from"' in html and 'name="to"' in html), (200, True))
    t.chk("report view preset period links",
          all(q in html for q in ("?from=", "ថ្ងៃនេះ", "ខែនេះ", "ខែមុន",
                                  "ឆ្នាំនេះ")), True)
    t.chk("report view downloads carry the range",
          ('href="/reports/sales_summary.pdf?from=' in html
           and 'href="/reports/sales_summary.docx?from=' in html), True)
    t.chk("report view preview iframe",
          ('<iframe' in html and 'raw=1' in html), True)

    # the bound really filters: the seeded orders span ~2 weeks
    st, body, _ = c.get("/reports/sales_summary.html"
                        "?raw=1&from=2000-01-01&to=2100-01-01")
    t.chk("wide range renders the seeded orders",
          (st, b"SD-ORD-" in body), (200, True))
    st, body, _ = c.get("/reports/sales_summary.html"
                        "?raw=1&from=1970-01-01&to=1970-01-02")
    t.chk("range outside the data renders no orders",
          (st, b"SD-ORD-" in body), (200, False))
    st, body, _ = c.get("/reports/sales_summary.html"
                        "?from=1970-01-01&to=1970-01-02")
    t.chk("empty range shows 0 rows on the view page",
          (st, b"Rows: 0" in body), (200, True))

    t.chk("malformed date -> 400",
          c.get("/reports/sales_summary.html?from=2026-13-01")[0], 400)
    t.chk("malformed date on a download -> 400",
          c.get("/reports/sales_summary.pdf?from=nope")[0], 400)
    t.chk("inverted range -> 400",
          c.get("/reports/sales_summary.html"
                "?from=2026-12-11&to=2026-01-01")[0], 400)

    st, body, _ = c.get("/reports/low_stock.html")
    html = body.decode()
    t.chk("snapshot report has no picker",
          (st, 'name="from"' not in html), (200, True))
    t.chk("snapshot report still offers downloads",
          ('href="/reports/low_stock.pdf' in html
           and 'href="/reports/low_stock.docx' in html), True)

    # ---- Stage 5: 7 statements + 3 stock reports (wiki/finance.md 4.1/4.2)
    statements = ("trial_balance", "income_statement", "balance_sheet",
                  "ar_aging", "ap_aging", "budget_vs_actual", "payroll_run")
    for rid in statements + ("stock_flow", "stock_value",
                             "stock_reconciliation"):
        st, body, _ = c.get(
            f"/reports/{rid}.html?from=2026-01-01&to=2026-12-31")
        t.chk(f"statement view page {rid}",
              (st, b"<iframe" in body), (200, True))
        st, body, _ = c.get(
            f"/reports/{rid}.html?raw=1&from=2026-01-01&to=2026-12-31")
        t.chk(f"statement raw document {rid}", st, 200)

    st, body, _ = c.get(
        "/reports/income_statement.html?raw=1&from=2026-01-01&to=2026-12-31")
    t.chk("income statement carries the seeded POS_SALE (1,250,000)",
          b"1,250,000" in body, True)
    st, body, _ = c.get(
        "/reports/trial_balance.html?raw=1&from=2026-01-01&to=2026-12-31")
    t.chk("trial balance carries the posted cash account (1010)",
          b"1010" in body, True)

    # A4 web sheets: the raw doc is handed to the iframe with a JSON
    # chrome config + the paginator (report_append_sheet_envelope); only
    # the raw handler gets it, the PDF/DOCX conversion stays plain.
    t.chk("raw doc carries the A4 sheet envelope",
          (b'id="rpt-cfg"' in body and b"/js/ReportSheets.js" in body),
          True)
    t.chk("raw doc sheet config carries the imprint chrome + page label",
          (b'"chrome":true' in body
           and "សាខាក្រុងតាខ្មៅ".encode() in body
           and "ទំព័រ".encode() in body), True)
    # Fit invariants: scale via CSS zoom (layout == paint, so the wrap
    # height always matches the paper -- no dead scroll layer, no
    # scrollbar strip at the paper's right edge), wrap overflow hidden in
    # both axes (never a user-scrollable box), margin:0 auto centers the
    # paper when narrower than the viewport (no right-hand gap).
    with open(os.path.join(project, "js", "ReportSheets.js"),
              encoding="utf-8") as f:
        sheets_js = f.read()
    t.chk("ReportSheets zooms via CSS zoom (no dead scroll, no right gap)",
          ("sheetsEl.style.zoom" in sheets_js
           and "overflow-x:hidden;overflow-y:hidden" in sheets_js
           and "#rpt-sheets{width:\" + W + \"px;margin:0 auto;}" in sheets_js),
          True)
    t.chk("ReportSheets has zoom + fullscreen reading-mode controls",
          ("rpt-tools" in sheets_js
           and "requestFullscreen" in sheets_js
           and "Fit to width" in sheets_js), True)

    # ---- statement bar + top-bar history arrows (UI/UX drive) ------------
    # The bar is the shared display/component/statement_bar.h template: it
    # sits on /pos/finance AND every report view page (the tabs used to
    # vanish once a statement opened), highlights the open report, folds
    # into a triple-dot popover under md: and stays OUT of the print doc.
    st, body, _ = c.get(
        "/reports/trial_balance.html?from=2026-01-01&to=2026-12-31")
    html = body.decode()
    t.chk("report view carries the statement bar",
          '/reports/balance_sheet.html' in html, True)
    t.chk("statement bar highlights the open report",
          'cat:bg-blue cat:text-gray-50">តារាងតុល្យបញ្ជី</a>' in html, True)
    t.chk("statement bar folds to a triple-dot popover (narrow)",
          ("<details" in html and "md:hidden" in html), True)
    t.chk("top bar has history back/forward arrows",
          (b'onclick="history.back()"' in body
           and b'onclick="history.forward()"' in body), True)

    # stock_flow: ?period= picks a whitelisted bucket column (4.1)
    st, body, _ = c.get("/reports/stock_flow.html?period=month")
    html = body.decode()
    t.chk("stock_flow bucket selector (4 whitelisted values)",
          (st, html.count("<option") >= 4), (200, True))
    t.chk("picked bucket is selected",
          re.search(r'value="month"\s+selected', html) is not None, True)
    t.chk("downloads carry the bucket",
          'href="/reports/stock_flow.pdf?period=month&amp;from=' in html,
          True)
    t.chk("unknown bucket -> 400",
          c.get("/reports/stock_flow.html?period=bogus")[0], 400)
    t.chk("bucket report has no date picker (not dated)",
          'name="from"' not in html, True)

    t.chk("unknown report id -> 404", c.get("/reports/nope.pdf")[0], 404)
    t.chk("bad extension -> 404",
          c.get("/reports/sales_summary.txt")[0], 404)

    # ---- demo pages did not move ----------------------------------------
    st, _, _ = c.get("/people")
    t.chk("people page (demo)", st, 200)
    st, body, _ = c.get("/users")
    t.chk("users page (demo)", st, 200)
    st, body, _ = c.get("/people")
    html = body.decode()
    m = re.search(r'<tr class="(?:cat:)?hover:[^>]*data-row-id="([^"]+)">(.*?)</tr>',
                  html, re.S)
    t.chk("demo master row = name+user+email+phone+picture + actions",
          m.group(2).count("<td") if m else -1, 7)

    # ---- Phase 15: timestamps are workflow-only + local wall clock ------
    # created_at/updated_at/deleted_at never render as inputs: no create,
    # edit or child row can take them (only the DB workflow stamps them).
    for path in ("/pos/categories", "/pos/customers", "/pos/permissions",
                 "/pos/config", "/pos/provinces", "/pos/roles",
                 "/pos/users", "/pos/audit", "/notes"):
        st, body, _ = c.get(path)
        t.chk(f"{path}: timestamps not inputtable",
              (b'name="created_at"' not in body
               and b'name="updated_at"' not in body
               and b'name="deleted_at"' not in body), True)

    # Stored UTC -> cells print the shop's local clock (+07), minute-exact.
    st, body, _ = c.get("/pos/customers")
    raw = db_row("SELECT created_at FROM customers "
                 "WHERE deleted_at IS NULL "
                 "ORDER BY created_at DESC LIMIT 1")[0]
    loc = datetime.datetime.fromisoformat(
        raw.replace("Z", "+00:00")).astimezone()
    want = "%02d %s %04d, %02d:%02d" % (
        loc.day,
        ("Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
         "Oct", "Nov", "Dec")[loc.month - 1],
        loc.year, loc.hour, loc.minute)
    t.chk("created_at cell = local wall-clock time (UTC +7)",
          want in body.decode(), True)

    # ---- CSV import/export (wiki/finance.md 4.1 / 4.5) --------------------
    # A product with exactly ONE stock row of its own: the pagination
    # fixture above left 25 variant-less rows on POS-SKU-1, which the
    # importer would (correctly) call ambiguous.
    st, _ = c.login_as("sd.staff1", "posadmin1")
    t.chk("csv: manager session (SD.STOCK.ADJUST)", st, 303)
    kid2 = db_row("SELECT id FROM categories "
                  "WHERE deleted_at IS NULL LIMIT 1")[0]
    st, _, _ = c.post_urlencoded(
        "/pos/products/create?redirect=/pos/products",
        {"name": "CSV Test Product", "sku": "POS-CSV-1", "barcode": "",
         "base_price_minor": "1000", "cost_price_minor": "800",
         "tax_rate_bps": "0", "category_id": kid2,
         "product_type_dict_id": ""})
    t.chk("csv fixture product create", st, 302)
    csv_pid = db_row("SELECT id FROM products WHERE sku = ?",
                     ("POS-CSV-1",))[0]
    db_exec("INSERT INTO inventory_stocks (org_unit_id, product_id, "
            "quantity_milli, min_threshold_milli, max_threshold_milli) "
            "VALUES ('pos-ou-1', ?, 5000, 2000, 90000)", (csv_pid,))
    csv_sid = db_row("SELECT id FROM inventory_stocks WHERE product_id = ?",
                     (csv_pid,))[0]

    # -- toolbar on /pos/stocks ------------------------------------------
    st, body, _ = c.get("/pos/stocks")
    html = body.decode()
    t.chk("stocks toolbar: export link",
          'href="/pos/stocks/export.csv"' in html, True)
    t.chk("stocks toolbar: movements date range",
          ('action="/pos/stocks/movements.csv"' in html
           and 'name="from"' in html and 'name="to"' in html), True)
    t.chk("stocks toolbar: import form",
          ('action="/pos/stocks/import"' in html
           and 'name="csv"' in html), True)
    t.chk("stocks toolbar: audit trail link (0019 provenance)",
          'href="/pos/stocks/provenance"' in html, True)

    # -- export ----------------------------------------------------------
    st, hdr, body, ctype = c.req_full("GET", "/pos/stocks/export.csv")
    t.chk("export.csv (status, type, attachment)",
          (st, ctype.split(";")[0], hdr.get("Content-Disposition", "")),
          (200, "text/csv", 'attachment; filename="stocks.csv"'))
    text = body.decode()
    t.chk("export.csv pinned header",
          text.split("\r\n")[0],
          "org_unit_id,sku,name,variant_id,quantity_milli,"
          "min_threshold_milli,max_threshold_milli,fifo_value_khr")
    t.chk("export.csv carries the fixture row (qty+thresholds+fifo 0)",
          "pos-ou-1,POS-CSV-1,CSV Test Product,,5000,2000,90000,0" in text,
          True)

    # -- movements export ------------------------------------------------
    st, hdr, body, ctype = c.req_full("GET", "/pos/stocks/movements.csv")
    t.chk("movements.csv (status, type, header)",
          (st, ctype.split(";")[0], body.decode().split("\r\n")[0]),
          (200, "text/csv",
           "created_at,stock_id,sku,reference_type,reference_id,"
           "qty_change_milli,balance_after_milli,unit_cost_khr,"
           "total_cost_khr,created_by,note"))
    t.chk("movements.csv has history rows",
          len(body.decode().split("\r\n")) > 2, True)
    t.chk("movements.csv malformed date param -> 400",
          c.get("/pos/stocks/movements.csv?from=2026-13")[0], 400)

    # -- import (0019: maker/checker batch + signed receipt) --------------
    # The maker (manager) only STAGES - nothing moves to stock until a
    # second user with SD.STOCK.ADJUST (the owner, granted by 0019 for
    # exactly this SoD pair) approves. Every helper restores the manager
    # session so the surrounding tests keep their login.
    def import_csv(csv_text):
        return c.post_multipart(
            "/pos/stocks/import", {},
            {"csv": ("stocks.csv", csv_text.encode(), "text/csv")})

    def import_stage(csv_text):
        """POST the file as the maker: (302, body, batch_id) when staged."""
        body_b, hdrs = multipart_body(
            {}, {"csv": ("stocks.csv", csv_text.encode(), "text/csv")})
        st, hdr, data, _ = c.req_full(
            "POST", "/pos/stocks/import", body_b, hdrs)
        bid = ""
        if st == 302:
            bid = hdr.get("Location", "").split("batch=", 1)[-1]
        return st, data, bid

    def import_approve(bid):
        """The owner (second pair of hands) approves; back to manager."""
        c.login_as("sd.staff10", "posadmin1")
        st, body, _ = c.post_urlencoded(
            "/pos/stocks/import/apply", {"batch": bid})
        c.login_as("sd.staff1", "posadmin1")
        return st, body

    HDR = "org_unit_id,sku,quantity_milli\r\n"

    st, body, _ = import_csv("")
    t.chk("import: empty file part -> 400",
          (st, b"No CSV supplied" in body), (400, True))

    st, body, _ = import_csv("sku\r\nPOS-CSV-1\r\n")
    t.chk("import: header without quantity_milli -> 400",
          (st, b"Invalid header" in body), (400, True))

    st, body, _ = import_csv(HDR + "pos-ou-1,POS-CSV-1\r\n")
    t.chk("import: column count mismatch reported with its line",
          (st, b'data-csv-reject="2"' in body
           and b"expected 3 columns, got 2" in body), (400, True))

    st, body, _ = import_csv(HDR + "pos-ou-1,NO-SUCH-SKU,1000\r\n")
    t.chk("import: all rows rejected -> 400",
          (st, b'data-csv-reject="2"' in body and b"unknown SKU" in body),
          (400, True))

    # Excel BOM on the happy path: staged as the manager, approved by the
    # owner (SoD: maker <> checker lives in the guarded UPDATE's WHERE),
    # and only then does the funnel take the target quantity. org rides
    # the row - the manager's session org is sd-ou-phm while the fixture
    # stock lives in pos-ou-1 (the importer's session fallback would
    # (correctly) find no row for it).
    st, body, bid = import_stage("\ufeff" + HDR
                                 + "pos-ou-1,POS-CSV-1,12000\r\n")
    t.chk("import: happy path stages a batch (nothing applied yet)",
          (st, bid != "",
           db_row("SELECT quantity_milli FROM inventory_stocks "
                  "WHERE id = ?", (csv_sid,))),
          (302, True, (5000,)))
    t.chk("import: staged row pending, made by the manager, hashed",
          db_row("SELECT b.status, u.username, LENGTH(b.file_sha256), "
                 "b.file_name FROM import_batches b "
                 "JOIN users u ON u.id = b.maker_id WHERE b.id = ?",
                 (bid,)),
          ("pending", "sd.staff1", 64, "stocks.csv"))
    t.chk("import: staged counts frozen with the payload",
          db_row("SELECT clean_rows, reject_rows, total_rows FROM "
                 "import_batches WHERE id = ?", (bid,)),
          (1, 0, 1))

    st, body, _ = c.get("/pos/stocks/import?batch=%s" % bid)
    html = body.decode()
    t.chk("import preview: pending banner + counts",
          (st, "Staged - waiting for a checker." in html,
           "1 clean &middot; 0 rejected" in html), (200, True, True))
    t.chk("import preview: payload sha on display",
          re.search(r"\b[0-9a-f]{64}\b", html) is not None, True)
    t.chk("import preview: maker sees no approve buttons",
          ("Approve &amp; apply" in html,
           "maker cannot check their own" in html), (False, True))

    st, body, _ = c.post_urlencoded(
        "/pos/stocks/import/apply", {"batch": bid})
    t.chk("import: maker approving own batch -> 403 SoD",
          (st, b"separation of duties" in body), (403, True))

    st, body = import_approve(bid)
    t.chk("import: second user approves (302 to the receipt)", st, 302)
    t.chk("import: quantity moved to the target",
          db_row("SELECT quantity_milli FROM inventory_stocks "
                 "WHERE id = ?", (csv_sid,)),
          (12000,))
    t.chk("import: funnel wrote an ADJUST ledger row",
          db_row("SELECT balance_after_milli, note FROM stock_ledger "
                 "WHERE stock_id = ? AND reference_type = 'ADJUST' "
                 "ORDER BY created_at DESC, id DESC LIMIT 1", (csv_sid,)),
          (12000, "CSV import line 2"))

    owner_id = db_row("SELECT id FROM users WHERE username = ?",
                      ("sd.staff10",))[0]
    st, receipt, _ = c.get("/pos/stocks/import/receipt?batch=%s" % bid)
    t.chk("import receipt: standalone signed document",
          (st, b"CSV import receipt" in receipt,
           b">Maker<" in receipt, b">Checker<" in receipt),
          (200, True, True, True))
    t.chk("import receipt: payload hash + receipt hash (2x64 hex)",
          len(re.findall(rb"\b[0-9a-f]{64}\b", receipt)) >= 2, True)
    t.chk("import receipt: outcome summary",
          b"Applied 1 row(s), 0 unchanged, 0 rejected." in receipt, True)
    t.chk("import receipt: checker signature = the owner",
          owner_id.encode() in receipt, True)
    t.chk("import: batch row applied with checker = owner",
          db_row("SELECT b.status, b.applied_rows, u.username "
                 "FROM import_batches b JOIN users u "
                 "ON u.id = b.checker_id WHERE b.id = ?", (bid,)),
          ("applied", 1, "sd.staff10"))

    st, body, _ = c.post_urlencoded(
        "/pos/stocks/import/apply", {"batch": bid})
    t.chk("import: re-approve of an applied batch -> 400",
          (st, b"no longer pending" in body), (400, True))

    st, body, bid = import_stage(HDR + "pos-ou-1,POS-CSV-1,12000\r\n")
    st2, _ = import_approve(bid)
    r_st, receipt, _ = c.get("/pos/stocks/import/receipt?batch=%s" % bid)
    t.chk("import: target == current -> unchanged, receipt says so",
          (st, st2, b"Applied 0 row(s), 1 unchanged, 0 rejected." in receipt),
          (302, 302, True))

    st, body, bid = import_stage(HDR + "pos-ou-1,POS-CSV-1,13000\r\n"
                                 "pos-ou-1,POS-CSV-1,abc\r\n")
    t.chk("import: partial batch stages (clean row + reject)", st, 302)
    p_st, p_body, _ = c.get("/pos/stocks/import?batch=%s" % bid)
    t.chk("import: bad line reported with its physical number",
          (b'data-csv-reject="3"' in p_body and b"bad quantity" in p_body),
          True)
    st2, _ = import_approve(bid)
    t.chk("import: partial batch applies the clean row", st2, 302)
    r_st, receipt, _ = c.get("/pos/stocks/import/receipt?batch=%s" % bid)
    t.chk("import: partial summary",
          b"Applied 1 row(s), 0 unchanged, 1 rejected." in receipt, True)
    t.chk("import: clean row landed",
          db_row("SELECT quantity_milli FROM inventory_stocks "
                 "WHERE id = ?", (csv_sid,)),
          (13000,))

    st, body, _ = import_csv(HDR + "pos-ou-1,POS-CSV-1,-500\r\n")
    t.chk("import: negative quantity -> 400 + reason",
          (st, b'data-csv-reject="2"' in body
           and b"greater than zero" in body), (400, True))

    st, body, _ = import_csv(HDR + "pos-ou-1,POS-CSV-1,0\r\n")
    t.chk("import: zero quantity rejected",
          (b'data-csv-reject="2"' in body
           and b"greater than zero" in body), True)

    st, body, _ = import_csv(HDR + "pos-ou-1,POS-CSV-1,1.5\r\n")
    t.chk("import: decimal quantity rejected (integers only)",
          (b'data-csv-reject="2"' in body
           and b"integer milli-units required" in body), True)

    st, body, bid = import_stage(HDR + "pos-ou-1,POS-CSV-1,14000\r\n"
                                 "pos-ou-1,POS-CSV-1,15000\r\n")
    t.chk("import: duplicate batch stages with the dup rejected", st, 302)
    p_st, p_body, _ = c.get("/pos/stocks/import?batch=%s" % bid)
    t.chk("import: duplicate target rejected, first row wins",
          (b'data-csv-reject="3"' in p_body and b"duplicate row" in p_body),
          True)
    st2, _ = import_approve(bid)
    t.chk("import: duplicate batch approved -> first row lands",
          (st2, db_row("SELECT quantity_milli FROM inventory_stocks "
                       "WHERE id = ?", (csv_sid,))),
          (302, (14000,)))

    st, _, _ = c.post_urlencoded(
        "/pos/products/create?redirect=/pos/products",
        {"name": "CSV No Stock", "sku": "POS-CSV-2", "barcode": "",
         "base_price_minor": "1000", "cost_price_minor": "800",
         "tax_rate_bps": "0", "category_id": kid2,
         "product_type_dict_id": ""})
    t.chk("csv fixture product without stock", st, 302)
    st, body, _ = import_csv(HDR + "pos-ou-1,POS-CSV-2,1000\r\n")
    t.chk("import: valid SKU without a stock row -> reject",
          (st, b"no stock row" in body and b'data-csv-reject="2"' in body),
          (400, True))

    # two live stock rows for the same org+sku+variant: refuse to guess
    db_exec("INSERT INTO inventory_stocks (org_unit_id, product_id, "
            "quantity_milli) VALUES ('pos-ou-1', ?, 1000)", (csv_pid,))
    st, body, _ = import_csv(HDR + "pos-ou-1,POS-CSV-1,20000\r\n")
    t.chk("import: ambiguous stock rows -> reject",
          (st, b"several stock rows" in body), (400, True))
    db_exec("DELETE FROM inventory_stocks WHERE product_id = ? "
            "AND quantity_milli = 1000", (csv_pid,))

    # ---- provenance (0019): append-only export logs + audit trail -------
    t.chk("export.csv wrote an append-only provenance row",
          db_row("SELECT COUNT(*) FROM export_logs "
                 "WHERE kind = 'stocks' AND user_id = (SELECT id FROM "
                 "users WHERE username = 'sd.staff1')")[0] > 0, True)
    t.chk("movements.csv wrote a provenance row too",
          db_row("SELECT COUNT(*) FROM export_logs "
                 "WHERE kind = 'stock_movements'")[0] > 0, True)

    st, body, _ = c.get("/pos/stocks/provenance")
    t.chk("provenance page lists exports + import batches",
          (st, b"data-export-log" in body, b"data-import-batch" in body),
          (200, True, True))

    # ---- Phase 10/11/13/14/16 + finance + 0019: schema (0000_demo +
    # 0001_schema, the Phase 4 split; seed layers add rows, not tables) ---
    want = sorted((
        "Migrations", "approval_logs", "approval_rules", "ar_invoices",
        "ar_receipt_allocations", "ar_receipts", "asset_depreciation_runs",
        "audit_logs", "bank_accounts", "bank_statement_lines",
        "bank_statements", "budgets", "capital_deployments", "categories",
        "chart_of_accounts", "cost_centers", "currencies",
        "customer_credit_accounts", "customer_interaction_kinds",
        "customer_interactions", "customers", "deliveries", "dictionaries",
        "dividend_payouts", "dividends", "equity_investments",
        "exchange_rates", "expense_requests", "export_logs",
        "financing_loans",
        "fiscal_periods", "fixed_assets", "goods_receipt_items",
        "goods_receipts", "import_batches", "interaction_kind_dicts",
        "inventory_stocks",
        "journal_entries", "journal_lines", "languages", "loan_payments",
        "loan_schedules", "notes_demo", "nssf_insurance_rules", "order_items",
        "orders", "org_units", "payments", "payroll_component_types",
        "payroll_run_component_lines", "payroll_run_items", "payroll_runs",
        "permissions", "pos_cash_movements", "pos_shift_counts",
        "pos_shifts", "product_images", "product_review_stars",
        "product_reviews", "product_variants", "products",
        "purchase_order_items", "purchase_orders",
        "purchase_requisition_items", "purchase_requisitions",
        "review_likes", "role_permissions", "roles", "staff",
        "staff_payroll_profiles", "stakeholders", "stock_cost_lots",
        "stock_ledger", "stock_lot_allocations", "system_alerts",
        "system_configs", "tax_bracket_rules", "translations", "user_roles",
        "user_sessions", "users", "users_demo", "vendor_bill_items",
        "vendor_bills",
        "vendor_payment_allocations", "vendor_payments", "vendors",
    ))
    got = sorted(db_row(
        "SELECT GROUP_CONCAT(name) FROM sqlite_master "
        "WHERE type = 'table' AND name NOT LIKE 'sqlite_%'")[0].split(","))
    t.chk("all 87 primary tables exist after migrations 0000-0001", got, want)
    t.chk("financial_ledgers dropped (replaced by the journal)",
          "financial_ledgers" in got, False)
    gconn = sqlite3.connect(GEO_DB, timeout=10)
    try:
        geo_got = sorted(gconn.execute(
            "SELECT name FROM sqlite_master "
            "WHERE type = 'table' AND name NOT LIKE 'sqlite_%'"
        ).fetchall())
    finally:
        gconn.close()
    geo_got = sorted(row[0] for row in geo_got)
    t.chk("geo DB owns only geo tables + its migration history",
          geo_got, ["Migrations", "communes", "districts", "provinces",
                    "villages"])
    t.chk("primary DB has no geo tables",
          [x for x in got if x in ("provinces", "districts", "communes",
                                   "villages")], [])

    # ---- Stage 7 (0018): raw Khmer in src/+display/ only as tr() fallbacks --
    # tr() reads the languages/translations tables, so a static initializer
    # cannot call it: the documented fallback tables keep their Khmer
    # literal in source and pair it with an ASCII key at the consumption
    # site (report_title/report_col_label/report_bucket_label, the finance
    # toolbar, auth's signup_fields via display/auth/signup.h.tt, the report
    # cols_* label arrays). Every
    # other Khmer byte in code or templates must sit inside a tr( ... )
    # call or a comment; migrations/ and test fixtures are not scanned.
    def _khmer_outside_tr(path, rel):
        src = open(path, encoding="utf-8").read()
        out, i, n = [], 0, len(src)
        while i < n:
            c = src[i]
            if c == "/" and i + 1 < n and src[i + 1] == "/":
                j = src.find("\n", i)
                i = n if j < 0 else j
                continue
            if c == "/" and i + 1 < n and src[i + 1] == "*":
                j = src.find("*/", i + 2)
                seg = src[i:(j + 2) if j >= 0 else n]
                out.append("\n" * seg.count("\n"))
                i = n if j < 0 else j + 2
                continue
            if (src.startswith("tr(", i)
                    and (i == 0 or not (src[i - 1].isalnum()
                                        or src[i - 1] == "_"))):
                depth, j, instr, esc = 0, i + 2, False, False
                while j < n:
                    ch = src[j]
                    if instr:
                        if esc:
                            esc = False
                        elif ch == "\\":
                            esc = True
                        elif ch == '"':
                            instr = False
                    elif ch == '"':
                        instr = True
                    elif ch == "(":
                        depth += 1
                    elif ch == ")":
                        depth -= 1
                        if depth == 0:
                            j += 1
                            break
                    j += 1
                i = j
                continue
            out.append(c)
            i += 1
        kh = re.compile(r"[ក-៿១-៩៛]")
        hits, in_tbl, macro = [], False, False
        for no, line in enumerate("".join(out).split("\n"), 1):
            if in_tbl:                        # inside a fallback array
                if "};" in line:
                    in_tbl = False
                continue
            if macro:                         # REPORT_* #define continuation
                if not line.rstrip().endswith("\\"):
                    macro = False
                continue
            if re.search(r"(signup_fields|bar_items|cols_\w+|h_\w+|b_\w+)"
                         r"\[\] = \{", line):
                in_tbl = True
                continue
            if re.match(r"\s*\.khmer_title\s*=", line):
                continue
            if re.match(r"\s*#define REPORT_(HEADER|FOOTER)_", line):
                macro = line.rstrip().endswith("\\")
                continue
            if kh.search(line):
                hits.append(f"{rel}:{no}: {line.strip()[:90]}")
        return hits

    _repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    _kh_hits = []
    for _sub in ("src", "display"):
        for _root, _dirs, _files in os.walk(os.path.join(_repo, _sub)):
            for _f in sorted(_files):
                if _f.endswith((".c", ".h", ".tt")):
                    _p = os.path.join(_root, _f)
                    _kh_hits += _khmer_outside_tr(
                        _p, os.path.relpath(_p, _repo))
    t.chk("no raw Khmer outside tr() in src/ + display/ (0018)",
          _kh_hits, [])

    ok = t.summary()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
